// 3MF: a zip with the shapes as XML. Bambu Studio, OrcaSlicer and PrusaSlicer add files of their own with the plates, the
// filament of each part, the painted colours and the print settings. Those are read too.
#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string_view>
#include "miniz.h"
#include "model.h"

namespace {
using sv = std::string_view;
using Strings = std::map<std::string, std::string>;

class Zip {
 public:
  Zip(const std::string& raw, const std::string& n) : name(n) { memset(&z, 0, sizeof z); if (!mz_zip_reader_init_mem(&z, raw.data(), raw.size(), 0)) throw std::runtime_error(name + " is not a readable 3MF file, or it is cut off"); }
  ~Zip() { mz_zip_reader_end(&z); }
  bool has(const std::string& p) { return find(p) >= 0; }
  std::string read(const std::string& p) {
    int i = find(p); mz_zip_archive_file_stat st;
    if (i < 0) throw std::runtime_error(name + " is missing one of its parts (" + p + ")");
    if (!mz_zip_reader_file_stat(&z, (mz_uint)i, &st) || st.m_uncomp_size > (mz_uint64)2 << 30) throw std::runtime_error(name + " is too large to open");
    if (st.m_is_encrypted) throw std::runtime_error(name + " is locked with a password");
    std::string s((size_t)st.m_uncomp_size, 0);
    if (!s.empty() && !mz_zip_reader_extract_to_mem(&z, (mz_uint)i, &s[0], s.size(), 0)) throw std::runtime_error(name + " is damaged (" + p + " cannot be unpacked)");
    return s;
  }
  bool any(const char* folder) { char b[512]; for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&z); i++) { mz_zip_reader_get_filename(&z, i, b, sizeof b); if (!strncmp(b, folder, strlen(folder))) return true; } return false; }
 private:
  int find(const std::string& p) { return mz_zip_reader_locate_file(&z, p.c_str() + (p[0] == '/'), nullptr, 0); }
  mz_zip_archive z; std::string name;
};

// Walks through the tags of an XML text. Names come without their prefix, so m:colorgroup is colorgroup.
class Xml {
 public:
  explicit Xml(const std::string& s) : p(s.data()), end(p + s.size()) {}
  sv name, text;       // text is what stood before this tag
  bool open = false;   // false for a closing tag; <a/> gives an open and a close
  bool next() {
    if (selfClosed) { selfClosed = false; open = false; text = {}; return true; }
    for (;;) {
      const char* a = (const char*)memchr(p, '<', (size_t)(end - p));
      if (!a) return false;
      text = sv(p, (size_t)(a - p));
      if (end - a > 3 && !strncmp(a, "<!--", 4)) { skip(a, "-->"); continue; }
      if (end - a > 1 && (a[1] == '?' || a[1] == '!')) { skip(a, ">"); continue; }
      const char* b = a + 1; char q = 0;
      for (; b < end && (q || *b != '>'); b++) if (q) { if (*b == q) q = 0; } else if (*b == '"' || *b == '\'') q = *b;
      if (b == end) return false;
      p = b + 1; a++; open = *a != '/'; if (!open) a++;
      selfClosed = open && b[-1] == '/'; if (selfClosed) b--;
      const char* e = a; while (e < b && !blank(*e)) e++;
      name = local(a, e); at = e; stop = b; return true;
    }
  }
  sv attr(const char* want) const {  // still escaped
    const char* q = at; size_t n = strlen(want);
    for (;;) {
      while (q < stop && blank(*q)) q++;
      const char* a = q; while (q < stop && *q != '=') q++;
      if (q == stop) return {};
      const char* e = q; while (e > a && blank(e[-1])) e--;
      while (q < stop && *q != '"' && *q != '\'') q++;
      if (q == stop) return {};
      const char c = *q++, *v = q; while (q < stop && *q != c) q++;
      sv k = local(a, e);
      if (k.size() == n && !memcmp(k.data(), want, n)) return sv(v, (size_t)(q - v));
      if (q < stop) q++;
    }
  }
  double num(const char* want, double other = 0) const { sv s = attr(want); const char* q = s.data(); double v; return !s.empty() && readNumber(q, q + s.size(), v) ? v : other; }
  int whole(const char* want, int other = -1) const { double v = num(want, other); return std::fabs(v) < 2e9 ? (int)v : other; }
  std::string str(const char* want) const { return plain(attr(want)); }
  static std::string plain(sv s) {
    std::string r;
    for (size_t i = 0; i < s.size(); i++) {
      if (s[i] != '&') { r += s[i]; continue; }
      static const struct { const char* code; char c; } T[] = {{"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'}, {"&quot;", '"'}, {"&apos;", '\''}, {"&#10;", '\n'}};
      bool hit = false; for (auto& t : T) if (!hit && s.substr(i, strlen(t.code)) == t.code) { r += t.c; i += strlen(t.code) - 1; hit = true; }
      if (!hit) r += '&';
    }
    return r;
  }
 private:
  const char *p, *end, *at = nullptr, *stop = nullptr; bool selfClosed = false;
  static bool blank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
  static sv local(const char* a, const char* b) { for (const char* c = a; c < b; c++) if (*c == ':') return sv(c + 1, (size_t)(b - c - 1)); return sv(a, (size_t)(b - a)); }
  void skip(const char* a, const char* mark) { size_t n = strlen(mark); while (a + n <= end && memcmp(a, mark, n)) a++; p = a + n <= end ? a + n : end; }
};

// Row vectors, as in the 3MF standard: m[0..8] turn and scale, m[9..11] move.
struct Place {
  double m[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
  static Place from(sv s) { Place r; const char *p = s.data(), *e = p + s.size(); double v[12]; for (double& x : v) if (!readNumber(p, e, x)) return Place(); std::copy(v, v + 12, r.m); return r; }
  V3 operator()(const V3& p) const { return {p.x * m[0] + p.y * m[3] + p.z * m[6] + m[9], p.x * m[1] + p.y * m[4] + p.z * m[7] + m[10], p.x * m[2] + p.y * m[5] + p.z * m[8] + m[11]}; }
  bool mirrors() const { return m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]) < 0; }
  Place then(const Place& o) const {
    Place r;
    for (int i = 0; i < 4; i++) for (int k = 0; k < 3; k++) { r.m[i * 3 + k] = i == 3 ? o.m[9 + k] : 0; for (int j = 0; j < 3; j++) r.m[i * 3 + k] += m[i * 3 + j] * o.m[j * 3 + k]; }
    return r;
  }
};

uint32_t hexColor(sv s) {
  if (s.size() < 7 || s[0] != '#') return NO_COLOR;
  uint32_t v = 0;
  for (int i = 1; i < 7; i++) { int c = s[i] | 32, d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; if (d < 0) return NO_COLOR; v = v << 4 | (uint32_t)d; }
  return v;
}

// Bambu Studio and PrusaSlicer store a painted triangle as a tree of smaller ones, in hex digits read from the back.
// The colour that covers most of the triangle stands for all of it. 0 means it is not painted.
int painted(sv s) {
  std::map<int, double> share; size_t at = s.size();
  auto digit = [&]() -> int { if (!at) return -1; int c = s[--at] | 32; return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
  struct { void operator()(int depth, double area, std::map<int, double>& share, decltype(digit)& digit) {
    int d = digit(); if (d < 0 || depth > 40) return;
    if (d & 3) { int n = (d & 3) + 1; for (int i = 0; i < n; i++) (*this)(depth + 1, area / n, share, digit); return; }
    int state = d >> 2; if (state == 3) { int more = digit(), add = 0; while (more == 15) { add += 15; more = digit(); } state = 3 + add + std::max(0, more); }
    share[state] += area;
  } } walk;
  if (!s.empty()) walk(0, 1, share, digit);
  int best = 0; double most = 0; for (auto& k : share) if (k.second > most) { most = k.second; best = k.first; }
  return best;
}

struct Tri { uint32_t c[3]; uint32_t color; int paint; };
struct Part { std::string path; int id; Place at; };
struct Shape { std::vector<V3> v; std::vector<Tri> t; std::vector<Part> parts; uint32_t color = NO_COLOR; bool solid = true; };
struct Item { int id; std::string path; Place at; };
struct Volume { int first = 0, last = 0; int part = -1, tool = 0; std::string kind; };  // one body of an object, as the slicing programs see it
struct Extra { int tool = 0; std::vector<Volume> volumes; Strings meta; };

struct Reader {
  Zip zip; std::string name, root;
  std::map<std::string, std::map<int, Shape>> files; std::vector<Item> items; double unit = 1;
  std::map<int, Extra> extra; std::map<std::pair<int, int>, int> plateOf;
  Strings settings; std::vector<uint32_t> tools; std::map<int, size_t> used;
  bool left = false, beams = false, rough = false; size_t total = 0;

  Reader(const std::string& raw, const std::string& n) : zip(raw, n), name(n) {}

  static std::vector<std::string> split(const std::string& s, char c) { std::vector<std::string> r; size_t a = 0, b; while ((b = s.find(c, a)) != std::string::npos) { r.push_back(s.substr(a, b - a)); a = b + 1; } r.push_back(s.substr(a)); return r; }

  void readShapes(const std::string& path) {
    if (files.count(path)) return;
    auto& shapes = files[path]; std::string raw = zip.read(path); Xml x(raw);
    if (raw.compare(0, 2, "\xFF\xFE") == 0 || raw.compare(0, 2, "\xFE\xFF") == 0) throw std::runtime_error(name + " is written in UTF-16, which this slicer cannot read");
    std::map<int, std::vector<uint32_t>> groups; std::vector<uint32_t>* group = nullptr; std::vector<int> mixed;
    Shape* s = nullptr; int pid = -1, pindex = 0; bool any = false;
    auto color = [&](int g, int i) { auto it = groups.find(g); return it == groups.end() || i < 0 || i >= (int)it->second.size() ? NO_COLOR : it->second[(size_t)i]; };
    auto list = [](sv t) { std::vector<double> r; const char *p = t.data(), *e = p + t.size(); double v; while (p < e && readNumber(p, e, v)) r.push_back(v); return r; };
    while (x.next()) {
      sv n = x.name;
      if (!x.open) { if (n == "object") s = nullptr; continue; }
      if (n == "vertex") { if (s) s->v.push_back({x.num("x"), x.num("y"), x.num("z")}); }
      else if (n == "triangle") {
        if (!s) continue;
        Tri t; t.c[0] = (uint32_t)x.whole("v1"); t.c[1] = (uint32_t)x.whole("v2"); t.c[2] = (uint32_t)x.whole("v3");
        for (uint32_t c : t.c) if (c >= s->v.size()) throw std::runtime_error(name + " has a triangle with a missing corner, the file is damaged");
        int g = x.whole("pid", pid), p1 = x.whole("p1", -1); t.color = s->color;
        if (p1 >= 0) {
          uint32_t c[3] = {color(g, p1), color(g, x.whole("p2", p1)), color(g, x.whole("p3", p1))};
          if (c[1] == NO_COLOR || c[2] == NO_COLOR || (c[0] == c[1] && c[1] == c[2])) t.color = c[0];
          else if (c[0] != NO_COLOR) { t.color = 0; for (int k = 0; k < 24; k += 8) t.color |= ((c[0] >> k & 255) + (c[1] >> k & 255) + (c[2] >> k & 255)) / 3 << k; }
        }
        sv paint = x.attr("paint_color"); if (paint.empty()) paint = x.attr("mmu_segmentation");
        t.paint = paint.empty() ? 0 : painted(paint);
        s->t.push_back(t);
      }
      else if (n == "model") {
        any = true; std::string u = x.str("unit");
        double k = u == "micron" ? 0.001 : u == "centimeter" ? 10 : u == "inch" ? 25.4 : u == "foot" ? 304.8 : u == "meter" ? 1000 : 1;
        if (path == root) unit = k;
      }
      else if (n == "object") {
        s = &shapes[x.whole("id")]; *s = Shape(); pid = x.whole("pid"); pindex = x.whole("pindex", 0); s->color = color(pid, pindex);
        sv t = x.attr("type"); s->solid = t.empty() || t == "model"; rough |= x.attr("meshresolution") == "lowres";
      }
      else if (n == "component") { if (s) { std::string p = x.str("path"); s->parts.push_back({p.empty() ? path : p, x.whole("objectid"), Place::from(x.attr("transform"))}); } }
      else if (n == "item") { if (path == root && x.attr("printable") != "0") { std::string p = x.str("path"); items.push_back({x.whole("objectid"), p.empty() ? path : p, Place::from(x.attr("transform"))}); } }
      else if (n == "beam") beams = true;
      else if (n == "basematerials" || n == "colorgroup") group = &groups[x.whole("id")];
      else if (n == "base") { if (group) group->push_back(hexColor(x.attr("displaycolor"))); }
      else if (n == "color") { if (group) group->push_back(hexColor(x.attr("color"))); }
      else if (n == "compositematerials") { group = &groups[x.whole("id")]; mixed = {x.whole("matid")}; for (double v : list(x.attr("matindices"))) mixed.push_back((int)v); }
      else if (n == "composite") { auto v = list(x.attr("values")); size_t k = (size_t)(std::max_element(v.begin(), v.end()) - v.begin()); if (group) group->push_back(k + 1 < mixed.size() ? color(mixed[0], mixed[k + 1]) : NO_COLOR); }
      else if (n == "multiproperties") { group = &groups[x.whole("id")]; mixed.clear(); for (double v : list(x.attr("pids"))) mixed.push_back((int)v); }
      else if (n == "multi") { auto v = list(x.attr("pindices")); uint32_t c = NO_COLOR; for (size_t k = 0; k < mixed.size() && c == NO_COLOR; k++) c = color(mixed[k], k < v.size() ? (int)v[k] : 0); if (group) group->push_back(c); }
    }
    if (!any) throw std::runtime_error(name + " is damaged (" + path + " holds no model)");
  }

  void findRoot() {
    root = "3D/3dmodel.model";
    if (zip.has("_rels/.rels")) {
      std::string raw = zip.read("_rels/.rels"); Xml x(raw);
      while (x.next()) { std::string t = x.open && x.name == "Relationship" ? x.str("Type") : ""; if (t.size() > 7 && t.compare(t.size() - 7, 7, "3dmodel") == 0) root = x.str("Target"); }
    }
    if (!zip.has(root)) throw std::runtime_error(name + " holds no 3D model");
  }

  void readSlicerFiles() {
    for (const char* f : {"Metadata/model_settings.config", "Metadata/Slic3r_PE_model.config"}) {
      if (!zip.has(f)) continue;
      std::string raw = zip.read(f); Xml x(raw); Extra* e = nullptr; Volume* v = nullptr; int plate = 0, obj = -1, inst = 0; bool inPlate = false, inCopy = false;
      while (x.next()) {
        if (!x.open) {
          if (x.name == "object") e = nullptr;
          if (x.name == "part" || x.name == "volume") v = nullptr;
          if (x.name == "model_instance") { if (obj >= 0) plateOf[{obj, inst}] = plate; inCopy = false; }
          if (x.name == "plate") inPlate = false;
          continue;
        }
        if (x.name == "object" && !inPlate) e = &extra[x.whole("id")];
        else if (x.name == "part" && e) { e->volumes.emplace_back(); v = &e->volumes.back(); v->part = x.whole("id"); v->kind = x.str("subtype"); }
        else if (x.name == "volume" && e) { e->volumes.emplace_back(); v = &e->volumes.back(); v->first = x.whole("firstid", 0); v->last = x.whole("lastid", 0); }
        else if (x.name == "plate") { inPlate = true; plate++; }
        else if (x.name == "model_instance") { inCopy = true; obj = -1; inst = 0; }
        else if (x.name == "metadata") {
          std::string k = x.str("key");
          if (inCopy) { if (k == "object_id") obj = x.whole("value"); if (k == "instance_id") inst = x.whole("value", 0); }
          else if (inPlate) { if (k == "plater_id") plate = x.whole("value", plate); }
          else if (v) { if (k == "extruder") v->tool = x.whole("value", 0); if (k == "volume_type") v->kind = x.str("value"); if (k == "modifier" && x.attr("value") == "1" && v->kind.empty()) v->kind = "ParameterModifier"; }
          else if (e) { if (k == "extruder") e->tool = x.whole("value", 0); else e->meta[k] = x.str("value"); }
        }
      }
    }
    if (zip.has("Metadata/project_settings.config")) readJson(zip.read("Metadata/project_settings.config"));
    else if (zip.has("Metadata/Slic3r_PE.config")) {
      for (auto& l : split(zip.read("Metadata/Slic3r_PE.config"), '\n')) {
        size_t eq = l.find('='), a = l.find_first_not_of("; \t");
        if (eq == std::string::npos || a >= eq) continue;
        size_t b = l.find_last_not_of(" \t", eq - 1), c = l.find_first_not_of(" \t", eq + 1), d = l.find_last_not_of(" \t\r");
        settings[l.substr(a, b - a + 1)] = c == std::string::npos ? "" : l.substr(c, d - c + 1);
      }
    }
    auto find = [&](const char* k) { auto it = settings.find(k); return it == settings.end() ? std::string() : it->second; };
    std::string c = find("filament_colour"), e = find("extruder_colour");
    auto fl = split(c, ';'), ex = split(e, ';');  // PrusaSlicer lets the colour of an extruder win
    for (size_t i = 0; i < std::max(fl.size(), ex.size()); i++) { uint32_t k = i < ex.size() ? hexColor(ex[i]) : NO_COLOR; tools.push_back(k != NO_COLOR ? k : i < fl.size() ? hexColor(fl[i]) : NO_COLOR); }
  }

  // The settings of Bambu Studio and OrcaSlicer: one flat object of texts and lists of texts. Lists are joined with ';'.
  void readJson(const std::string& j) {
    size_t i = 0;
    auto text = [&] {
      std::string r; i++;
      for (; i < j.size() && j[i] != '"'; i++) { if (j[i] == '\\' && i + 1 < j.size()) { i++; r += j[i] == 'n' ? '\n' : j[i]; } else r += j[i]; }
      i++; return r;
    };
    auto blanks = [&] { while (i < j.size() && strchr(" \t\r\n,:", j[i])) i++; };
    i = j.find('{'); if (i == std::string::npos) return;
    i++;
    for (blanks(); i < j.size() && j[i] == '"'; blanks()) {
      std::string k = text(), v; blanks();
      if (i >= j.size()) return;
      if (j[i] == '"') v = text();
      else if (j[i] == '[') { i++; bool first = true; for (blanks(); i < j.size() && j[i] != ']'; blanks()) { std::string one; if (j[i] == '"') one = text(); else if (strchr("[{", j[i])) return; else while (i < j.size() && !strchr(",] \r\n\t", j[i])) one += j[i++]; v += (first ? "" : ";") + one; first = false; } i++; }
      else if (j[i] == '{') return;
      else while (i < j.size() && !strchr(",} \r\n\t", j[i])) v += j[i++];
      settings[k] = v;
    }
  }

  // Writes out an object and everything in it. `cut` is for a body that is taken away: inside out it cancels what it overlaps.
  void put(Soup& out, const std::string& path, int id, const Place& at, int tool, bool cut, const Extra* e, int depth) {
    if (depth > 32) throw std::runtime_error(name + " has an object that contains itself");
    readShapes(path);
    auto it = files[path].find(id);
    if (it == files[path].end()) throw std::runtime_error(name + " is missing one of its objects, the file is damaged");
    const Shape& s = it->second;
    if (!s.solid && !cut && !e) return;  // support or a helper surface, not part of the model
    if ((total += s.t.size()) > 40000000) throw std::runtime_error(name + " has more triangles than this slicer can handle");
    bool flip = at.mirrors() != cut;
    std::vector<V3> v(s.v.size()); for (size_t i = 0; i < v.size(); i++) { v[i] = at(s.v[i]); v[i] = {v[i].x * unit, v[i].y * unit, v[i].z * unit}; }
    auto kind = [](const std::string& k) { return k.empty() || k == "normal_part" || k == "ModelPart" ? 1 : k == "negative_part" || k == "NegativeVolume" ? -1 : 0; };
    size_t vol = 0;
    for (size_t i = 0; i < s.t.size(); i++) {
      const Tri& t = s.t[i]; bool turn = flip; int use = tool;
      if (e && !e->volumes.empty() && e->volumes[0].part < 0) {  // PrusaSlicer: bodies are ranges of triangles
        while (vol + 1 < e->volumes.size() && (int)i > e->volumes[vol].last) vol++;
        const Volume& b = e->volumes[vol]; int k = kind(b.kind);
        if ((int)i >= b.first && (int)i <= b.last) { if (!k) { left = true; continue; } if (k < 0) turn = !turn; if (b.tool) use = b.tool; }
      }
      if (t.paint) use = t.paint;
      for (int k : {0, turn ? 2 : 1, turn ? 1 : 2}) out.corners.push_back(v[t.c[k]]);
      if (!cut) used[std::max(1, use)]++;
      uint32_t byTool = tools.empty() ? NO_COLOR : tools[(size_t)std::min<int>(std::max(1, use), (int)tools.size()) - 1];
      out.colors.push_back(t.color != NO_COLOR && !t.paint ? t.color : byTool);
    }
    for (auto& p : s.parts) {
      int use = tool; bool off = cut; const Extra* inner = nullptr; bool skip = false;
      if (e) for (auto& b : e->volumes) if (b.part == p.id) {
        int k = kind(b.kind); inner = e;
        if (!k) { left = skip = true; } if (k < 0) off = !off;
        if (b.tool) use = b.tool;
      }
      if (!skip) put(out, p.path, p.id, p.at.then(at), use, off, inner, depth + 1);
    }
  }
};

// Print settings under the names of config.h. Speeds and temperatures stay with the chosen printer and filament.
void translate(const Strings& in, Model& m) {
  Config probe;
  auto get = [&](std::initializer_list<const char*> names) { for (auto n : names) { auto it = in.find(n); if (it != in.end() && !it->second.empty() && it->second != "nil") return it->second; } return std::string(); };
  auto set = [&](const char* k, const std::string& v) {
    Config c = probe;
    try { c.set(k, v); c.check(); } catch (std::exception&) { return; }  // such as layers for a much wider nozzle
    probe = c; for (auto& kv : c.dump()) if (kv.first == k) m.settings.push_back(kv);
  };
  auto number = [&](const char* k, std::initializer_list<const char*> names, double other = -1) {
    std::string s = get(names); const char* p = s.data(); double v;
    if (s.empty() || !readNumber(p, s.data() + s.size(), v)) return other;
    if (k) set(k, std::to_string(v));
    return v;
  };
  double h = number("layer_height", {"layer_height"});
  std::string first = get({"initial_layer_print_height", "first_layer_height"});
  if (!first.empty() && first.back() == '%') { const char* p = first.data(); double v; if (h > 0 && readNumber(p, p + first.size(), v)) set("first_layer_height", std::to_string(h * v / 100)); }
  else number("first_layer_height", {"initial_layer_print_height", "first_layer_height"});
  number("walls", {"wall_loops", "perimeters"});
  number("top_layers", {"top_shell_layers", "top_solid_layers"});
  number("bottom_layers", {"bottom_shell_layers", "bottom_solid_layers"});
  number("infill", {"sparse_infill_density", "fill_density"});
  std::string p = get({"sparse_infill_pattern", "fill_pattern"});
  if (!p.empty()) {
    std::string ours = p == "gyroid" || p == "grid" || p == "triangles" ? p : p == "tri-hexagon" || p == "stars" ? "triangles" : p == "line" || p.find("rectilinear") != std::string::npos || p == "zigzag" || p == "zig-zag" || p == "crosszag" ? "lines" : "gyroid";
    set("infill_pattern", ours);
    if (ours == "gyroid" && p != "gyroid") m.notes.push_back("the file asks for " + p + " infill, which this slicer does not have. It uses gyroid instead");
  }
  std::string on = get({"enable_support", "support_material"}), type = get({"support_type"}), style = get({"support_style", "support_material_style"});
  bool manual = type.find("manual") != std::string::npos || get({"support_material_auto"}) == "0";
  if (!on.empty()) set("supports", on == "1" && !manual ? "1" : "0");
  if (on == "1") {
    if (manual) m.notes.push_back("the supports in this file were placed by hand, which this slicer does not read. Turn supports on if the model needs them");
    bool tree = type.find("tree") != std::string::npos || (type.empty() && (style == "organic" || style == "tree"));
    set("support_type", tree ? "tree" : get({"support_base_pattern", "support_material_pattern"}) == "rectilinear-grid" ? "grid" : "lines");
    std::string bed = get({"support_on_build_plate_only", "support_material_buildplate_only"});
    if (!bed.empty()) set("support_bed_only", bed == "1" ? "1" : "0");
    double a = number(nullptr, {"support_threshold_angle", "support_material_threshold"});
    if (a > 0) set("support_angle", std::to_string(90 - a));  // they count from flat, config.h from upright
  }
  std::string brim = get({"brim_type"});
  if (brim == "no_brim") set("brim_width", "0"); else if (brim != "auto_brim") number("brim_width", {"brim_width"});
  std::string seam = get({"seam_position"});
  if (!seam.empty()) set("seam", seam == "back" || seam == "rear" ? "rear" : seam == "nearest" ? "nearest" : "aligned");
}
}  // namespace

Model parse3mf(const std::string& raw, const std::string& name) {
  Reader r(raw, name); Model m;
  r.findRoot(); r.readShapes(r.root); r.readSlicerFiles();
  if (r.items.empty()) throw std::runtime_error(name + (r.zip.any("Metadata/plate_") ? " holds finished G-code and no model. Open the project it was made from" : " holds no model to print"));

  std::map<int, int> copies; std::map<int, Soup> plates; std::set<int> objects; std::vector<int> where;
  bool placed = false;
  for (auto& i : r.items) { auto p = r.plateOf.find({i.id, copies[i.id]++}); where.push_back(p == r.plateOf.end() ? 0 : p->second); placed |= where.back() > 0; }
  size_t beside = 0;
  for (size_t k = 0; k < r.items.size(); k++) {
    if (placed && !where[k]) { beside++; continue; }  // parked next to the plates
    auto& i = r.items[k]; auto e = r.extra.find(i.id);
    objects.insert(i.id);
    r.put(plates[where[k]], i.path, i.id, i.at, e == r.extra.end() ? 0 : e->second.tool, false, e == r.extra.end() ? nullptr : &e->second, 0);
  }
  for (auto& p : plates) if (!p.second.corners.empty()) m.plates.push_back(meshOf(p.second.corners, p.second.colors, name));
  if (m.plates.empty()) throw std::runtime_error(name + (r.beams ? " is made of beams only (a beam lattice), which this slicer cannot draw" : " holds no model to print"));
  if (r.beams) m.notes.push_back("this file also has a beam lattice, which is left out");
  if (r.rough) m.notes.push_back("the exact shape in this file is stored as finished slices, which are not read. Only its rough outline is used");

  if (r.left) m.notes.push_back("modifiers and painted-on helpers in this file are left out");
  if (beside) m.notes.push_back(std::to_string(beside) + " objects lie next to the plates and are left out");
  Strings all = r.settings;
  if (objects.size() == 1) for (auto& kv : r.extra[*objects.begin()].meta) all[kv.first] = kv.second;  // one object can have its own settings
  if (!r.settings.empty()) translate(all, m);
  else if (r.zip.any("Cura/")) m.notes.push_back("the print settings of Cura files are not read, only the model");
  auto types = Reader::split(r.settings["filament_type"], ';');
  int tool = 1; size_t most = 0; for (auto& u : r.used) if (u.second > most) { most = u.second; tool = u.first; }
  m.filament = types[(size_t)std::min<int>(tool, (int)types.size()) - 1];
  return m;
}
