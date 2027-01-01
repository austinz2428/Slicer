#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include "app.h"
#include "job.h"
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#endif

static std::string stem(const std::string& p) {
  size_t dot = p.find_last_of('.'), slash = p.find_last_of("/\\");
  return dot == std::string::npos || (slash != std::string::npos && dot < slash) ? p : p.substr(0, dot);
}
static std::string base(const std::string& p) { size_t s = p.find_last_of("/\\"); return s == std::string::npos ? p : p.substr(s + 1); }
static bool exists(const std::string& p) { FILE* f = fopen(p.c_str(), "rb"); if (f) fclose(f); return f != nullptr; }
static std::string exeDir() {
#ifdef _WIN32
  char b[MAX_PATH]; DWORD n = GetModuleFileNameA(nullptr, b, MAX_PATH);
  std::string s(b, n); return s.substr(0, s.find_last_of("\\/") + 1);
#else
  return "./";
#endif
}

static int run(int argc, char** argv, bool dropped) {
  Config c; std::string in, out, filament; bool preview = true, open = dropped, theirs = true;
  if (dropped && exists(exeDir() + "slicer.ini")) c.load(exeDir() + "slicer.ini");
  std::vector<std::pair<std::string, std::string>> sets;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto value = [&] { if (i + 1 >= argc) throw std::runtime_error(a + " needs a value"); return std::string(argv[++i]); };
    if (a == "-h" || a == "--help") {
      printf("slicer                 open the app window without a model, same as double-clicking slicer.exe\n"
             "slicer model.3mf [-o out.gcode] [--config file.ini] [--setting value ...]\n\n"
             "Opens 3MF, STL, STEP and OBJ files. Print settings in a 3MF are used, unless you give your own.\n\n"
             "  -o FILE          G-code file, default: the model's name\n  --config FILE    read printer settings from an .ini file\n"
             "  --filament NAME  a file from the filaments folder, such as petg or tpu_95a\n"
             "  --no-preview     skip the .html preview\n  --own-settings   ignore the print settings in a 3MF\n  --open           open the preview when done\n\nSettings:\n%s", Config::help().c_str());
      return 0;
    }
    if (a == "-o") out = value();
    else if (a == "--config") c.load(value());
    else if (a == "--filament") filament = value();
    else if (a == "--no-preview") preview = false;
    else if (a == "--own-settings") theirs = false;
    else if (a == "--open") open = true;
    else if (a.compare(0, 2, "--") == 0) { std::string k = a.substr(2); for (auto& ch : k) if (ch == '-') ch = '_'; sets.push_back({k, value()}); }
    else if (in.empty()) in = a;
    else throw std::runtime_error("only one model at a time, got a second one: " + a);
  }
  if (in.empty()) throw std::runtime_error("no model given. Run: slicer model.3mf, or just slicer for the window");
  auto t0 = std::chrono::steady_clock::now();
  Model model = openModel(in);
  std::string spool = exeDir() + "filaments/" + filamentFile(model.filament);
  if (!filament.empty()) c.loadFilament(exeDir() + "filaments/" + filament + ".ini");
  else if (theirs && !model.filament.empty() && model.filament != c.filament_type && exists(spool)) c.loadFilament(spool);
  if (theirs) for (auto& s : model.settings) c.set(s.first, s.second);
  for (auto& s : sets) c.set(s.first, s.second);  // the command line wins over the file, whatever the order
  c.check();
  if (out.empty()) out = stem(in) + ".gcode";
  if (out == in) throw std::runtime_error("the output would overwrite the model");

  Sliced job = sliceModel(model, c);
  const Plan& p = job.plan;
  printf("%s: %d triangles, %.1f x %.1f x %.1f mm\n", base(in).c_str(), job.triangles, job.sx, job.sy, job.sz);
  for (auto& n : job.notes) printf("  note: %s\n", n.c_str());
  if (theirs && !model.settings.empty()) {
    printf("  settings from the file:");
    for (auto& s : model.settings) printf(" %s=%s", s.first.c_str(), s.second.c_str());
    printf("%s%s\n", model.filament.empty() ? "" : ", made for ", model.filament.c_str());
  }
  writeGcode(out, p, c, base(in));
  printf("  %d layers, %s, %.2f g (%.2f m) of filament, costs $%.2f\n", (int)p.layers.size(), duration(p.stats.seconds).c_str(), p.stats.grams, p.stats.filament / 1000, p.stats.cost);
  for (int r = 0; r < ROLES; r++) if (p.stats.roleFilament[r] > 0)
    printf("    %-18s %8s %8.2f g\n", ROLE_NAME[r], duration(p.stats.roleTime[r]).c_str(), p.stats.roleFilament[r] / p.stats.filament * p.stats.grams);
  printf("    %-18s %8s   %d retractions\n", "Travel", duration(p.stats.roleTime[Travel]).c_str(), (int)p.stats.retracts);
  if (p.stats.slowedLayers) printf("  %d layers slowed down to cool\n", p.stats.slowedLayers);
  printf("  wrote %s\n", out.c_str());
  if (preview && p.moves.size() > 4000000) printf("  no preview: %d moves is too many for a browser page\n", (int)p.moves.size());
  else if (preview) {
    std::string html = stem(out) + "_preview.html";
    writePreview(html, p, c, base(in), &job.colored);
    printf("  wrote %s\n", html.c_str());
#ifdef _WIN32
    if (open) ShellExecuteA(nullptr, "open", html.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#endif
  }
  printf("  took %.2f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
  return 0;
}

int main(int argc, char** argv) {
  bool alone = false; stepReader = exeDir() + "step/stepread.exe";
#ifdef _WIN32
  DWORD ids[2]; alone = GetConsoleProcessList(ids, 2) == 1;  // started from Explorer, so keep the window open at the end
#endif
  int r = 1;
  try {
#ifdef _WIN32
    if (argc == 1) {  // no model yet: open the app, a model can be added there
      if (alone) ShowWindow(GetConsoleWindow(), SW_HIDE);  // double-clicked, so the console is only ours
      try { return runApp(exeDir(), true); }
      catch (...) { if (alone) ShowWindow(GetConsoleWindow(), SW_SHOW); throw; }
    }
    if (argc == 2 && (!strcmp(argv[1], "--app") || !strcmp(argv[1], "--app-url"))) return runApp(exeDir(), !strcmp(argv[1], "--app"));
#endif
    r = run(argc, argv, alone && argc == 2);
  }
  catch (std::exception& e) { fflush(stdout); fprintf(stderr, "error: %s\n", e.what()); }
  if (alone) { printf("\nPress Enter to close"); getchar(); }
  return r;
}
