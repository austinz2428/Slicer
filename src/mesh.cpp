#include "mesh.h"
#include <cstring>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

static uint64_t mix(uint64_t h) { h ^= h >> 33; h *= 0xff51afd7ed558ccdULL; h ^= h >> 33; h *= 0xc4ceb9fe1a85ec53ULL; return h ^ (h >> 33); }

void Mesh::weld(const std::vector<V3>& c, const std::vector<uint32_t>& colors) {
  struct Key { int64_t x, y, z; bool operator==(const Key& o) const { return x == o.x && y == o.y && z == o.z; } };
  struct Hash { size_t operator()(const Key& k) const { return (size_t)mix(mix(mix((uint64_t)k.x) + (uint64_t)k.y) + (uint64_t)k.z); } };
  std::unordered_map<Key, uint32_t, Hash> seen;
  seen.reserve(c.size());
  auto id = [&](const V3& p) {
    Key k{std::llround(p.x * 1e5), std::llround(p.y * 1e5), std::llround(p.z * 1e5)};
    auto r = seen.emplace(k, (uint32_t)v.size());
    if (r.second) v.push_back(p);
    return r.first->second;
  };
  for (size_t i = 0; i + 2 < c.size(); i += 3) {
    uint32_t a = id(c[i]), b = id(c[i + 1]), d = id(c[i + 2]);
    if (a == b || b == d || d == a) continue;
    t.push_back({a, b, d});
    if (!colors.empty()) color.push_back(colors[i / 3]);
  }
  std::unordered_map<uint64_t, int> edge;
  edge.reserve(t.size() * 2);
  for (auto& f : t) for (int i = 0; i < 3; i++) {
    uint64_t a = f[i], b = f[(i + 1) % 3];
    edge[a < b ? a << 32 | b : b << 32 | a] += a < b ? 1 : -1;
  }
  for (auto& e : edge) openEdges += (size_t)std::abs(e.second);
  if (volume() < 0) { flipped = true; for (auto& f : t) std::swap(f[1], f[2]); }
  bounds();
}

double Mesh::volume() const {
  double s = 0;
  for (auto& f : t) {
    const V3 &a = v[f[0]], &b = v[f[1]], &c = v[f[2]];
    s += a.x * (b.y * c.z - b.z * c.y) + a.y * (b.z * c.x - b.x * c.z) + a.z * (b.x * c.y - b.y * c.x);
  }
  return s / 6;
}

void Mesh::bounds() {
  lo = {1e18, 1e18, 1e18}; hi = {-1e18, -1e18, -1e18};
  for (auto& p : v) {
    lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
    hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
  }
}

void Mesh::place(const Config& c) {
  auto turn = [](double& a, double& b, double deg) {
    if (deg == 0) return;
    double r = deg * 3.14159265358979323846 / 180, s = std::sin(r), k = std::cos(r), x = a * k - b * s;
    b = a * s + b * k; a = x;
  };
  for (auto& p : v) {
    p = {p.x * c.scale / 100, p.y * c.scale / 100, p.z * c.scale / 100};
    turn(p.y, p.z, c.rotate_x); turn(p.z, p.x, c.rotate_y); turn(p.x, p.y, c.rotate_z);
  }
  bounds();
  double dx = c.bed_x / 2 - (lo.x + hi.x) / 2, dy = c.bed_y / 2 - (lo.y + hi.y) / 2, dz = -lo.z;
  for (auto& p : v) { p.x += dx; p.y += dy; p.z += dz; }
  bounds();
}

Mesh meshOf(const std::vector<V3>& c, const std::vector<uint32_t>& colors, const std::string& name) {
  for (auto& q : c) if (!std::isfinite(q.x) || !std::isfinite(q.y) || !std::isfinite(q.z) || std::fabs(q.x) + std::fabs(q.y) + std::fabs(q.z) > 1e6)
    throw std::runtime_error(name + " has broken coordinates");
  bool painted = false; for (uint32_t k : colors) painted |= k != NO_COLOR;
  Mesh m; m.weld(c, painted ? colors : std::vector<uint32_t>());
  if (m.t.empty()) throw std::runtime_error(name + " has no solid triangles");
  return m;
}

Mesh parseStl(const std::string& raw, const std::string& name) {
  std::vector<V3> c;
  uint32_t n = 0;
  if (raw.size() >= 84) memcpy(&n, raw.data() + 80, 4);
  // Many binary files start with the word "solid", so the size decides and not the header.
  if (raw.size() >= 84 && raw.size() >= 84 + (uint64_t)n * 50 && n > 0 && (raw.compare(0, 5, "solid") != 0 || raw.size() == 84 + (uint64_t)n * 50)) {
    c.reserve((size_t)n * 3);
    for (uint32_t i = 0; i < n; i++)
      for (int k = 0; k < 3; k++) {
        float p[3]; memcpy(p, raw.data() + 84 + (size_t)i * 50 + 12 + k * 12, 12);
        c.push_back({p[0], p[1], p[2]});
      }
  } else if (raw.compare(0, 5, "solid") == 0) {
    const char* p = raw.c_str();
    while ((p = strstr(p, "vertex")) != nullptr) {
      p += 6; char* e; V3 q;
      q.x = strtod(p, &e); q.y = strtod(e, &e); q.z = strtod(e, &e);
      if (e == p) throw std::runtime_error(name + " is not a readable STL file");
      p = e; c.push_back(q);
    }
  }
  if (c.size() < 12) throw std::runtime_error(name + (raw.empty() ? " is empty" : " is not a readable STL file, or it is cut off"));
  return meshOf(c, {}, name);
}

// ---- slicing -------------------------------------------------------------------------------------------------------

namespace {
struct Seg { Point64 a{0, 0}, b{0, 0}; uint64_t ka = 0, kb = 0; bool used = false; };

// Joins the cuts of one layer into closed loops. Each cut starts and ends on a mesh edge, and the neighbouring triangle
// starts on the very edge this one ended on, so on a sound mesh this is a lookup and never a distance guess.
Paths64 chain(std::vector<Seg>& s, size_t& repaired) {
  std::unordered_multimap<uint64_t, size_t> from;
  from.reserve(s.size());
  for (size_t i = 0; i < s.size(); i++) from.emplace(s[i].ka, i);
  Paths64 closed, open;
  std::unordered_map<uint64_t, int> ends;
  for (auto& q : s) ends[q.kb]++;
  auto run = [&](size_t i) {
    Path64 p; uint64_t first = s[i].ka;
    for (;;) {
      s[i].used = true; p.push_back(s[i].a);
      if (s[i].kb == first) { closed.push_back(std::move(p)); return; }
      auto r = from.equal_range(s[i].kb);
      size_t nx = s.size();
      for (auto it = r.first; it != r.second; ++it) if (!s[it->second].used) { nx = it->second; break; }
      if (nx == s.size()) { p.push_back(s[i].b); open.push_back(std::move(p)); return; }
      i = nx;
    }
  };
  for (size_t i = 0; i < s.size(); i++) if (!s[i].used && !ends.count(s[i].ka)) run(i);  // holes in the mesh start here
  for (size_t i = 0; i < s.size(); i++) if (!s[i].used) run(i);
  // Whatever stayed open belongs to a torn mesh: close each piece against the nearest loose end.
  while (!open.empty()) {
    Path64 p = std::move(open.back()); open.pop_back(); repaired++;
    for (;;) {
      auto d2 = [&](const Point64& q) { double x = double(q.x - p.back().x), y = double(q.y - p.back().y); return x * x + y * y; };
      double best = d2(p.front()); size_t k = open.size();
      for (size_t i = 0; i < open.size(); i++) if (d2(open[i].front()) < best) { best = d2(open[i].front()); k = i; }
      if (k == open.size()) break;
      p.insert(p.end(), open[k].begin(), open[k].end()); open.erase(open.begin() + k);
    }
    closed.push_back(std::move(p));
  }
  return closed;
}
}  // namespace

SliceResult sliceMesh(const Mesh& m, const Config& c) {
  SliceResult r;
  double H = m.hi.z;
  int n = 1 + std::max(0, (int)std::floor((H - c.first_layer_height) / c.layer_height + 0.5));
  for (int i = 0; i < n; i++) {
    r.height.push_back(i ? c.layer_height : c.first_layer_height);
    r.top.push_back(c.first_layer_height + i * c.layer_height);
  }
  auto cut = [&](int i) { return r.top[i] - r.height[i] / 2; };  // each layer shows the model at its middle
  std::vector<std::vector<uint32_t>> bucket(n);
  for (uint32_t i = 0; i < m.t.size(); i++) {
    double a = m.v[m.t[i][0]].z, b = m.v[m.t[i][1]].z, d = m.v[m.t[i][2]].z;
    double lo = std::min({a, b, d}), hi = std::max({a, b, d});
    int k = std::max(0, (int)std::floor((lo - c.first_layer_height) / c.layer_height) - 1);
    for (; k < n && cut(k) <= hi; k++) if (cut(k) > lo) bucket[k].push_back(i);
  }
  r.layers.resize(n);
  std::vector<size_t> rep(n, 0);
  parallelFor(n, (int)c.threads, [&](size_t L) {
    double z = cut((int)L);
    std::vector<Seg> segs; segs.reserve(bucket[L].size());
    for (uint32_t ti : bucket[L]) {
      auto& f = m.t[ti]; Seg s; int got = 0;
      for (int i = 0; i < 3; i++) {
        uint32_t a = f[i], b = f[(i + 1) % 3];
        bool ua = m.v[a].z >= z, ub = m.v[b].z >= z;   // a corner exactly on the plane counts as above, so it never touches
        if (ua == ub) continue;
        uint32_t lo = std::min(a, b), hi = std::max(a, b);  // same order from both sides gives the same point, bit for bit
        const V3 &p = m.v[lo], &q = m.v[hi];
        double t = (z - p.z) / (q.z - p.z);
        Point64 pt = units({p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t});
        uint64_t key = (uint64_t)lo << 32 | hi;
        if (ua) { s.a = pt; s.ka = key; } else { s.b = pt; s.kb = key; }
        got++;
      }
      if (got == 2) segs.push_back(s);
    }
    Paths64 loops = chain(segs, rep[L]);
    // Positive winding merges overlapping bodies and keeps cavities.
    loops = Clipper2Lib::Union(loops, Clipper2Lib::FillRule::Positive);
    r.layers[L] = Clipper2Lib::SimplifyPaths(loops, 0.01 * SCALE);
  });
  for (size_t x : rep) r.repaired += x;
  return r;
}
