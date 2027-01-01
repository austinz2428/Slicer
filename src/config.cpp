#include "config.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <stdexcept>

static std::string trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
static std::string num(double v) { char b[40]; snprintf(b, sizeof b, "%.6g", v); return b; }

void Config::set(const std::string& key, const std::string& value) {
  auto number = [&] {
    size_t used = 0; double v = 0;
    try { v = std::stod(value, &used); } catch (...) { used = 0; }
    if (!used || used != value.size() || !std::isfinite(v))
      throw std::runtime_error(key + " needs a number, got \"" + value + "\"");
    return v;
  };
#define X(n, d, h) if (key == #n) { n = number(); return; }
  SLICER_NUMBERS(X)
#undef X
#define X(n, d, h) if (key == #n) { n = value; return; }
  SLICER_STRINGS(X)
#undef X
  throw std::runtime_error("unknown setting \"" + key + "\" (slicer --help lists them all)");
}

void Config::load(const std::string& path) {
  std::ifstream f(path);
  if (!f) throw std::runtime_error("cannot open settings file " + path);
  std::string line;
  for (int n = 1; std::getline(f, line); n++) {
    line = trim(line);
    if (line.empty() || line[0] == '#' || line[0] == ';') continue;
    size_t eq = line.find('=');
    try {
      if (eq == std::string::npos) throw std::runtime_error("expected name = value");
      set(trim(line.substr(0, eq)), trim(line.substr(eq + 1)));
    } catch (std::exception& e) { throw std::runtime_error(path + " line " + std::to_string(n) + ": " + e.what()); }
  }
}

void Config::loadFilament(const std::string& path) {
  Config was = *this;
  load(path);
  for (auto k : {&Config::max_flow, &Config::acceleration, &Config::retract_length, &Config::speed_outer, &Config::speed_inner, &Config::speed_infill, &Config::speed_solid,
                 &Config::speed_top, &Config::speed_gap, &Config::speed_bridge, &Config::speed_support, &Config::speed_first_layer, &Config::speed_travel})
    this->*k = std::min(this->*k, was.*k);
}

void Config::check() const {
  auto need = [](bool ok, const char* m) { if (!ok) throw std::runtime_error(m); };
  need(nozzle > 0 && filament_diameter > 0 && filament_density > 0 && flow > 0, "nozzle, filament and flow must be above 0");
  need(layer_height >= 0.04 && layer_height <= nozzle * 0.8 + 1e-9, "layer_height must be between 0.04 mm and 80% of the nozzle");
  need(first_layer_height >= 0.04 && first_layer_height <= nozzle * 0.8 + 1e-9, "first_layer_height must be between 0.04 mm and 80% of the nozzle");
  need(line_width >= nozzle * 0.8 && line_width <= nozzle * 2, "line_width must be between 0.8 and 2 times the nozzle");
  need(infill >= 0 && infill <= 100, "infill must be between 0 and 100");
  need(infill_overlap >= 0 && infill_overlap <= 50, "infill_overlap must be between 0 and 50");
  need(walls >= 1 && walls <= 50 && walls == std::floor(walls), "walls must be a whole number of 1 or more");
  need(top_layers >= 0 && bottom_layers >= 0 && skirt_loops >= 0 && brim_width >= 0 && elephant_foot >= 0, "layer counts, skirt, brim and elephant_foot cannot be negative");
  need(support_angle > 0 && support_angle < 90, "support_angle must be between 0 and 90");
  need(support_spacing >= line_width && support_gap_xy >= 0 && support_gap_layers >= 0, "support_spacing must be at least one line_width and support gaps cannot be negative");
  for (double v : {speed_outer, speed_inner, speed_infill, speed_solid, speed_top, speed_gap, speed_bridge, speed_support,
                   speed_first_layer, speed_travel, acceleration, max_flow, retract_speed, min_speed, junction_deviation})
    need(v > 0, "speeds, acceleration, junction_deviation and max_flow must be above 0");
  need(retract_length >= 0 && z_hop >= 0 && min_layer_time >= 0 && scale > 0, "retract_length, z_hop and min_layer_time cannot be negative, and scale must be above 0");
  need(fan >= 0 && fan <= 100, "fan must be between 0 and 100");
  need(nozzle_temp <= 320 && nozzle_temp_first <= 320 && bed_temp <= 130, "that temperature is too high");
  need(bed_x > 0 && bed_y > 0 && bed_z > 0, "the bed must have a size");
  need(infill_pattern == "gyroid" || infill_pattern == "grid" || infill_pattern == "triangles" || infill_pattern == "lines",
       "infill_pattern must be gyroid, grid, triangles or lines");
  need(support_type == "lines" || support_type == "grid" || support_type == "tree", "support_type must be lines, grid or tree");
  need(seam == "aligned" || seam == "rear" || seam == "nearest", "seam must be aligned, rear or nearest");
}

std::vector<std::pair<std::string, std::string>> Config::dump() const {
  std::vector<std::pair<std::string, std::string>> r;
#define X(n, d, h) r.push_back({#n, num(n)});
  SLICER_NUMBERS(X)
#undef X
#define X(n, d, h) r.push_back({#n, n});
  SLICER_STRINGS(X)
#undef X
  return r;
}

std::string Config::expand(const std::string& g) const {
  std::string r = g; size_t p;
  while ((p = r.find("\\n")) != std::string::npos) r.replace(p, 2, "\n");
  for (auto& kv : dump()) {
    if (kv.first == "start_gcode" || kv.first == "end_gcode") continue;
    std::string k = "{" + kv.first + "}";
    for (p = 0; (p = r.find(k, p)) != std::string::npos; p += kv.second.size()) r.replace(p, k.size(), kv.second);
  }
  if ((p = r.find('{')) != std::string::npos) throw std::runtime_error("start or end G-code uses an unknown setting: " + r.substr(p, 40));
  return r + "\n";
}

std::string Config::help() {
  std::string r; char b[400];
#define X(n, d, h) snprintf(b, sizeof b, "  --%-20s %-8s %s\n", #n, num(d).c_str(), h); r += b;
  SLICER_NUMBERS(X)
#undef X
#define X(n, d, h) snprintf(b, sizeof b, "  --%-20s %-8s %s\n", #n, std::string(d).size() < 15 ? d : "(text)", h); r += b;
  SLICER_STRINGS(X)
#undef X
  return r;
}
