#include "geom.h"
using namespace Clipper2Lib;

static void walk(const PolyPath64& node, std::vector<Paths64>& out) {
  for (const auto& outer : node) {
    Paths64 isl{outer->Polygon()};
    for (const auto& hole : *outer) isl.push_back(hole->Polygon());
    out.push_back(std::move(isl));
    for (const auto& hole : *outer) walk(*hole, out);
  }
}
std::vector<Paths64> islands(const Paths64& p) {
  std::vector<Paths64> out;
  if (p.empty()) return out;
  PolyTree64 tree;
  BooleanOp(ClipType::Union, FillRule::NonZero, p, Paths64(), tree);
  walk(tree, out);
  return out;
}
Paths64 dropSmall(const Paths64& p, double mm2) {
  Paths64 r;
  for (auto& i : islands(p)) if (area(i) >= mm2) r.insert(r.end(), i.begin(), i.end());
  return r;
}

Area::Area(const Paths64& p) {
  double y1 = -1e18; y0 = 1e18;
  for (auto& path : p)
    for (size_t i = 0; i < path.size(); i++) {
      Edge e{mm(path[i]), mm(path[(i + 1) % path.size()])};
      edges.push_back(e); y0 = std::min(y0, e.a.y); y1 = std::max(y1, e.a.y);
    }
  if (edges.empty()) return;
  rows.resize(std::max<size_t>(1, std::min<size_t>(1000, edges.size() / 4)));
  step = std::max(1e-6, (y1 - y0) / rows.size());
  for (int i = 0; i < (int)edges.size(); i++)
    for (int r = row(std::min(edges[i].a.y, edges[i].b.y)), e = row(std::max(edges[i].a.y, edges[i].b.y)); r <= e; r++) rows[r].push_back(i);
}
bool Area::inside(P2 p) const {
  if (edges.empty()) return false;
  bool in = false;
  for (int i : rows[row(p.y)]) {
    const Edge& e = edges[i];
    if ((e.a.y > p.y) != (e.b.y > p.y) && p.x < e.a.x + (e.b.x - e.a.x) * (p.y - e.a.y) / (e.b.y - e.a.y)) in = !in;
  }
  return in;
}
bool Area::crosses(P2 a, P2 b) const {
  if (edges.empty()) return false;
  double x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x), lo = std::min(a.y, b.y), hi = std::max(a.y, b.y);
  for (int r = row(lo), e = row(hi); r <= e; r++)
    for (int i : rows[r]) {
      P2 c = edges[i].a, d = edges[i].b;
      if (std::max(c.x, d.x) < x0 || std::min(c.x, d.x) > x1 || std::max(c.y, d.y) < lo || std::min(c.y, d.y) > hi) continue;
      if ((cross(b - a, c - a) > 0) != (cross(b - a, d - a) > 0) && (cross(d - c, a - c) > 0) != (cross(d - c, b - c) > 0)) return true;
    }
  return false;
}
