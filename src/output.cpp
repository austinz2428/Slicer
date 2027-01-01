#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <stdexcept>
#include "paint.h"
#include "plan.h"
#include "preview_html.h"  // made from viewer/preview.html by tools/embed.cpp

static void save(const std::string& path, const std::string& s) {
  std::ofstream f(path, std::ios::binary);
  if (!f || !f.write(s.data(), (std::streamsize)s.size()) || !f.flush()) throw std::runtime_error("cannot write " + path);
}

std::string gcodeText(const Plan& p, const Config& c, const std::string& model) {
  static const char* const TYPE[ROLES] = {"External perimeter", "Perimeter", "Overhang perimeter", "Gap fill", "Internal infill", "Solid infill",
                                          "Top solid infill", "Bridge infill", "Support material", "Support material interface", "Skirt/Brim"};
  std::string o; o.reserve(p.moves.size() * 32 + 8192);
  char b[256];
  auto put = [&](const char* f, auto... a) { int n = snprintf(b, sizeof b, f, a...); o.append(b, (size_t)std::min<int>(n, sizeof b - 1)); };
  o += "; model: " + model + "\n; printer: " + c.printer + "\n; filament: " + c.filament + "\n";
  put("; estimated printing time = %s\n; filament used [mm] = %.1f\n; filament used [g] = %.2f\n; layers = %d\n\n",
      duration(p.stats.seconds).c_str(), p.stats.filament, p.stats.grams, (int)p.layers.size());
  o += c.expand(c.start_gcode);
  put("G21\nG90\nM83\nG92 E0\nM204 S%.0f\nM107\n", c.acceleration);
  int fan = 0; Role role = Travel; float width = -1; double f = -1, x = -1e9, y = -1e9, z = -1e9, carry = 0;
  for (size_t L = 0; L < p.layers.size(); L++) {
    auto& l = p.layers[L];
    put(";LAYER_CHANGE\n;Z:%.3f\n;HEIGHT:%.3f\n;LAYER:%d\n", l.z, l.h, (int)L);
    if (L && c.nozzle_temp != c.nozzle_temp_first && L == 1) put("M104 S%.0f\n", c.nozzle_temp);
    int base = (int)L < (int)c.fan_off_layers ? 0 : (int)std::lround(c.fan * 2.55);
    size_t end = L + 1 < p.layers.size() ? p.layers[L + 1].first : p.moves.size();
    for (size_t i = l.first; i < end; i++) {
      const Move& m = p.moves[i];
      if (!i) { x = m.x; y = m.y; }  // the start G-code can end anywhere, so the first move only lifts the nozzle
      if (m.role != Travel) {
        int want = L && (m.role == Bridge || m.role == Overhang) ? 255 : base;
        if (want != fan) { if (want) put("M106 S%d\n", want); else o += "M107\n"; fan = want; }
        if (m.role != role) { role = m.role; o += std::string(";TYPE:") + TYPE[role] + "\n"; }
        if (std::fabs(m.w - width) > 0.005f) { width = m.w; put(";WIDTH:%.3f\n", width + l.h * (1 - 0.7853981634)); }
      }
      bool xy = std::fabs(m.x - x) > 5e-4 || std::fabs(m.y - y) > 5e-4, up = std::fabs(m.z - z) > 1e-6;
      // Rounding leftovers are carried into the next line so they never add up over a long print.
      double e = m.role == Travel ? m.e : m.e + carry, er = std::round(e * 1e5) / 1e5;
      if (m.role != Travel) carry = e - er;
      if (!xy && !up && er == 0) continue;
      if (m.role != Travel && !xy) { carry = e; continue; }
      o += er != 0 ? "G1" : "G0";
      if (xy) { put(" X%.3f Y%.3f", m.x, m.y); x = m.x; y = m.y; }
      if (up) { put(" Z%.3f", m.z); z = m.z; }
      if (er != 0) put(" E%.5f", er);
      double fr = std::round(m.speed * 60);
      if (fr != f) { put(" F%.0f", fr); f = fr; }
      o += '\n';
    }
  }
  put("G1 E-%.2f F%.0f\n", std::max(c.retract_length, 0.5), c.retract_speed * 60);
  o += c.expand(c.end_gcode);
  o += "\n; settings\n";
  for (auto& kv : c.dump()) o += "; " + kv.first + " = " + kv.second + "\n";
  return o;
}
void writeGcode(const std::string& path, const Plan& p, const Config& c, const std::string& model) { save(path, gcodeText(p, c, model)); }

static std::string quote(const std::string& s) {
  std::string r = "\"";
  for (unsigned char ch : s) {
    if (ch == '"' || ch == '\\') { r += '\\'; r += (char)ch; }
    else if (ch < 32 || ch == '<') { char b[8]; snprintf(b, sizeof b, "\\u%04x", ch); r += b; }
    else r += (char)ch;
  }
  return r + "\"";
}

std::string previewText(const Plan& p, const Config& c, const std::string& model, const Mesh* colored) {
  // 12 bytes per move: x0 y0 x1 y1 (16 bit across the bed), width in 5 micron steps, role, speed.
  // A model with colours has 4 more: red, green, blue and an empty one. Lines are split where the colour changes.
  double unit = std::max(c.bed_x, c.bed_y) * 1.2 / 65535, off = std::max(c.bed_x, c.bed_y) * 0.1;
  std::unique_ptr<Painter> paint; if (colored && !colored->color.empty()) paint.reset(new Painter(*colored));
  const size_t each = paint ? 16 : 12;
  std::vector<std::vector<uint8_t>> part(p.layers.size());
  parallelFor(p.layers.size(), (int)c.threads, [&](size_t L) {
    auto& bin = part[L]; const LayerInfo& l = p.layers[L];
    auto u16 = [&](double v) { int i = (int)std::max(0.0, std::min(65535.0, std::round(v))); bin.push_back((uint8_t)i); bin.push_back((uint8_t)(i >> 8)); };
    auto line = [&](P2 a, P2 b, const Move& m, uint32_t rgb) {
      u16((a.x + off) / unit); u16((a.y + off) / unit); u16((b.x + off) / unit); u16((b.y + off) / unit);
      bin.push_back(m.role == Travel ? 0 : (uint8_t)std::min(255.0, (m.w + l.h * 0.2146) / 0.005 + 0.5));
      bin.push_back(m.role); u16(m.speed);
      if (paint) { bin.push_back((uint8_t)(rgb >> 16)); bin.push_back((uint8_t)(rgb >> 8)); bin.push_back((uint8_t)rgb); bin.push_back(0); }
    };
    auto differ = [](uint32_t a, uint32_t b) { for (int k = 0; k < 24; k += 8) if (std::abs((int)(a >> k & 255) - (int)(b >> k & 255)) > 16) return true; return false; };
    size_t i = l.first, end = L + 1 < p.layers.size() ? p.layers[L + 1].first : p.moves.size();
    if (!i && i < end) i++;  // where the first move starts is up to the start G-code
    if (i >= end) return;
    // Lines show the surface they lie closest to: the top of a layer, except on the bed where the underside is seen.
    double z = L ? l.z - l.h * 0.25 : l.h * 0.25;
    P2 at{p.moves[i - 1].x, p.moves[i - 1].y};
    for (; i < end; i++) {
      const Move& m = p.moves[i]; P2 to{m.x, m.y}; double d = dist(at, to);
      if (d <= 1e-4) continue;
      if (!paint || m.role == Travel || m.role >= Support) { line(at, to, m, 0x8E9A95); at = to; continue; }
      int n = std::max(1, (int)std::ceil(d / 0.4)); uint32_t run = 0; P2 from = at;
      for (int k = 0; k < n; k++) {
        P2 q = at + (to - at) * ((k + 0.5) / n); uint32_t rgb = paint->at({q.x, q.y, z}); if (rgb == NO_COLOR) rgb = 0xC9CFCC;
        if (!k) run = rgb;
        else if (differ(run, rgb)) { P2 cut = at + (to - at) * ((double)k / n); line(from, cut, m, run); from = cut; run = rgb; }
      }
      line(from, to, m, run); at = to;
    }
  });
  std::vector<uint8_t> bin; std::string ls = "["; char b[300]; size_t count = 0;
  for (size_t L = 0; L < p.layers.size(); L++) {
    snprintf(b, sizeof b, "%s[%d,%.3f,%.3f,%.2f]", L ? "," : "", (int)count, p.layers[L].z, p.layers[L].h, p.layers[L].time);
    ls += b; count += part[L].size() / each;
    bin.insert(bin.end(), part[L].begin(), part[L].end()); std::vector<uint8_t>().swap(part[L]);
  }
  std::string roles = "[";
  for (int r = 0; r < ROLES; r++) { snprintf(b, sizeof b, "%s[\"%s\",%.1f,%.3f]", r ? "," : "", ROLE_NAME[r], p.stats.roleTime[r], p.stats.roleFilament[r]); roles += b; }
  std::string j = "{\"model\":" + quote(model) + ",\"printer\":" + quote(c.printer);
  snprintf(b, sizeof b, ",\"bed\":[%g,%g],\"unit\":%.9g,\"off\":%g,\"count\":%d,\"each\":%d,\"seconds\":%.1f,\"travel\":%.1f,\"mm\":%.1f,\"grams\":%.3f,\"cost\":%.4f",
           c.bed_x, c.bed_y, unit, off, (int)count, (int)each, p.stats.seconds, p.stats.roleTime[Travel], p.stats.filament, p.stats.grams, p.stats.cost);
  j += b; j += ",\"roles\":" + roles + "],\"layers\":" + ls + "]}";
  static const char* A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string b64; b64.reserve(bin.size() * 4 / 3 + 4);
  while (bin.size() % 3) bin.push_back(0);
  for (size_t i = 0; i < bin.size(); i += 3) {
    uint32_t v = bin[i] << 16 | bin[i + 1] << 8 | bin[i + 2];
    b64 += A[v >> 18]; b64 += A[v >> 12 & 63]; b64 += A[v >> 6 & 63]; b64 += A[v & 63];
  }
  std::string html((const char*)PREVIEW_HTML, sizeof PREVIEW_HTML);
  auto fill = [&](const char* mark, const std::string& with) {
    size_t at2 = html.find(mark);
    if (at2 == std::string::npos) throw std::runtime_error("the preview page is missing a marker");
    html.replace(at2, strlen(mark), with);
  };
  fill("/*META*/null", j); fill("/*MOVES*/", b64);
  return html;
}
void writePreview(const std::string& path, const Plan& p, const Config& c, const std::string& model, const Mesh* colored) { save(path, previewText(p, c, model, colored)); }
