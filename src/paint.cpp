#include "paint.h"
#include <algorithm>

static V3 sub(const V3& a, const V3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static double dot3(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// Squared distance from p to the triangle abc (Ericson, Real-Time Collision Detection).
static double away(const V3& p, const V3& a, const V3& b, const V3& c) {
  V3 ab = sub(b, a), ac = sub(c, a), ap = sub(p, a);
  auto to = [&](double v, double w) { V3 d{ap.x - ab.x * v - ac.x * w, ap.y - ab.y * v - ac.y * w, ap.z - ab.z * v - ac.z * w}; return dot3(d, d); };
  double d1 = dot3(ab, ap), d2 = dot3(ac, ap); if (d1 <= 0 && d2 <= 0) return to(0, 0);
  V3 bp = sub(p, b); double d3 = dot3(ab, bp), d4 = dot3(ac, bp); if (d3 >= 0 && d4 <= d3) return to(1, 0);
  double vc = d1 * d4 - d3 * d2; if (vc <= 0 && d1 >= 0 && d3 <= 0) return to(d1 - d3 > 0 ? d1 / (d1 - d3) : 0, 0);
  V3 cp = sub(p, c); double d5 = dot3(ab, cp), d6 = dot3(ac, cp); if (d6 >= 0 && d5 <= d6) return to(0, 1);
  double vb = d5 * d2 - d1 * d6; if (vb <= 0 && d2 >= 0 && d6 <= 0) return to(0, d2 - d6 > 0 ? d2 / (d2 - d6) : 0);
  double va = d3 * d6 - d5 * d4; if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) { double s = d4 - d3 + d5 - d6, w = s > 0 ? (d4 - d3) / s : 0; return to(1 - w, w); }
  double s = va + vb + vc; return to(vb / s, vc / s);
}

Painter::Painter(const Mesh& mesh) : m(mesh) {
  std::vector<V3> mid(m.t.size()); order.resize(m.t.size()); nodes.reserve(m.t.size());
  for (uint32_t i = 0; i < mid.size(); i++) { const V3 &a = m.v[m.t[i][0]], &b = m.v[m.t[i][1]], &c = m.v[m.t[i][2]]; mid[i] = {a.x + b.x + c.x, a.y + b.y + c.y, a.z + b.z + c.z}; order[i] = i; }
  build(0, (uint32_t)order.size(), mid);
}

uint32_t Painter::build(uint32_t from, uint32_t to, const std::vector<V3>& mid) {
  uint32_t me = (uint32_t)nodes.size(); nodes.emplace_back();
  V3 lo{1e18, 1e18, 1e18}, hi{-1e18, -1e18, -1e18}, a = lo, b = hi;
  auto grow3 = [](V3& l, V3& h, const V3& p) { l = {std::min(l.x, p.x), std::min(l.y, p.y), std::min(l.z, p.z)}; h = {std::max(h.x, p.x), std::max(h.y, p.y), std::max(h.z, p.z)}; };
  for (uint32_t i = from; i < to; i++) { for (uint32_t c : m.t[order[i]]) grow3(lo, hi, m.v[c]); grow3(a, b, mid[order[i]]); }
  Node n{lo, hi, from, to - from, 0};
  if (to - from > 4) {
    double x = b.x - a.x, y = b.y - a.y, z = b.z - a.z; uint32_t half = (from + to) / 2;
    auto key = [&](uint32_t i) { return x >= y && x >= z ? mid[i].x : y >= z ? mid[i].y : mid[i].z; };
    std::nth_element(order.begin() + from, order.begin() + half, order.begin() + to, [&](uint32_t i, uint32_t j) { return key(i) < key(j); });
    n.count = 0; build(from, half, mid); n.right = build(half, to, mid);
  }
  nodes[me] = n; return me;
}

uint32_t Painter::at(const V3& p) const {
  const double EQUAL = 1e-9;  // where two bodies share a surface the later one shows, as in other slicers
  double best = 1e18; uint32_t hit = 0, stack[64]; int n = 0;
  auto box = [&](const Node& b) { auto d = [](double v, double l, double h) { return v < l ? l - v : v > h ? v - h : 0.0; }; double x = d(p.x, b.lo.x, b.hi.x), y = d(p.y, b.lo.y, b.hi.y), z = d(p.z, b.lo.z, b.hi.z); return x * x + y * y + z * z; };
  stack[n++] = 0;
  while (n) {
    const Node& b = nodes[stack[--n]];
    if (box(b) > best + EQUAL) continue;
    if (b.count) {
      for (uint32_t k = b.from; k < b.from + b.count; k++) { uint32_t i = order[k]; double d = away(p, m.v[m.t[i][0]], m.v[m.t[i][1]], m.v[m.t[i][2]]); if (d < best - EQUAL || (d <= best + EQUAL && i > hit)) { best = std::min(best, d); hit = i; } }
      continue;
    }
    uint32_t l = (uint32_t)(&b - nodes.data()) + 1, r = b.right;
    if (box(nodes[l]) < box(nodes[r])) std::swap(l, r);
    stack[n++] = l; stack[n++] = r;  // the nearer one is looked at first
  }
  return m.color[hit];
}
