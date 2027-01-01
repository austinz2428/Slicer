// Supports: plain lines, a crossed grid, or trees whose branches lean around the part and join on the way down.
#include "toolpath.h"

namespace {
const double PI = 3.14159265358979323846;
const double TIP = 0.8, THICKEST = 5, LEAN = 0.84;  // branch radius at the tip and at most, mm, and sideways mm per mm of height (40 degrees)
const double SPREAD = 4.5;                           // mm between branch tips

struct Plans { std::vector<Paths64> body, face; };  // per layer: the support itself, and the dense layers that touch the part

Paths64 simple(const Paths64& p) { return Clipper2Lib::SimplifyPaths(p, 0.03 * SCALE); }
Path64 disc(P2 c, double r) {
  Path64 p; for (int i = 0; i < 20; i++) p.push_back(units({c.x + r * std::cos(i * PI / 10), c.y + r * std::sin(i * PI / 10)}));
  return p;
}
// Moves p to just outside an area it is in. False when that is further than `most`.
bool escape(P2& p, const Paths64& a, double most) {
  double best = most; P2 to = p; bool found = false;
  for (auto& c : a) for (size_t i = 0; i < c.size(); i++) {
    P2 u = mm(c[i]), v = mm(c[(i + 1) % c.size()]), d = v - u;
    double l = dot(d, d), t = l > 0 ? std::max(0.0, std::min(1.0, dot(p - u, d) / l)) : 0;
    P2 q = u + d * t; double e = dist(p, q);
    if (e < best) { best = e; found = true; to = e > 1e-6 ? p + (q - p) * ((e + 0.01) / e) : q; }
  }
  if (found) p = to;
  return found;
}

// The empty space kept around the part, including the gap above it for support that stands on the model.
Paths64 keepOut(const std::vector<Paths64>& R, int L, const Config& c) {
  Paths64 b = grow(R[L], c.support_gap_xy);
  for (int k = 1; k <= (int)c.support_gap_layers && L - k >= 0; k++) b = unite(b, R[L - k]);
  return b;
}

Plans columns(const std::vector<Layer>& out, const std::vector<Paths64>& R, const std::vector<Paths64>& need, const Config& c) {
  int n = (int)R.size(), gap = (int)c.support_gap_layers;
  Plans s; s.body.resize(n); s.face.resize(n);
  std::vector<Paths64> sup(n), shadow(c.support_bed_only > 0 ? n : 0);
  for (int L = 1; L < (int)shadow.size(); L++) shadow[L] = simple(unite(shadow[L - 1], R[L - 1]));  // everything with some of the part below it
  Paths64 carry;
  for (int L = n - 1; L >= 0; L--) {
    if (L + 1 + gap < n) carry = unite(carry, need[L + 1 + gap]);
    if (carry.empty()) continue;
    carry = simple(carry);
    sup[L] = minus(carry, keepOut(R, L, c));
    if (!shadow.empty()) sup[L] = minus(sup[L], grow(shadow[L], c.support_gap_xy));
    sup[L] = dropSmall(opened(sup[L], 0.4), 1);
    carry = minus(carry, grow(R[L], c.support_gap_xy));
  }
  parallelFor(n, (int)c.threads, [&](size_t L) {
    if (sup[L].empty()) return;
    for (size_t k = L + 1 + gap; k <= L + 2 + gap && k < (size_t)n; k++) s.face[L] = unite(s.face[L], need[k]);
    s.face[L] = common(sup[L], s.face[L]);
    s.body[L] = opened(minus(sup[L], s.face[L]), c.spacing(out[L].h) / 2);
  });
  return s;
}

struct Node { P2 p; double r; };

Plans trees(const std::vector<Layer>& out, const std::vector<Paths64>& R, const std::vector<Paths64>& need, const Config& c) {
  int n = (int)R.size(), gap = (int)c.support_gap_layers;
  Plans s; s.body.resize(n); s.face.resize(n);
  int top = n - 1; while (top > 0 && need[top].empty()) top--;
  if (!top) return s;
  // hit: a tip here would touch the part. trap: from here no branch can lean far enough to reach the bed.
  std::vector<Paths64> hit(n), trap(n);
  parallelFor(top + 1, (int)c.threads, [&](size_t L) { hit[L] = simple(grow(R[L], c.support_gap_xy + TIP)); });
  trap[0] = hit[0];
  for (int L = 1; L <= top; L++) trap[L] = simple(unite(hit[L], grow(trap[L - 1], -LEAN * out[L - 1].h)));

  std::vector<Node> nodes; std::vector<Paths64> tips(n);
  auto byX = [](const Node& a, const Node& b) { return a.p.x < b.p.x; };
  for (int L = top - 1 - gap; L >= 0; L--) {
    double step = LEAN * out[L].h;
    Area inHit(hit[L]), inTrap(trap[L]), part(R[L]);
    // Lean every branch towards its nearest neighbour when the two can still meet above the bed.
    std::sort(nodes.begin(), nodes.end(), byX);
    std::vector<Node> moved;
    for (size_t i = 0; i < nodes.size(); i++) {
      double best = 2 * LEAN * out[L].z; int to = -1;
      for (int side : {-1, 1}) for (int j = (int)i + side; j >= 0 && j < (int)nodes.size(); j += side) {
        if (std::fabs(nodes[j].p.x - nodes[i].p.x) >= best) break;
        double d = dist(nodes[i].p, nodes[j].p); if (d < best) { best = d; to = j; }
      }
      Node m = nodes[i]; P2 from = m.p;
      if (to >= 0 && best > 1e-6) m.p = from + (nodes[to].p - from) * (std::min(step, best / 2) / best);
      if (inTrap.inside(m.p)) {
        // Joining a neighbour would close the way to the bed, so go around the part. With no way down at all, stand on it.
        P2 around = from;
        if (!inTrap.inside(from) || escape(around, trap[L], step * 1.5)) m.p = around;
        else if (inHit.inside(m.p)) { m.p = from; if (inHit.inside(from)) escape(m.p, hit[L], step * 1.5); }
      }
      if (part.inside(m.p)) continue;
      m.r = std::max(m.r, std::min(THICKEST, m.r + 0.07 * out[L].h));
      moved.push_back(m);
    }
    std::sort(moved.begin(), moved.end(), byX);
    nodes.clear();
    std::vector<char> gone(moved.size(), 0);
    for (size_t i = 0; i < moved.size(); i++) if (!gone[i]) {
      Node a = moved[i];
      for (size_t j = i + 1; j < moved.size() && moved[j].p.x - a.p.x < 0.5; j++) if (!gone[j] && dist(a.p, moved[j].p) < 0.5) {
        const Node& b = moved[j]; double wa = a.r * a.r, wb = b.r * b.r;
        a.p = (a.p * wa + b.p * wb) * (1 / (wa + wb)); a.r = std::min(THICKEST, std::sqrt(wa + wb)); gone[j] = 1;
      }
      nodes.push_back(a);
    }
    // New tips under everything that starts hanging here: along its edge first, then across the middle.
    if (!need[L + 1 + gap].empty()) {
      std::vector<P2> had; for (auto& m : nodes) had.push_back(m.p);
      auto tip = [&](P2 p) {
        if (c.support_bed_only > 0 ? inTrap.inside(p) && !escape(p, trap[L], 2.5) : inHit.inside(p) && !escape(p, hit[L], 2)) return;
        if (part.inside(p)) return;
        for (auto& q : had) if (dist(p, q) < SPREAD * 0.75) return;
        had.push_back(p); nodes.push_back({p, TIP});
      };
      for (auto& isl : islands(need[L + 1 + gap])) {
        Paths64 rim = grow(isl, -0.6);
        if (rim.empty()) rim = grow(isl, -0.3);
        for (auto& path : rim) {
          double left = 0;
          for (size_t i = 0; i < path.size(); i++) {
            P2 a = mm(path[i]), b = mm(path[(i + 1) % path.size()]); double d = dist(a, b);
            for (; left <= d; left += SPREAD) tip(d > 0 ? a + (b - a) * (left / d) : a);
            left -= d;
          }
        }
        auto box = Clipper2Lib::GetBounds(isl); Area in(isl);
        for (double y = std::ceil(box.top / SCALE / SPREAD) * SPREAD; y * SCALE < box.bottom; y += SPREAD)
          for (double x = std::ceil(box.left / SCALE / SPREAD) * SPREAD; x * SCALE < box.right; x += SPREAD) if (in.inside({x, y})) tip({x, y});
      }
      Paths64 near;
      for (auto& q : had) near.push_back(disc(q, SPREAD * 1.2));
      tips[L] = common(need[L + 1 + gap], unite(near, {}));  // the roof covers only what the branches can carry
    }
    for (auto& m : nodes) s.body[L].push_back(disc(m.p, m.r + std::max(0, 3 - L) * 0.6));  // a wider foot on the bed
  }
  parallelFor(n, (int)c.threads, [&](size_t L) {
    s.face[L] = L + 1 < (size_t)n ? unite(tips[L], tips[L + 1]) : tips[L];
    if (s.body[L].empty() && s.face[L].empty()) return;
    Paths64 no = keepOut(R, (int)L, c);
    s.face[L] = opened(minus(s.face[L], no), 0.2);
    s.body[L] = minus(unite(s.body[L], {}), no);
  });
  // From the bed up, keep only what the layer below can carry. That trims the thick side of a branch that passes over the part.
  Paths64 last;
  for (int L = 0; L < n; L++) {
    if (L) {
      Paths64 hold = c.support_bed_only > 0 || L <= gap ? last : unite(last, R[L - 1 - gap]);
      s.body[L] = common(s.body[L], grow(hold, LEAN * out[L].h + 0.05));
      s.face[L] = common(s.face[L], grow(hold, SPREAD * 1.2));
    }
    s.body[L] = simple(opened(s.body[L], 0.2));
    last = s.face[L].empty() ? s.body[L] : unite(s.body[L], s.face[L]);
    s.body[L] = opened(minus(s.body[L], s.face[L]), 0.2);
  }
  return s;
}
}  // namespace

void makeSupports(std::vector<Layer>& out, const std::vector<Paths64>& R, const Config& c) {
  int n = (int)R.size();
  std::vector<Paths64> need(n);
  parallelFor(n, (int)c.threads, [&](size_t L) {
    if (!L) return;
    double reach = out[L].h * std::tan(c.support_angle * PI / 180);
    need[L] = grow(opened(minus(R[L], grow(R[L - 1], reach)), 0.1), 0.6);
  });
  bool tree = c.support_type == "tree";
  Plans s = tree ? trees(out, R, need, c) : columns(out, R, need, c);
  Area none{Paths64()};
  parallelFor(n, (int)c.threads, [&](size_t L) {
    double sp = c.spacing(out[L].h), pitch = L ? c.support_spacing : sp * 2;
    auto& to = out[L].support;
    auto add = [&](std::vector<Path> from) { for (auto& p : from) to.push_back(std::move(p)); };
    if (tree && L) {  // hollow branches: one wall, and a second one where they are thick
      Paths64 in = s.body[L];
      for (int i = 0; i < 2 && !in.empty(); i++) { add(loops(grow(in, -sp / 2), sp, Support, none)); in = opened(grow(in, -sp), 1); }
    }
    else if (c.support_type == "grid" && L) for (int k = 0; k < 2; k++) add(fillLines(grow(s.body[L], -sp / 2), k * 90, pitch, sp, pitch * 2.5, Support));
    else add(fillLines(grow(s.body[L], -sp / 2), 0, pitch, sp, pitch * 2.5, Support));
    add(fillLines(grow(s.face[L], -sp / 2), 90, sp * 1.5, sp, sp * 4, Interface));
  });
}
