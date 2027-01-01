// The app window: a small web server that only this PC can reach, shown in an Edge window without browser controls.
// Every address starts with a random key, so other pages in the browser cannot talk to it.
#include "app.h"
#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>
#include <stdexcept>
#include <thread>
#include "app_html.h"  // made from viewer/app.html by tools/embed.cpp
#include "job.h"

namespace {
std::string dir, key;
std::mutex busy;  // guards everything below
Model model; std::string modelName, colors, gcode, preview;  // colors: an .mtl file waiting for its .obj
std::atomic<int> windows{0};
std::atomic<bool> seen{false};

struct Request { std::string method, path, query, body; };

std::string json(const std::string& s) {
  std::string r = "\""; char b[8];
  for (unsigned char ch : s) {
    if (ch == '"' || ch == '\\') { r += '\\'; r += (char)ch; }
    else if (ch < 32) { snprintf(b, sizeof b, "\\u%04x", ch); r += b; }
    else r += (char)ch;
  }
  return r + "\"";
}
std::string decode(const std::string& s) {
  std::string r;
  for (size_t i = 0; i < s.size(); i++) {
    char ch = s[i];
    if (ch == '%' && i + 2 < s.size()) { ch = (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
    if ((unsigned char)ch >= 32) r += ch;
  }
  return r;
}
std::vector<std::string> list(const std::string& folder, const char* pattern) {
  std::vector<std::string> r; WIN32_FIND_DATAA f;
  HANDLE h = FindFirstFileA((dir + folder + "\\" + pattern).c_str(), &f);
  if (h == INVALID_HANDLE_VALUE) return r;
  do if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) r.push_back(f.cFileName); while (FindNextFileA(h, &f));
  FindClose(h);
  return r;
}
std::vector<std::string> samples() {
  auto r = list("models", "*.*");
  r.erase(std::remove_if(r.begin(), r.end(), [](const std::string& f) { return !isModel(f); }), r.end());
  return r;
}
std::string slurp(const std::string& p) {
  std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str();
}

std::vector<std::string> profiles() {  // slicer.ini comes first: it is the user's own
  std::vector<std::string> r;
  if (std::ifstream(dir + "slicer.ini")) r.push_back("slicer.ini");
  for (auto& f : list("profiles", "*.ini")) r.push_back("profiles\\" + f);
  r.push_back("");  // the built-in generic printer goes last
  return r;
}
std::vector<std::string> filaments() {  // PLA first, then PETG, then the rest by name
  auto r = list("filaments", "*.ini");
  auto rank = [](const std::string& s) { return s.compare(0, 3, "pla") == 0 ? 0 : s.compare(0, 4, "petg") == 0 ? 1 : 2; };
  std::sort(r.begin(), r.end(), [&](const std::string& a, const std::string& b) { return rank(a) != rank(b) ? rank(a) < rank(b) : a.substr(0, a.size() - 4) < b.substr(0, b.size() - 4); });
  return r;
}
Config profile(const std::string& id) {
  Config c;
  for (auto& p : profiles()) if (p == id) { if (!id.empty()) c.load(dir + id); return c; }
  throw std::runtime_error("that printer profile is gone, choose another one");
}

std::string info() {
  std::string r = "{\"profiles\":[", warn; bool first = true; std::vector<std::string> shown;
  for (auto& id : profiles()) {
    try {
      Config c = profile(id);
      if (std::find(shown.begin(), shown.end(), c.printer) != shown.end()) continue;  // slicer.ini is often a copy of one in profiles
      shown.push_back(c.printer);
      r += (first ? "" : ",") + ("{\"id\":" + json(id)); first = false;
      for (auto& kv : c.dump()) if (kv.first != "start_gcode" && kv.first != "end_gcode") r += "," + json(kv.first) + ":" + json(kv.second);
      r += "}";
    } catch (std::exception& e) { warn = e.what(); }
  }
  r += "],\"filaments\":["; first = true;
  for (auto& id : filaments()) {
    try {
      Config c; c.loadFilament(dir + "filaments\\" + id);
      std::string note, text = slurp(dir + "filaments\\" + id); size_t at = text.find("# note: ");
      if (at != std::string::npos) note = text.substr(at + 8, text.find_first_of("\r\n", at) - at - 8);
      r += (first ? "" : ",") + ("{\"id\":" + json(id)) + ",\"name\":" + json(c.filament) + ",\"type\":" + json(c.filament_type) + ",\"note\":" + json(note) + ",\"nozzle\":" + std::to_string((int)c.nozzle_temp) + ",\"bed\":" + std::to_string((int)c.bed_temp) + "}";
      first = false;
    } catch (std::exception& e) { warn = e.what(); }
  }
  r += "],\"models\":["; first = true;
  for (auto& m : samples()) { r += (first ? "" : ",") + json(m); first = false; }
  return r + "],\"saved\":" + json(slurp(dir + "last_settings.ini")) + ",\"warning\":" + json(warn) + "}";
}

std::string slice(const std::string& settings) {
  if (model.plates.empty()) throw std::runtime_error("open a model first");
  std::vector<std::pair<std::string, std::string>> sets; std::string id, spool, line;
  std::istringstream in(settings);
  while (std::getline(in, line)) {
    size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    if (line.substr(0, eq) == "profile") id = line.substr(eq + 1);
    else if (line.substr(0, eq) == "spool") spool = line.substr(eq + 1);
    else if (line.compare(0, 6, "price.") == 0 || line.compare(0, 7, "before.") == 0) continue;  // only the page needs these
    else sets.push_back({line.substr(0, eq), line.substr(eq + 1)});
  }
  Config c = profile(id);
  if (!spool.empty()) {
    bool known = false; for (auto& f : filaments()) known |= f == spool;
    if (!known) throw std::runtime_error("that filament is gone from the filaments folder, choose another one");
    c.loadFilament(dir + "filaments\\" + spool);
  }
  for (auto& s : sets) c.set(s.first, s.second);
  gcode.clear(); preview.clear();  // never offer the G-code of older settings
  Sliced s = sliceModel(model, c);
  gcode = gcodeText(s.plan, c, modelName);
  if (s.plan.moves.size() <= 4000000) preview = previewText(s.plan, c, modelName, &s.colored);
  std::ofstream(dir + "last_settings.ini", std::ios::binary) << settings;
  std::string r = "{\"preview\":" + std::string(preview.empty() ? "false" : "true") + ",\"time\":" + json(duration(s.plan.stats.seconds)) + ",\"notes\":[";
  for (size_t i = 0; i < s.notes.size(); i++) r += (i ? "," : "") + json(s.notes[i]);
  return r + "]}";
}

bool sendAll(SOCKET s, const char* p, size_t n) {
  while (n) { int k = send(s, p, (int)std::min<size_t>(n, 1 << 20), 0); if (k <= 0) return false; p += k; n -= (size_t)k; }
  return true;
}
void reply(SOCKET s, const char* status, const char* type, const std::string& body) {
  std::string h = std::string("HTTP/1.1 ") + status + "\r\nContent-Type: " + type + "\r\nContent-Length: " + std::to_string(body.size()) +
                  "\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n";
  if (sendAll(s, h.data(), h.size())) sendAll(s, body.data(), body.size());
}
bool receive(SOCKET s, Request& q) {
  std::string in; size_t end; std::vector<char> b(1 << 18);
  while ((end = in.find("\r\n\r\n")) == std::string::npos) {
    int k = recv(s, b.data(), (int)b.size(), 0);
    if (k <= 0 || in.size() > 65536 + b.size()) return false;
    in.append(b.data(), (size_t)k);
  }
  std::string head = in.substr(0, end), url; std::istringstream(head) >> q.method >> url;
  for (auto& ch : head) ch = (char)tolower((unsigned char)ch);
  size_t at = head.find("\r\ncontent-length:"), want = at == std::string::npos ? 0 : (size_t)strtoull(head.c_str() + at + 17, nullptr, 10);
  if (url.compare(0, key.size() + 2, "/" + key + "/") != 0 || want > (size_t)1 << 30) return false;
  q.body = in.substr(end + 4); q.body.reserve(want);
  while (q.body.size() < want) { int k = recv(s, b.data(), (int)b.size(), 0); if (k <= 0) return false; q.body.append(b.data(), (size_t)k); }
  size_t ask = url.find('?');
  q.path = url.substr(key.size() + 2, ask == std::string::npos ? ask : ask - key.size() - 2);
  if (ask != std::string::npos) q.query = decode(url.substr(ask + 1));
  return true;
}

void serve(SOCKET s) {
  Request q;
  if (!receive(s, q)) { reply(s, "404 Not Found", "text/plain", ""); closesocket(s); return; }
  const char *text = "text/plain; charset=utf-8", *page = "text/html; charset=utf-8", *data = "application/json; charset=utf-8";
  try {
    if (q.path == "alive") {  // stays open as long as the window does
      windows++; seen = true;
      std::string h = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\n\r\nretry: 500\n\n";
      sendAll(s, h.data(), h.size());
      char b[64]; while (recv(s, b, sizeof b, 0) > 0) {}
      windows--;
    } else {
      std::lock_guard<std::mutex> lock(busy);
      if (q.path == "") reply(s, "200 OK", page, std::string((const char*)APP_HTML, sizeof APP_HTML));
      else if (q.path == "info") reply(s, "200 OK", data, info());
      else if (q.path == "preview") reply(s, "200 OK", page, preview);
      else if (q.path == "gcode" && !gcode.empty()) reply(s, "200 OK", text, gcode);
      else if (q.method == "POST" && (q.path == "model" || q.path == "sample")) {
        if (q.path == "sample") {
          bool known = false; for (auto& m : samples()) known |= json(m) == json(q.query);
          if (!known) throw std::runtime_error("that model is no longer in the models folder");
        }
        std::string paint; paint.swap(colors);
        Model m = q.path == "sample" ? openModel(dir + "models\\" + q.query) : parseModel(q.body, q.query, paint);  // a broken file leaves the open model alone
        model = std::move(m); modelName = q.query; gcode.clear(); preview.clear();
        std::string r = "{\"plates\":" + std::to_string(model.plates.size()) + ",\"filament\":" + json(filamentFile(model.filament)) + ",\"type\":" + json(model.filament) + ",\"settings\":{";
        for (size_t i = 0; i < model.settings.size(); i++) r += (i ? "," : "") + json(model.settings[i].first) + ":" + json(model.settings[i].second);
        reply(s, "200 OK", data, r + "}}");
      }
      else if (q.method == "POST" && q.path == "colors") { colors = std::move(q.body); reply(s, "200 OK", data, "{}"); }
      else if (q.method == "POST" && q.path == "slice") reply(s, "200 OK", data, slice(q.body));
      else reply(s, "404 Not Found", text, "not found");
    }
  } catch (std::bad_alloc&) { reply(s, "400 Bad Request", text, "this model needs more memory than is free"); }
  catch (std::exception& e) { reply(s, "400 Bad Request", text, e.what()); }
  shutdown(s, SD_SEND); closesocket(s);
}
}  // namespace

int runApp(const std::string& folder, bool show) {
  dir = folder;
  std::random_device rd; char b[16];
  for (int i = 0; i < 4; i++) { snprintf(b, sizeof b, "%08x", rd()); key += b; }
  WSADATA w;
  if (WSAStartup(MAKEWORD(2, 2), &w)) throw std::runtime_error("Windows networking did not start");
  SOCKET l = socket(AF_INET, SOCK_STREAM, 0);
  sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); int n = sizeof a;
  if (l == INVALID_SOCKET || bind(l, (sockaddr*)&a, sizeof a) || listen(l, SOMAXCONN) || getsockname(l, (sockaddr*)&a, &n))
    throw std::runtime_error("could not start the app window");
  std::thread([l] { for (;;) { SOCKET s = accept(l, nullptr, nullptr); if (s != INVALID_SOCKET) std::thread(serve, s).detach(); else Sleep(50); } }).detach();
  std::string url = "http://127.0.0.1:" + std::to_string(ntohs(a.sin_port)) + "/" + key + "/";
  if (!show) { printf("%s\n", url.c_str()); fflush(stdout); }
  else if ((INT_PTR)ShellExecuteA(nullptr, "open", "msedge.exe", ("--app=" + url + " --window-size=1360,900").c_str(), nullptr, SW_SHOWNORMAL) <= 32 &&
           (INT_PTR)ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL) <= 32)
    throw std::runtime_error("could not open a browser window");
  // Quit a few seconds after the window closes; a reload reconnects well before that.
  for (int idle = 0; idle < (seen ? 12 : 480); Sleep(250)) idle = windows > 0 ? 0 : idle + 1;
  return 0;
}
#else
#include <stdexcept>
int runApp(const std::string&, bool) { throw std::runtime_error("the app window is Windows only. Run: slicer model.3mf"); }
#endif
