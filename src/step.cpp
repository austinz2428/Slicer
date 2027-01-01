// STEP files hold exact curved surfaces. stepread.exe (stepread.cpp) turns them into triangles and this file runs it.
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include "model.h"
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>

namespace {
struct TempFiles {  // removed again whatever happens
  std::wstring folder, in, out;
  TempFiles() {
    wchar_t b[MAX_PATH + 1]; GetTempPathW(MAX_PATH, b); folder = b;
    std::wstring id = L"slicer" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64());
    in = id + L".step"; out = id + L".tri";
  }
  ~TempFiles() { DeleteFileW((folder + in).c_str()); DeleteFileW((folder + out).c_str()); }
};
}  // namespace

static std::string convert(const std::string& raw, const std::string& name) {
  TempFiles f;
  std::ofstream w((f.folder + f.in).c_str(), std::ios::binary);
  if (!w.write(raw.data(), (std::streamsize)raw.size()) || !w.flush()) throw std::runtime_error("there is no room in the temporary folder to convert " + name);
  w.close();
  wchar_t exe[1024]; MultiByteToWideChar(CP_ACP, 0, stepReader.c_str(), -1, exe, 1024);
  std::wstring line = L"\"" + std::wstring(exe) + L"\" " + f.in + L" " + f.out;
  STARTUPINFOW si = {}; si.cb = sizeof si; PROCESS_INFORMATION p = {};
  // The job ends the helper when the slicer is closed in the middle of a conversion.
  HANDLE job = CreateJobObjectW(nullptr, nullptr); JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim = {};
  lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
  SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof lim);
  // Started in the temporary folder, so the names it gets are plain even when the user's folder is not.
  if (!CreateProcessW(exe, &line[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, f.folder.c_str(), &si, &p)) {
    CloseHandle(job);
    throw std::runtime_error("STEP files need the \"step\" folder next to slicer.exe, and it is missing. Put it back, or export the model as 3MF");
  }
  AssignProcessToJobObject(job, p.hProcess); ResumeThread(p.hThread);
  WaitForSingleObject(p.hProcess, INFINITE);
  DWORD code = 1; GetExitCodeProcess(p.hProcess, &code); CloseHandle(p.hThread); CloseHandle(p.hProcess); CloseHandle(job);
  std::ifstream r((f.folder + f.out).c_str(), std::ios::binary);
  std::string tri((std::istreambuf_iterator<char>(r)), std::istreambuf_iterator<char>());
  if (tri.compare(0, 4, "ERR ") == 0) throw std::runtime_error(name + " " + (tri.c_str() + 4));
  if (code || tri.compare(0, 4, "TRI1") != 0) throw std::runtime_error(name + " could not be converted. Export it as 3MF or STL and open that");
  return tri;
}
#else
static std::string convert(const std::string&, const std::string&) { throw std::runtime_error("STEP files open on Windows only. Export the model as 3MF"); }
#endif

Model parseStep(const std::string& raw, const std::string& name) {
  std::string tri = convert(raw, name);
  const size_t each = 9 * 8 + 4; size_t n = (tri.size() - 4) / each;
  Soup s; s.corners.resize(n * 3); s.colors.resize(n);
  for (size_t i = 0; i < n; i++) { memcpy(&s.corners[i * 3], &tri[4 + i * each], 72); memcpy(&s.colors[i], &tri[4 + i * each + 72], 4); }
  Model m; m.plates.push_back(meshOf(s.corners, s.colors, name));
  return m;
}
