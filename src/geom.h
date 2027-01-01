#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>
#include "clipper2/clipper.h"

using Clipper2Lib::Path64;
using Clipper2Lib::Paths64;
using Clipper2Lib::Point64;

// Outlines are whole numbers of 0.1 micron, so unions and offsets are exact and never drift.
const double SCALE = 10000.0;

struct P2 { double x = 0, y = 0; };
inline P2 operator+(P2 a, P2 b) { return {a.x + b.x, a.y + b.y}; }
inline P2 operator-(P2 a, P2 b) { return {a.x - b.x, a.y - b.y}; }
inline P2 operator*(P2 a, double k) { return {a.x * k, a.y * k}; }
inline double dot(P2 a, P2 b) { return a.x * b.x + a.y * b.y; }
inline double cross(P2 a, P2 b) { return a.x * b.y - a.y * b.x; }
inline double len(P2 a) { return std::sqrt(dot(a, a)); }
inline double dist(P2 a, P2 b) { return len(a - b); }
inline P2 mm(const Point64& p) { return {p.x / SCALE, p.y / SCALE}; }
inline Point64 units(P2 p) { return Point64((int64_t)std::llround(p.x * SCALE), (int64_t)std::llround(p.y * SCALE)); }

inline Paths64 grow(const Paths64& p, double d) {
  if (p.empty() || d == 0) return p;
  return Clipper2Lib::InflatePaths(p, d * SCALE, Clipper2Lib::JoinType::Miter, Clipper2Lib::EndType::Polygon, 2.0);
}
inline Paths64 unite(const Paths64& a, const Paths64& b) { return Clipper2Lib::Union(a, b, Clipper2Lib::FillRule::NonZero); }
inline Paths64 minus(const Paths64& a, const Paths64& b) {
  return a.empty() || b.empty() ? a : Clipper2Lib::Difference(a, b, Clipper2Lib::FillRule::NonZero);
}
inline Paths64 common(const Paths64& a, const Paths64& b) {
  return a.empty() || b.empty() ? Paths64() : Clipper2Lib::Intersect(a, b, Clipper2Lib::FillRule::NonZero);
}
inline Paths64 opened(const Paths64& p, double r) { return grow(grow(p, -r), r); }  // drops everything narrower than 2r
inline double area(const Paths64& p) { return Clipper2Lib::Area(p) / (SCALE * SCALE); }

// Splits an area into separate pieces, each an outline followed by its holes.
std::vector<Paths64> islands(const Paths64& p);
// Drops pieces smaller than `mm2`.
Paths64 dropSmall(const Paths64& p, double mm2);

// Point tests and line tests against one area, sorted into rows so big outlines stay quick.
class Area {
 public:
  explicit Area(const Paths64& p);
  bool inside(P2 p) const;
  bool crosses(P2 a, P2 b) const;   // does a-b cut any outline?
  bool holds(P2 a, P2 b) const { return inside(a) && inside(b) && !crosses(a, b); }
  bool empty() const { return edges.empty(); }
 private:
  struct Edge { P2 a, b; };
  std::vector<Edge> edges;
  std::vector<std::vector<int>> rows;
  double y0 = 0, step = 1;
  int row(double y) const { return std::max(0, std::min((int)rows.size() - 1, (int)std::floor((y - y0) / step))); }
};

template <class F> void parallelFor(size_t n, int threads, F f) {
  if (threads <= 0) threads = std::max(1u, std::thread::hardware_concurrency());
  threads = (int)std::min<size_t>(threads, n);
  std::atomic<size_t> next{0};
  std::exception_ptr err; std::mutex m;
  auto work = [&] {
    try { for (size_t i; (i = next++) < n;) f(i); }
    catch (...) { std::lock_guard<std::mutex> l(m); err = std::current_exception(); next = n; }
  };
  std::vector<std::thread> t;
  for (int i = 1; i < threads; i++) t.emplace_back(work);
  work();
  for (auto& x : t) x.join();
  if (err) std::rethrow_exception(err);
}
