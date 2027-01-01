// Puts the lines of every layer in printing order, adds travels and retractions, then works out how long it all takes.
#include "plan.h"

namespace {
const double PI = 3.14159265358979323846;

class Builder {
 public:
  Builder(const std::vector<Layer>& l, const Config& c, Plan& p) : layers(l), c(c), plan(p) {}

  void run() {
    for (size_t i = 0; i < layers.size(); i++) {
      const Layer& l = layers[i];
      plan.layers.push_back({plan.moves.size(), l.z, l.h});
      L = i; h = l.h; here = nullptr;
      newLayer = true;
      printAll(l.skirt); printAll(l.support);
      std::vector<Area> areas; areas.reserve(l.islands.size());
      for (auto& isl : l.islands) areas.emplace_back(isl.region);
      std::vector<char> done(l.islands.size(), 0);
      std::vector<P2> seamsNow;
      for (size_t n = 0; n < done.size(); n++) {
        size_t best = 0; double bd = 1e18;
        for (size_t k = 0; k < done.size(); k++) if (!done[k]) {
          double d = 1e17;
          for (auto& w : l.islands[k].region[0]) d = std::min(d, dist(mm(w), pos));
          if (d < bd) { bd = d; best = k; }
        }
        done[best] = 1; here = &areas[best];
        printIsland(l.islands[best], seamsNow);
      }
      if (!seamsNow.empty()) seams = seamsNow;
    }
  }

 private:
  const std::vector<Layer>& layers; const Config& c; Plan& plan;
  size_t L = 0; double h = 0, z = 0; P2 pos; bool retracted = false, newLayer = false;
  const Area* here = nullptr;
  std::vector<P2> seams;

  double speed(Role r, double w) const {
    double v = 0;
    switch (r) {
      case OuterWall: v = c.speed_outer; break;
      case InnerWall: v = c.speed_inner; break;
      case Gap: v = c.speed_gap; break;
      case Sparse: v = c.speed_infill; break;
      case Solid: v = c.speed_solid; break;
      case Top: v = c.speed_top; break;
      case Overhang: case Bridge: v = c.speed_bridge; break;
      default: v = c.speed_support;
    }
    if (L == 0) v = std::min(v, c.speed_first_layer);
    return std::min(v, c.max_flow / (w * h));
  }
  double perMm(double w) const { return w * h / (PI / 4 * c.filament_diameter * c.filament_diameter) * c.flow / 100; }

  void push(P2 p, double zz, double e, double v, float w, Role r) { plan.moves.push_back({p.x, p.y, zz, e, v, w, r}); pos = p; }

  void travel(P2 to) {
    double d = dist(pos, to);
    if (d < 0.01 && !newLayer) return;
    // Staying inside the part hides any ooze, so only travels that leave it need a retraction.
    bool pull = c.retract_length > 0 && !plan.moves.empty() && d > c.retract_min_travel && !(here && here->holds(pos, to));
    if (pull && !retracted) { push(pos, z, -c.retract_length, c.retract_speed, 0, Travel); retracted = true; plan.stats.retracts++; }
    double zt = layers[L].z;
    if (plan.moves.empty()) { push(pos, 5, 0, 10, 0, Travel); push(to, 5, 0, c.speed_travel, 0, Travel); }  // cross the bed well above it
    if (newLayer) { z = zt; push(pos, z + (retracted ? c.z_hop : 0), 0, 10, 0, Travel); newLayer = false; }
    else if (retracted && c.z_hop > 0) push(pos, z + c.z_hop, 0, 10, 0, Travel);
    push(to, z + (retracted ? c.z_hop : 0), 0, c.speed_travel, 0, Travel);
    if (retracted) {
      if (c.z_hop > 0) push(pos, z, 0, 10, 0, Travel);
      push(pos, z, c.retract_length, c.retract_speed, 0, Travel); retracted = false;
    }
  }

  void print(const Path& p, size_t start, bool backward) {
    size_t n = p.pts.size();
    if (n < 2) return;
    auto idx = [&](size_t k) { return p.closed ? (start + k) % n : backward ? n - 1 - k : k; };
    size_t segs = p.closed ? n : n - 1;
    travel(p.pts[idx(0)]);
    // A loop stops a touch early, because the end line is squeezed into the start and would leave a bump.
    double left = 1e18;
    if (p.closed) { left = -0.15 * p.w[0]; for (size_t i = 0; i < n; i++) left += dist(p.pts[i], p.pts[(i + 1) % n]); }
    for (size_t k = 0; k < segs && left > 1e-3; k++) {
      size_t a = idx(k), b = idx(k + 1);
      P2 to = p.pts[b]; double d = dist(pos, to);
      if (d < 1e-4) continue;
      if (d > left) { to = pos + (to - pos) * (left / d); d = left; }
      left -= d;
      Role r = !p.over.empty() && p.over[a] ? Overhang : p.role;
      double w0 = p.w[a], w1 = p.w[b];
      int parts = std::fabs(w1 - w0) > 0.03 ? (int)std::ceil(std::fabs(w1 - w0) / 0.03) : 1;  // tapering lines change width in steps
      P2 from = pos;
      for (int i = 0; i < parts; i++) {
        double w = w0 + (w1 - w0) * (i + 0.5) / parts;
        push(from + (to - from) * (double(i + 1) / parts), z, perMm(w) * d / parts, speed(r, w), (float)w, r);
      }
    }
  }

  void printAll(const std::vector<Path>& ps) {
    std::vector<char> done(ps.size(), 0);
    for (size_t n = 0; n < ps.size(); n++) {
      double bd = 1e18; size_t best = 0, at = 0; bool back = false;
      for (size_t k = 0; k < ps.size(); k++) if (!done[k] && !ps[k].pts.empty()) {
        if (ps[k].closed) { for (size_t i = 0; i < ps[k].pts.size(); i++) { double d = dist(ps[k].pts[i], pos); if (d < bd) { bd = d; best = k; at = i; back = false; } } }
        else for (int e = 0; e < 2; e++) { double d = dist(e ? ps[k].pts.back() : ps[k].pts.front(), pos); if (d < bd) { bd = d; best = k; at = 0; back = e == 1; } }
      }
      if (bd > 1e17) return;
      done[best] = 1; print(ps[best], at, back);
    }
  }

  // Seams hide best in an inside corner, next best on an outside corner, and look tidy when they line up between layers.
  size_t seamPoint(const Path& p) const {
    size_t n = p.pts.size(), best = 0; double score = 1e18;
    P2 target = pos; double pull = 1;
    if (c.seam != "nearest") {
      double top = -1e18; for (auto& q : p.pts) if (q.y > top) { top = q.y; target = q; }
      pull = 0.15;
      if (c.seam == "aligned") for (auto& s : seams) for (auto& q : p.pts) if (dist(s, q) < 2) {
        double d = dist(s, q); if (pull < 1 || d < dist(target, s)) { target = s; pull = 1; }
      }
    }
    for (size_t i = 0; i < n; i++) {
      double s = std::min(dist(p.pts[i], target) * pull, 20.0);
      if (c.seam == "aligned") {
        P2 a = p.pts[i] - p.pts[(i + n - 1) % n], b = p.pts[(i + 1) % n] - p.pts[i];
        double t = std::atan2(cross(a, b), dot(a, b));        // outlines run counter-clockwise, so an inside corner turns right
        s -= t < 0 ? -t * 1.5 : t * 0.8;
      }
      if (s < score) { score = s; best = i; }
    }
    return best;
  }

  void printIsland(const Island& isl, std::vector<P2>& seamsNow) {
    for (size_t d = isl.walls.size(); d-- > 0;) {
      if (d) { printAll(isl.walls[d]); continue; }
      std::vector<char> done(isl.walls[0].size(), 0);
      for (size_t n = 0; n < done.size(); n++) {
        double bd = 1e18; size_t best = 0;
        for (size_t k = 0; k < done.size(); k++) if (!done[k]) for (auto& q : isl.walls[0][k].pts) if (dist(q, pos) < bd) { bd = dist(q, pos); best = k; }
        done[best] = 1;
        size_t s = seamPoint(isl.walls[0][best]);
        seamsNow.push_back(isl.walls[0][best].pts[s]);
        print(isl.walls[0][best], s, false);
      }
    }
    printAll(isl.thin); printAll(isl.solid); printAll(isl.sparse); printAll(isl.top);
  }
};

// Time for moves [a, b): full trapezoids with look-ahead, the way Marlin plans them. Starts and ends at a standstill.
double timeMoves(const std::vector<Move>& m, size_t a, size_t b, const Config& c, double* role, double* extruding) {
  struct Block { double d, v, in, acc; P2 u; Role r; bool still; };
  std::vector<Block> q; q.reserve(b - a);
  P2 at = a ? P2{m[a - 1].x, m[a - 1].y} : P2{m[a].x, m[a].y}; double z = a ? m[a - 1].z : 0;
  for (size_t i = a; i < b; i++) {
    P2 to{m[i].x, m[i].y}; double d = dist(at, to);
    if (d > 1e-6) q.push_back({d, m[i].speed, 0, c.acceleration, (to - at) * (1 / d), m[i].role, false});
    else {
      double s = std::max(std::fabs(m[i].z - z), std::fabs(m[i].e));
      if (s > 1e-9) q.push_back({s, m[i].speed, 0, m[i].e != 0 ? 1000.0 : 100.0, {}, m[i].role, true});
    }
    at = to; z = m[i].z;
  }
  for (size_t i = 1; i < q.size(); i++) {
    if (q[i].still || q[i - 1].still) continue;
    double cosT = -dot(q[i - 1].u, q[i].u), v = std::min(q[i].v, q[i - 1].v);
    if (cosT > -0.9999) {
      double s = std::sqrt(std::max(0.0, (1 - cosT) / 2));
      v = s > 0.9999 ? v : std::min(v, std::sqrt(q[i].acc * c.junction_deviation * s / (1 - s)));
    }
    q[i].in = v;
  }
  double next = 0;
  for (size_t i = q.size(); i-- > 0;) { q[i].in = std::min(q[i].in, std::sqrt(next * next + 2 * q[i].acc * q[i].d)); next = q[i].in; }
  double t = 0;
  for (size_t i = 0; i < q.size(); i++) {
    double v0 = q[i].in, A = q[i].acc;
    double v1 = i + 1 < q.size() ? std::min(q[i + 1].in, std::sqrt(v0 * v0 + 2 * A * q[i].d)) : 0;
    if (i + 1 < q.size()) q[i + 1].in = v1;
    double peak = std::min(q[i].v, std::sqrt(A * q[i].d + (v0 * v0 + v1 * v1) / 2)); peak = std::max({peak, v0, v1});
    double ramp = (2 * peak * peak - v0 * v0 - v1 * v1) / (2 * A);
    double dt = (2 * peak - v0 - v1) / A + std::max(0.0, q[i].d - ramp) / peak;
    t += dt;
    if (role) role[q[i].r] += dt;
    if (extruding && q[i].r != Travel) *extruding += dt;
  }
  return t;
}
}  // namespace

Plan makePlan(const std::vector<Layer>& layers, const Config& c) {
  Plan p;
  Builder(layers, c, p).run();
  if (p.moves.empty()) return p;
  auto last = [&](size_t i) { return i + 1 < p.layers.size() ? p.layers[i + 1].first : p.moves.size(); };
  // Quick layers are slowed until they last min_layer_time. Travels keep their speed so nothing oozes for longer.
  std::vector<std::array<double, 16>> role(p.layers.size());
  parallelFor(p.layers.size(), (int)c.threads, [&](size_t i) {
    auto& l = p.layers[i]; size_t a = l.first, b = last(i);
    role[i].fill(0);
    if (a == b) return;
    for (int pass = 0; pass < 6; pass++) {
      double ext = 0; l.time = timeMoves(p.moves, a, b, c, nullptr, &ext);
      if (l.time >= c.min_layer_time * 0.98 || ext <= 0) break;
      double k = ext / (ext + c.min_layer_time - l.time);
      for (size_t m = a; m < b; m++) if (p.moves[m].role != Travel) p.moves[m].speed = std::max(std::min(p.moves[m].speed, c.min_speed), p.moves[m].speed * k);
      l.slowed = true;
    }
    l.time = timeMoves(p.moves, a, b, c, role[i].data(), nullptr);
  });
  Stats& s = p.stats;
  for (size_t i = 0; i < p.layers.size(); i++) {
    s.seconds += p.layers[i].time; s.slowedLayers += p.layers[i].slowed;
    for (int r = 0; r < 16; r++) s.roleTime[r] += role[i][r];
  }
  for (auto& m : p.moves) if (m.role != Travel) { s.filament += m.e; s.roleFilament[m.role] += m.e; }
  s.grams = s.filament * PI / 4 * c.filament_diameter * c.filament_diameter * c.filament_density / 1000;
  s.cost = s.grams / 1000 * c.filament_cost;
  return p;
}

std::string duration(double t) {
  int s = (int)std::lround(t); char b[40];
  if (s >= 3600) snprintf(b, sizeof b, "%dh %02dm", s / 3600, s / 60 % 60); else snprintf(b, sizeof b, "%dm %02ds", s / 60, s % 60);
  return b;
}
