#include "toolpath.h"

const char* const ROLE_NAME[ROLES] = {"Outer wall", "Inner wall", "Overhang wall", "Gap fill", "Sparse infill", "Solid infill",
                                      "Top surface", "Bridge", "Support", "Support interface", "Skirt/Brim"};

static void add(std::vector<Path>& to, std::vector<Path> from) { for (auto& p : from) to.push_back(std::move(p)); }

std::vector<Path> loops(const Paths64& centre, double w, Role role, const Area& air) {
  std::vector<Path> out;
  for (auto& c : Clipper2Lib::SimplifyPaths(centre, 0.01 * SCALE)) {
    if (c.size() < 3) continue;
    Path p; p.closed = true; p.role = role;
    for (size_t i = 0; i < c.size(); i++) {
      P2 a = mm(c[i]), b = mm(c[(i + 1) % c.size()]);
      p.pts.push_back(a);
      if (air.empty()) continue;
      // Over a drop, long edges are cut into 1 mm pieces so only the hanging part slows down.
      int n = std::max(1, (int)std::ceil(dist(a, b))); bool any = air.crosses(a, b) || air.inside(a);
      for (int k = 0; k < (any ? n : 1); k++) {
        if (k) p.pts.push_back(a + (b - a) * (double(k) / n));
        p.over.push_back(any && air.inside(a + (b - a) * ((k + 0.5) / n)));
      }
    }
    if (p.over.empty()) p.over.assign(p.pts.size(), 0);
    p.w.assign(p.pts.size(), (float)w);
    out.push_back(std::move(p));
  }
  return out;
}

static void fillIsland(Island& isl, const SliceResult& s, const std::vector<Paths64>& R, int L, const Config& c, const Area& air) {
  double h = s.height[L], sp = c.spacing(h), narrow = c.nozzle * 0.5;
  int n = (int)R.size();
  // Walls. A loop only runs where two lines fit side by side; anything narrower goes to fillThin.
  Paths64 cur = grow(isl.region, -(c.line_width - sp) / 2);
  for (int i = 0; i < (int)c.walls && !cur.empty(); i++) {
    Paths64 centre = grow(grow(cur, -sp), sp / 2);
    isl.walls.push_back(loops(centre, sp, i ? InnerWall : OuterWall, air));
    add(isl.thin, fillThin(minus(cur, grow(centre, sp / 2)), sp, narrow, i ? 0.8 : 0.4, i ? Gap : OuterWall));
    cur = grow(centre, -sp / 2);
  }
  Paths64 inner = opened(cur, sp * 0.5);
  add(isl.thin, fillThin(minus(cur, inner), sp, narrow, 0.8, Gap));
  if (inner.empty()) return;

  // Solid where any of the next layers above or below is missing.
  Paths64 solid;
  if (c.infill >= 99.5 || L < (int)c.bottom_layers || L >= n - (int)c.top_layers) solid = inner;
  else {
    Paths64 core = inner;
    for (int k = 1; k <= (int)c.bottom_layers; k++) core = common(core, R[L - k]);
    for (int k = 1; k <= (int)c.top_layers; k++) core = common(core, R[L + k]);
    solid = opened(minus(inner, core), sp * 0.25);
    solid = common(grow(solid, sp * 1.5), inner);
    // Sparse infill needs room to be worth it: slivers and tiny pockets become solid too.
    Paths64 rest = opened(minus(inner, solid), sp), big = c.infill > 0 ? dropSmall(rest, 10) : rest;
    solid = minus(inner, big);
  }
  double over = sp * c.infill_overlap / 100, edge = over - sp / 2;
  auto centreArea = [&](const Paths64& a) { return grow(a, edge); };

  // Bridges: solid areas with nothing under them, printed along the direction that is held at both ends.
  Paths64 bridges;
  if (L > 0) {
    Paths64 hang = opened(minus(solid, R[L - 1]), 0.5);
    if (!hang.empty()) {
      Area below(R[L - 1]);
      for (auto& gap : islands(hang)) {
        Paths64 zone = minus(common(grow(gap, 1.0), inner), bridges);
        double a = bridgeAngle(gap, below, c.walls * sp + 0.8, sp * 2);
        add(isl.solid, fillLines(centreArea(zone), a, sp, sp, sp * 2.5, Bridge));
        bridges = unite(bridges, zone);
      }
      solid = minus(solid, bridges);
    }
  }
  double turn = c.infill_angle + (L % 2 ? 90 : 0);
  Paths64 top = L + 1 < n ? opened(minus(solid, R[L + 1]), sp) : solid;
  if (c.top_layers < 1) top.clear();
  if (L + 1 < n && !top.empty()) top = common(grow(dropSmall(top, 1), sp), solid);
  solid = opened(minus(solid, top), sp * 0.3);
  add(isl.solid, fillLines(centreArea(solid), turn, sp, sp, sp * 2.5, Solid));
  add(isl.top, fillLines(centreArea(top), turn, sp, sp, sp * 2.5, Top));

  Paths64 sparse = c.infill > 0 && c.infill < 99.5 ? centreArea(opened(minus(minus(minus(inner, solid), top), bridges), sp)) : Paths64();
  if (!sparse.empty()) {
    double d = c.infill / 100, pitch = sp / d;
    if (c.infill_pattern == "gyroid") add(isl.sparse, fillGyroid(sparse, s.top[L], d, sp, Sparse));
    else if (c.infill_pattern == "lines") add(isl.sparse, fillLines(sparse, turn, pitch, sp, pitch * 1.8, Sparse));
    else {
      int dirs = c.infill_pattern == "grid" ? 2 : 3;
      for (int k = 0; k < dirs; k++) add(isl.sparse, fillLines(sparse, c.infill_angle + k * 180.0 / dirs, pitch * dirs, sp, pitch * dirs * 1.8, Sparse));
    }
  }
}

std::vector<Layer> makeLayers(const SliceResult& s, const Config& c) {
  int n = (int)s.layers.size();
  std::vector<Paths64> R = s.layers;
  if (n && c.elephant_foot > 0) R[0] = grow(R[0], -c.elephant_foot);
  std::vector<Layer> out(n);
  parallelFor(n, (int)c.threads, [&](size_t L) {
    out[L].z = s.top[L]; out[L].h = s.height[L]; out[L].region = R[L];
    Area air(L ? opened(minus(R[L], grow(R[L - 1], c.line_width * 0.05)), 0.02) : Paths64());  // lines centred here have little under them
    for (auto& i : islands(R[L])) {
      Island isl; isl.region = i;
      fillIsland(isl, s, R, (int)L, c, air);
      out[L].islands.push_back(std::move(isl));
    }
  });
  if (c.supports > 0) makeSupports(out, R, c);
  if (n) {
    double sp = c.spacing(out[0].h);
    Paths64 foot = R[0]; Area none{Paths64()};
    for (auto& p : out[0].support) for (auto& q : p.pts) {  // support counts as part of the footprint
      Point64 u = units(q); int64_t r = (int64_t)(sp * SCALE);
      foot.push_back({Point64(u.x - r, u.y - r), Point64(u.x + r, u.y - r), Point64(u.x + r, u.y + r), Point64(u.x - r, u.y + r)});
    }
    foot = unite(foot, {});
    int count = c.brim_width > 0 ? std::max(1, (int)std::round(c.brim_width / sp)) : (int)c.skirt_loops;
    double start = c.brim_width > 0 ? sp / 2 + (c.line_width - sp) / 2 : c.skirt_distance;
    for (int k = count - 1; k >= 0; k--) {
      Paths64 ring;
      for (auto& p : Clipper2Lib::InflatePaths(foot, (start + k * sp) * SCALE, Clipper2Lib::JoinType::Round, Clipper2Lib::EndType::Polygon, 2, 0.02 * SCALE))
        if (Clipper2Lib::Area(p) > 0) ring.push_back(p);
      add(out[0].skirt, loops(ring, sp, Skirt, none));
    }
  }
  return out;
}
