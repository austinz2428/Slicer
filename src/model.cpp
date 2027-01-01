#include "model.h"
#include <charconv>
#include <fstream>
#include <iterator>
#include <stdexcept>

const std::vector<std::string> MODEL_TYPES = {".3mf", ".stl", ".step", ".stp", ".obj"};
std::string stepReader;

static std::string lower(std::string s) { for (auto& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
static std::string type(const std::string& name) { size_t d = name.find_last_of('.'); return d == std::string::npos ? "" : lower(name.substr(d)); }
static bool slurp(const std::string& path, std::string& s) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  s.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  return true;
}

bool readNumber(const char*& p, const char* end, double& v) {
  const char* q = p;
  while (q < end && (*q == ' ' || *q == '\t' || *q == ',' || *q == '\r' || *q == '\n')) q++;
  if (q < end && *q == '+') q++;
  auto r = std::from_chars(q, end, v);
  if (r.ec != std::errc()) return false;
  p = r.ptr; return true;
}

bool isModel(const std::string& name) { std::string t = type(name); for (auto& m : MODEL_TYPES) if (m == t) return true; return false; }

Model parseModel(const std::string& raw, const std::string& name, const std::string& mtl) {
  if (raw.empty()) throw std::runtime_error(name + " is empty");
  std::string t = type(name);
  // The content decides where it can, because files get renamed.
  if (raw.compare(0, 4, "PK\3\4") == 0) return parse3mf(raw, name);
  if (raw.substr(0, 400).find("ISO-10303-21") != std::string::npos) return parseStep(raw, name);
  if (t == ".3mf") throw std::runtime_error(name + " is not a readable 3MF file, or it is cut off");
  if (t == ".step" || t == ".stp") throw std::runtime_error(name + " is not a readable STEP file");
  if (t == ".obj") return parseObj(raw, name, mtl);
  if (t != ".stl") throw std::runtime_error(name + " is not a model this slicer can open. It opens 3MF, STL, STEP and OBJ files");
  Model m; m.plates.push_back(parseStl(raw, name));
  return m;
}

Model openModel(const std::string& path) {
  std::string raw, mtl, one;
  if (!slurp(path, raw)) throw std::runtime_error("cannot open " + path);
  size_t cut = path.find_last_of("/\\"); std::string folder = cut == std::string::npos ? "" : path.substr(0, cut + 1);
  if (type(path) == ".obj") for (auto& l : objLibraries(raw)) if (slurp(folder + l, one)) mtl += one + "\n";
  return parseModel(raw, path.substr(folder.size()), mtl);
}

std::string filamentFile(const std::string& type) {
  std::string t = lower(type);
  for (auto& c : t) if (c == '-' || c == ' ') c = '_';
  if (t.compare(0, 3, "tpu") == 0) t = "tpu_95a";
  for (char c : t) if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '_') return "";
  return t.empty() ? "" : t + ".ini";
}
