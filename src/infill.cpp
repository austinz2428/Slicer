#include "toolpath.h"

static const double PI = 3.14159265358979323846;

namespace {
struct Run { double x0, x1; bool used; };

// Parallel lines `pitch` apart clipped to an area, in a frame turned so the lines are horizontal. Rows sit on a grid
// fixed to the bed, so sparse lines stack exactly on the layer below.
std::vector<std::vector<Run>> scan(const Paths64& a, double rad, double pitch, int& first) {
  double c = std::cos(rad), s = std::sin(rad);
  std::vector<std::vector<double>> hit;
  double lo = 1e18, hi = -1e18;
  auto turn = [&](const Point64& p) { P2 q = mm(p); return P2{q.x * c + q.y * s, -q.x * s + q.y * c}; };
  for (auto& p : a) for (auto& v : p) { double y = turn(v).y; lo = std::min(lo, y); hi = std::max(hi, y); }
  std::vector<std::vector<Run>> rows;
  if (lo > hi) return rows;
  first = (int)std::floor(lo / pitch);
  hit.resize((size_t)((int)std::ceil(hi / pitch) - first + 1));
  for (auto& p : a) for (size_t i = 0; i < p.size(); i++) {
    P2 u = turn(p[i]), v = turn(p[(i + 1) % p.size()]);
    if (u.y > v.y) std::swap(u, v);
    for (int r = (int)std::ceil(u.y / pitch); r * pitch < v.y; r++)
      hit[r - first].push_back(u.x + (v.x - u.x) * (r * pitch - u.y) / (v.y - u.y));
  }
  rows.resize(hit.size());
  for (size_t r = 0; r < hit.size(); r++) {
    std::sort(hit[r].begin(), hit[r].end());
    for (size_t i = 0; i + 1 < hit[r].size(); i += 2) if (hit[r][i + 1] - hit[r][i] > 0.05) rows[r].push_back({hit[r][i], hit[r][i + 1], false});
  }
  return rows;
}
}  // namespace

std::vector<Path> fillLines(const Paths64& a, double angleDeg, double pitch, double width, double maxLink, Role role) {
  std::vector<Path> out;
  double rad = angleDeg * PI / 180, c = std::cos(rad), s = std::sin(rad);
  int first = 0;
  auto rows = scan(a, rad, pitch, first);
  Area bounds(grow(a, 0.03));
  auto back = [&](double x, double y) { return P2{x * c - y * s, x * s + y * c}; };
  // Zigzag: from the end of one line step to the near end of a line in the next row, as long as the step stays inside.
  for (size_t r0 = 0; r0 < rows.size(); r0++) for (auto& start : rows[r0]) if (!start.used) {
    Path p; p.role = role;
    size_t r = r0; Run* cur = &start; bool right = true;
    for (;;) {
      cur->used = true;
      double y = (double)(first + (int)r) * pitch;
      p.pts.push_back(back(right ? cur->x0 : cur->x1, y)); p.pts.push_back(back(right ? cur->x1 : cur->x0, y));
      right = !right;
      if (++r >= rows.size()) break;
      Run* best = nullptr; double bd = maxLink;
      for (auto& n : rows[r]) if (!n.used) {
        double d = dist(p.pts.back(), back(right ? n.x0 : n.x1, (double)(first + (int)r) * pitch));
        if (d < bd) { bd = d; best = &n; }
      }
      if (!best || !bounds.holds(p.pts.back(), back(right ? best->x0 : best->x1, (double)(first + (int)r) * pitch))) break;
      cur = best;
    }
    p.w.assign(p.pts.size(), (float)width);
    out.push_back(std::move(p));
  }
  return out;
}

// Gyroid: contour lines of sin x cos y + sin y cos z + sin z cos x = 0, found on a square grid and clipped to the area.
std::vector<Path> fillGyroid(const Paths64& a, double z, double density, double width, Role role) {
  std::vector<Path> out;
  if (a.empty()) return out;
  double period = 2.43 * width / density;  // a slice through a gyroid of period 1 holds 2.43 of line per unit of area
  double cell = std::min(period / 20, 0.6), k = 2 * PI / period;
  auto box = Clipper2Lib::GetBounds(a);
  double x0 = std::floor(box.left / SCALE / cell - 1) * cell, y0 = std::floor(box.top / SCALE / cell - 1) * cell;
  int nx = (int)std::ceil((box.right / SCALE - x0) / cell) + 2, ny = (int)std::ceil((box.bottom / SCALE - y0) / cell) + 2;
  std::vector<double> sx(nx), cx(nx), sy(ny), cy(ny);
  for (int i = 0; i < nx; i++) { sx[i] = std::sin((x0 + i * cell) * k); cx[i] = std::cos((x0 + i * cell) * k); }
  for (int j = 0; j < ny; j++) { sy[j] = std::sin((y0 + j * cell) * k); cy[j] = std::cos((y0 + j * cell) * k); }
  double sz = std::sin(z * k), cz = std::cos(z * k);
  auto f = [&](int i, int j) { return sx[i] * cy[j] + sy[j] * cz + sz * cx[i]; };
  // Every grid edge the contour crosses is a node with at most two neighbours.
  size_t N = (size_t)nx * ny;
  std::vector<int> link(N * 4, -1);  // [edge * 2 + slot]; edge = cell for the bottom side, N + cell for the left side
  auto join = [&](size_t p, size_t q) {
    link[p * 2 + (link[p * 2] >= 0)] = (int)q; link[q * 2 + (link[q * 2] >= 0)] = (int)p;
  };
  auto id = [&](int i, int j) { return (size_t)j * nx + i; };
  for (int j = 0; j + 1 < ny; j++) for (int i = 0; i + 1 < nx; i++) {
    double v0 = f(i, j), v1 = f(i + 1, j), v2 = f(i + 1, j + 1), v3 = f(i, j + 1);
    int m = (v0 > 0) | (v1 > 0) << 1 | (v2 > 0) << 2 | (v3 > 0) << 3;
    size_t B = id(i, j), R = N + id(i + 1, j), T = id(i, j + 1), Lf = N + id(i, j);
    switch (m) {
      case 1: case 14: join(Lf, B); break;
      case 2: case 13: join(B, R); break;
      case 4: case 11: join(R, T); break;
      case 8: case 7: join(T, Lf); break;
      case 3: case 12: join(Lf, R); break;
      case 6: case 9: join(B, T); break;
      case 5: case 10: {
        bool mid = v0 + v1 + v2 + v3 > 0;
        if (mid == (m == 5)) { join(B, R); join(T, Lf); } else { join(Lf, B); join(R, T); }
      }
    }
  }
  auto at = [&](size_t e) {
    bool left = e >= N; size_t c0 = left ? e - N : e; int i = (int)(c0 % nx), j = (int)(c0 / nx);
    double u = f(i, j), v = left ? f(i, j + 1) : f(i + 1, j), t = u / (u - v);
    return units({x0 + (i + (left ? 0 : t)) * cell, y0 + (j + (left ? t : 0)) * cell});
  };
  Paths64 lines; std::vector<char> seen(N * 2, 0);
  for (int pass = 0; pass < 2; pass++) for (size_t e = 0; e < N * 2; e++) {
    if (seen[e] || link[e * 2] < 0 || (!pass && link[e * 2 + 1] >= 0)) continue;
    Path64 p; size_t cur = e;
    for (;;) {
      seen[cur] = 1; p.push_back(at(cur));
      int nxE = -1;
      for (int s = 0; s < 2; s++) if (link[cur * 2 + s] >= 0 && !seen[link[cur * 2 + s]]) nxE = link[cur * 2 + s];
      if (nxE < 0) break;
      cur = (size_t)nxE;
    }
    if (pass) p.push_back(p[0]);
    lines.push_back(Clipper2Lib::SimplifyPath(p, 0.02 * SCALE, false));
  }
  Clipper2Lib::Clipper64 clip; Paths64 none, kept;
  clip.AddOpenSubject(lines); clip.AddClip(a);
  clip.Execute(Clipper2Lib::ClipType::Intersection, Clipper2Lib::FillRule::NonZero, none, kept);
  for (auto& l : kept) {
    Path p; p.role = role; double total = 0;
    for (auto& q : l) { p.pts.push_back(mm(q)); if (p.pts.size() > 1) total += dist(p.pts[p.pts.size() - 2], p.pts.back()); }
    if (total < 0.8) continue;
    p.w.assign(p.pts.size(), (float)width);
    out.push_back(std::move(p));
  }
  return out;
}

// Tries every 10 degrees and keeps the direction in which most of the line length rests on something at both ends.
double bridgeAngle(const Paths64& gap, const Area& below, double reach, double pitch) {
  double best = -1e18, angle = 0;
  for (int d = 0; d < 180; d += 10) {
    double rad = d * PI / 180, c = std::cos(rad), s = std::sin(rad), held = 0, total = 0, longest = 0;
    int first = 0;
    auto rows = scan(gap, rad, pitch, first);
    for (size_t r = 0; r < rows.size(); r++) for (auto& q : rows[r]) {
      double y = (double)(first + (int)r) * pitch; bool ok[2] = {false, false};
      for (int e = 0; e < 2; e++) for (int k = 1; k <= 4; k++) {
        double x = e ? q.x1 + reach * k / 4 : q.x0 - reach * k / 4;
        if (below.inside({x * c - y * s, x * s + y * c})) ok[e] = true;
      }
      double l = q.x1 - q.x0; total += l; longest = std::max(longest, l);
      if (ok[0] && ok[1]) held += l;
    }
    double score = total > 0 ? held / total - longest * 0.002 : -1e9;
    if (score > best + 1e-9) { best = score; angle = d; }
  }
  return angle;
}
