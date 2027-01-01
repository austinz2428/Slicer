// Narrow areas (thin walls, and slivers left between wall loops) get lines that follow their middle and change width to
// fit. The middle comes from a Delaunay triangulation of the outline: every triangle edge that crosses the area is a
// chord, its midpoint lies on the centre line and its length is the local width.
#include <queue>
#include <unordered_map>
#include "clipper2/clipper.triangulation.h"
#include "toolpath.h"

std::atomic<int> thinFailures{0};

namespace {
struct Node { P2 p; double w; std::vector<int> next; bool dead = false; };

// Points every `step`. Clipper2's triangulation throws points on a straight line away, so the new ones sit about a
// micron to the left and right of the line in turn.
Path64 resample(const Path64& p, double step, double nudge) {
  Path64 r;
  for (size_t i = 0; i < p.size(); i++) {
    P2 a = mm(p[i]), b = mm(p[(i + 1) % p.size()]), d = b - a; double L = len(d);
    if (L < 1e-9) continue;
    int n = std::max(1, (int)std::ceil(L / step));
    for (int k = 0; k < n; k++) {
      P2 side = P2{-d.y / L, d.x / L} * (k % 2 ? nudge : -nudge);
      Point64 q = k ? units(a + d * (double(k) / n) + side) : p[i];
      if (r.empty() || r.back() != q) r.push_back(q);
    }
  }
  while (r.size() > 1 && r.back() == r.front()) r.pop_back();
  return r;
}

std::vector<Node> skeleton(const Paths64& isl) {
  std::vector<Node> g;
  Paths64 dense, tris;
  bool ok = false;
  for (double nudge : {0.001, 0.0017, 0.0006}) {
    dense.clear(); tris.clear();
    for (auto& p : isl) { Path64 q = resample(p, 0.15, nudge); if (q.size() > 2) dense.push_back(q); }
    if ((ok = Clipper2Lib::Triangulate(dense, tris) == Clipper2Lib::TriangulateResult::success)) break;
  }
  if (!ok) { thinFailures++; return g; }
  struct H { size_t operator()(const std::pair<Point64, Point64>& e) const {
    return std::hash<int64_t>()(e.first.x * 73856093 ^ e.first.y * 19349663 ^ e.second.x * 83492791 ^ e.second.y * 50331653); } };
  std::unordered_map<std::pair<Point64, Point64>, std::pair<int, int>, H> edges;  // edge -> uses, node
  auto key = [](Point64 a, Point64 b) { return a.x < b.x || (a.x == b.x && a.y < b.y) ? std::make_pair(a, b) : std::make_pair(b, a); };
  for (auto& t : tris) if (t.size() == 3) for (int i = 0; i < 3; i++) edges.emplace(key(t[i], t[(i + 1) % 3]), std::make_pair(0, -1)).first->second.first++;
  auto link = [&](int a, int b) { g[a].next.push_back(b); g[b].next.push_back(a); };
  for (auto& t : tris) if (t.size() == 3) {
    int in[3], n = 0;
    for (int i = 0; i < 3; i++) {
      auto it = edges.find(key(t[i], t[(i + 1) % 3]));
      if (it->second.first < 2) continue;
      if (it->second.second < 0) {
        it->second.second = (int)g.size();
        P2 a = mm(t[i]), b = mm(t[(i + 1) % 3]);
        g.push_back({(a + b) * 0.5, dist(a, b), {}});
      }
      in[n++] = it->second.second;
    }
    if (n == 2) link(in[0], in[1]);
    if (n == 3) {
      P2 a = mm(t[0]), b = mm(t[1]), c = mm(t[2]);
      double la = dist(b, c), lb = dist(c, a), lc = dist(a, b), s = (la + lb + lc) / 2;
      double w = la * lb * lc / std::max(1e-9, 2 * std::sqrt(std::max(0.0, s * (s - la) * (s - lb) * (s - lc))));  // circumcircle
      g.push_back({(a + b + c) * (1 / 3.0), std::min(w, std::max({la, lb, lc})), {}});
      for (int i = 0; i < 3; i++) link((int)g.size() - 1, in[i]);
    }
  }
  return g;
}

// Corners of the outline grow little side branches on the centre line. Remove those shorter than the area is wide.
void prune(std::vector<Node>& g) {
  auto cutAt = [&](int a, int b) { auto& n = g[a].next; n.erase(std::remove(n.begin(), n.end(), b), n.end()); };
  using Item = std::pair<double, int>;
  std::priority_queue<Item, std::vector<Item>, std::greater<Item>> q;
  auto branch = [&](int leaf, std::vector<int>& way, int& junction) {
    double l = 0; int prev = -1, at = leaf;
    for (;;) {
      way.push_back(at); int nx = -1;
      for (int k : g[at].next) if (k != prev) nx = k;
      if (nx < 0) { junction = -1; return l; }
      l += dist(g[at].p, g[nx].p);
      if (g[nx].next.size() != 2) { junction = g[nx].next.size() > 2 ? nx : -1; return l; }
      prev = at; at = nx;
    }
  };
  for (int i = 0; i < (int)g.size(); i++) if (g[i].next.size() == 1) { std::vector<int> w; int j; double l = branch(i, w, j); if (j >= 0) q.push({l, i}); }
  while (!q.empty()) {
    Item it = q.top(); q.pop();
    if (g[it.second].dead || g[it.second].next.size() != 1) continue;
    std::vector<int> way; int j; double l = branch(it.second, way, j);
    if (j < 0) continue;
    if (l > it.first + 1e-9) { q.push({l, it.second}); continue; }  // grew because a neighbour branch is gone
    if (l > g[j].w * 0.9) continue;
    cutAt(j, way.back());
    for (int k : way) { g[k].dead = true; g[k].next.clear(); }
  }
}

struct Line { std::vector<P2> p; std::vector<double> w; bool closed; };

std::vector<Line> trace(const std::vector<Node>& g) {
  std::vector<Line> out;
  std::vector<std::vector<char>> used(g.size());
  for (size_t i = 0; i < g.size(); i++) used[i].assign(g[i].next.size(), 0);
  auto mark = [&](int a, int b) { for (size_t k = 0; k < g[a].next.size(); k++) if (g[a].next[k] == b && !used[a][k]) { used[a][k] = 1; return; } };
  auto run = [&](int s, size_t k) {
    Line l; l.closed = false; int at = s, nx = g[s].next[k];
    l.p.push_back(g[s].p); l.w.push_back(g[s].w);
    for (;;) {
      mark(at, nx); mark(nx, at);
      if (nx == s && g[s].next.size() == 2) { l.closed = true; break; }
      l.p.push_back(g[nx].p); l.w.push_back(g[nx].w);
      if (g[nx].next.size() != 2) break;
      int nn = -1;
      for (size_t i = 0; i < 2; i++) if (!used[nx][i]) nn = g[nx].next[i];
      if (nn < 0) break;
      at = nx; nx = nn;
    }
    if (l.p.size() > 1) out.push_back(l);
  };
  for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < (int)g.size(); i++)
      if (!g[i].dead && (pass || g[i].next.size() != 2)) for (size_t k = 0; k < g[i].next.size(); k++) if (!used[i][k]) run(i, k);
  return out;
}

void smooth(Line& l) {
  size_t n = l.p.size();
  if (n < 3) return;
  for (int it = 0; it < 3; it++) {
    auto p = l.p; auto w = l.w;
    for (size_t i = 0; i < n; i++) {
      if (!l.closed && (i == 0 || i == n - 1)) continue;
      size_t a = (i + n - 1) % n, b = (i + 1) % n;
      l.p[i] = p[a] * 0.25 + p[i] * 0.5 + p[b] * 0.25; l.w[i] = w[a] * 0.25 + w[i] * 0.5 + w[b] * 0.25;
    }
  }
}

// Keep only the points that bend the line by 0.01 mm or change its width by 0.02 mm.
void thinOut(Path& t) {
  size_t n = t.pts.size();
  if (n < 3) return;
  std::vector<char> keep(n, 0); keep[0] = keep[n - 1] = 1;
  std::vector<std::pair<size_t, size_t>> st{{0, n - 1}};
  while (!st.empty()) {
    auto s = st.back(); st.pop_back();
    double worst = 1; size_t at = 0; P2 d = t.pts[s.second] - t.pts[s.first]; double L = len(d);
    for (size_t i = s.first + 1; i < s.second; i++) {
      P2 r = t.pts[i] - t.pts[s.first];
      double u = L > 1e-9 ? std::max(0.0, std::min(1.0, dot(r, d) / (L * L))) : 0;
      double e = std::max(len(r - d * u) / 0.01, std::fabs(t.w[i] - (t.w[s.first] + (t.w[s.second] - t.w[s.first]) * u)) / 0.02);
      if (e > worst) { worst = e; at = i; }
    }
    if (at) { keep[at] = 1; st.push_back({s.first, at}); st.push_back({at, s.second}); }
  }
  size_t k = 0;
  for (size_t i = 0; i < n; i++) if (keep[i]) { t.pts[k] = t.pts[i]; t.w[k++] = t.w[i]; }
  t.pts.resize(k); t.w.resize(k);
}
}  // namespace

std::vector<Path> fillThin(const Paths64& a, double spacing, double narrowest, double shortest, Role role) {
  std::vector<Path> out;
  // A hair of extra shrink separates pieces that only touch in a point, which the triangulation cannot take.
  Paths64 clean = Clipper2Lib::SimplifyPaths(grow(grow(a, -narrowest / 2), narrowest / 2 - 0.002), 0.003 * SCALE);
  for (auto& isl : islands(clean)) {
    if (area(isl) < narrowest * shortest * 0.5) continue;
    auto g = skeleton(isl);
    prune(g);
    for (Line& l : trace(g)) {
      smooth(l);
      if (l.closed) { l.p.push_back(l.p[0]); l.w.push_back(l.w[0]); }
      size_t n = l.p.size(); double total = 0;
      for (size_t i = 1; i < n; i++) total += dist(l.p[i - 1], l.p[i]);
      if (total < shortest) continue;
      // One line up to 1.5 spacings, a side by side pair above that. Short flips between the two follow their neighbour.
      std::vector<char> two(n);
      for (size_t i = 0; i < n; i++) two[i] = l.w[i] > spacing * 1.5;
      for (size_t i = 0; i < n;) {
        size_t j = i; double run = 0;
        while (j + 1 < n && two[j + 1] == two[i]) { j++; run += dist(l.p[j - 1], l.p[j]); }
        if (run < 1 && i > 0) for (size_t k = i; k <= j; k++) two[k] = two[i - 1];
        i = j + 1;
      }
      for (size_t i = 0; i + 1 < n;) {
        size_t j = i + 1;
        while (j + 1 < n && two[j] == two[i]) j++;
        int beads = two[i] ? 2 : 1;
        for (int b = 0; b < beads; b++) {
          Path t; t.role = role;
          for (size_t k = i; k <= j; k++) {
            P2 q = l.p[k]; double w = std::min(l.w[k], spacing * 2);
            if (beads == 2) {
              P2 d = l.p[std::min(k + 1, n - 1)] - l.p[k ? k - 1 : 0]; double L = len(d);
              if (l.closed && (k == 0 || k == n - 1)) { d = l.p[1] - l.p[n - 2]; L = len(d); }
              if (L < 1e-9) continue;
              q = q + P2{-d.y / L, d.x / L} * (w / 4 * (b ? -1 : 1)); w /= 2;
            }
            t.pts.push_back(q); t.w.push_back((float)std::max(w, narrowest));
          }
          if (t.pts.size() < 2) continue;
          if (b) { std::reverse(t.pts.begin(), t.pts.end()); std::reverse(t.w.begin(), t.w.end()); }
          thinOut(t);
          out.push_back(std::move(t));
        }
        i = j;
      }
    }
  }
  return out;
}
