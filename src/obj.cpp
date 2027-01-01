#include <algorithm>
#include <cstring>
#include <map>
#include <stdexcept>
#include "model.h"

namespace {
// Calls f(word, rest) for every line. A backslash at the end of a line joins it to the next one.
template <class F> void eachLine(const std::string& raw, F f) {
  const char *p = raw.data(), *end = p + raw.size(); std::string joined;
  while (p < end) {
    const char* e = (const char*)memchr(p, '\n', (size_t)(end - p)); if (!e) e = end;
    const char *a = p, *b = e; p = e < end ? e + 1 : end;
    while (b > a && (b[-1] == '\r' || b[-1] == ' ' || b[-1] == '\t')) b--;
    if (b > a && b[-1] == '\\') { joined.append(a, b - 1); joined += ' '; if (p < end) continue; a = b; }
    if (!joined.empty()) { joined.append(a, b); a = joined.data(); b = a + joined.size(); }
    while (a < b && (*a == ' ' || *a == '\t')) a++;
    const char* w = a; while (w < b && *w != ' ' && *w != '\t') w++;
    const char* r = w; while (r < b && (*r == ' ' || *r == '\t')) r++;
    if (w > a && *a != '#') f(std::string(a, w), r, b);
    joined.clear();
  }
}
uint32_t pack(double r, double g, double b) {
  auto byte = [](double v) { return (uint32_t)(std::min(1.0, std::max(0.0, v)) * 255 + 0.5); };
  return byte(r) << 16 | byte(g) << 8 | byte(b);
}

// Cuts a polygon into triangles by snipping off one corner at a time, so dents stay dents.
void snip(const std::vector<V3>& v, std::vector<uint32_t> f, std::vector<std::array<uint32_t, 3>>& out) {
  V3 n{0, 0, 0};
  for (size_t i = 0; i < f.size(); i++) { const V3 &a = v[f[i]], &b = v[f[(i + 1) % f.size()]]; n.x += (a.y - b.y) * (a.z + b.z); n.y += (a.z - b.z) * (a.x + b.x); n.z += (a.x - b.x) * (a.y + b.y); }
  double ax = std::fabs(n.x), ay = std::fabs(n.y), az = std::fabs(n.z);
  auto flat = [&](uint32_t i) { const V3& p = v[i]; return az >= ax && az >= ay ? P2{n.z < 0 ? p.y : p.x, n.z < 0 ? p.x : p.y} : ax >= ay ? P2{n.x < 0 ? p.z : p.y, n.x < 0 ? p.y : p.z} : P2{n.y < 0 ? p.x : p.z, n.y < 0 ? p.z : p.x}; };
  while (f.size() > 3 && f.size() < 5000) {
    size_t k = f.size(), best = k;
    for (size_t i = 0; i < k && best == k; i++) {
      uint32_t ia = f[(i + k - 1) % k], ib = f[i], ic = f[(i + 1) % k]; P2 a = flat(ia), b = flat(ib), c = flat(ic);
      if (cross(b - a, c - b) <= 0) continue;
      bool clear = true;
      for (size_t j = 0; j < k && clear; j++) {
        if (f[j] == ia || f[j] == ib || f[j] == ic) continue;
        P2 q = flat(f[j]); clear = !(cross(b - a, q - a) >= 0 && cross(c - b, q - b) >= 0 && cross(a - c, q - c) >= 0);
      }
      if (clear) best = i;
    }
    if (best == k) break;  // crossing or flat: the fan below still keeps every edge
    out.push_back({f[(best + k - 1) % k], f[best], f[(best + 1) % k]}); f.erase(f.begin() + (long)best);
  }
  for (size_t i = 1; i + 1 < f.size(); i++) out.push_back({f[0], f[i], f[i + 1]});
}
}  // namespace

std::vector<std::string> objLibraries(const std::string& raw) {
  std::vector<std::string> r;
  eachLine(raw, [&](const std::string& w, const char* a, const char* b) { if (w == "mtllib" && b > a && std::find(r.begin(), r.end(), std::string(a, b)) == r.end()) r.push_back(std::string(a, b)); });
  return r;
}

Model parseObj(const std::string& raw, const std::string& name, const std::string& mtl) {
  std::map<std::string, uint32_t> paint; std::string now;
  eachLine(mtl, [&](const std::string& w, const char* a, const char* b) {
    double r, g, c;
    if (w == "newmtl") now.assign(a, b);
    else if (w == "Kd" && readNumber(a, b, r) && readNumber(a, b, g) && readNumber(a, b, c)) paint[now] = pack(r, g, c);
  });
  std::vector<V3> v, rgb; std::vector<std::array<uint32_t, 3>> tris; std::vector<uint32_t> face; Soup s;
  uint32_t color = NO_COLOR; double brightest = 0; bool named = false; std::vector<uint32_t> own;
  eachLine(raw, [&](const std::string& w, const char* a, const char* b) {
    if (w == "v") {
      double n[7]; int k = 0; while (k < 7 && readNumber(a, b, n[k])) k++;
      if (k < 3) throw std::runtime_error(name + " is not a readable OBJ file");
      v.push_back({n[0], n[1], n[2]});
      if (k >= 6) { rgb.resize(v.size(), {-1, -1, -1}); rgb.back() = {n[k - 3], n[k - 2], n[k - 1]}; brightest = std::max({brightest, n[k - 3], n[k - 2], n[k - 1]}); }
    } else if (w == "f") {
      face.clear();
      while (a < b) {
        double n; if (!readNumber(a, b, n)) break;
        int64_t i = (int64_t)n; i = i < 0 ? (int64_t)v.size() + i : i - 1;  // counts from 1, or back from the newest
        if (i < 0 || i >= (int64_t)v.size()) throw std::runtime_error(name + " has a face that uses a missing corner, the file may be cut off");
        face.push_back((uint32_t)i);
        while (a < b && *a != ' ' && *a != '\t') a++;  // texture and normal numbers
      }
      if (face.size() < 3) return;
      size_t from = tris.size();
      if (face.size() == 3) tris.push_back({face[0], face[1], face[2]}); else snip(v, face, tris);
      own.resize(own.size() + tris.size() - from, color);
    } else if (w == "usemtl") { named = true; auto it = paint.find(std::string(a, b)); color = it == paint.end() ? NO_COLOR : it->second; }
  });
  if (tris.empty()) throw std::runtime_error(name + (v.empty() ? " is not a readable OBJ file" : " has points but no faces, so there is nothing to print"));
  if (!rgb.empty()) rgb.resize(v.size(), {-1, -1, -1});
  double k = brightest > 1 ? 1.0 / 255 / 3 : 1.0 / 3;
  for (size_t i = 0; i < tris.size(); i++) {
    auto& t = tris[i];
    for (uint32_t c : t) s.corners.push_back(v[c]);
    if (!rgb.empty() && rgb[t[0]].x >= 0 && rgb[t[1]].x >= 0 && rgb[t[2]].x >= 0) {
      const V3 &a = rgb[t[0]], &b = rgb[t[1]], &c = rgb[t[2]];
      own[i] = pack((a.x + b.x + c.x) * k, (a.y + b.y + c.y) * k, (a.z + b.z + c.z) * k);
    }
  }
  s.colors = std::move(own);
  Model m; V3 lo{1e18, 1e18, 1e18}, hi{-1e18, -1e18, -1e18};
  for (auto& p : s.corners) { lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)}; hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)}; }
  double size = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z}); char b[200];
  if (size < 1) {  // nobody prints something under a millimetre, and 3D art programs work in metres
    for (auto& p : s.corners) p = {p.x * 1000, p.y * 1000, p.z * 1000};
    snprintf(b, sizeof b, "OBJ files have no unit. This one is %.3g across, so it was read as meters. Change the size with Scale", size);
    m.notes.push_back(b);
  }
  auto libs = objLibraries(raw);
  if (named && paint.empty() && rgb.empty() && !libs.empty()) m.notes.push_back("the colors of this model are in " + libs[0] + ". Open both files together to see them");
  m.plates.push_back(meshOf(s.corners, s.colors, name));
  return m;
}
