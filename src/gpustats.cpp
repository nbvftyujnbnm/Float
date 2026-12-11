// G-0: the GPU use of Float's processes (Float.exe and the WebView2 processes
// of its browser, the GPU process among them), from Windows' performance
// counters "GPU Engine" and "GPU Process Memory": what Task Manager shows per
// process. pdh.dll is loaded only while measuring.
#include "app.h"

#include <pdh.h>
#include <pdhmsg.h>

#include "vr_bench.h"

namespace {

using OpenQueryFn = PDH_STATUS(WINAPI*)(LPCWSTR, DWORD_PTR, PDH_HQUERY*);
using AddCounterFn = PDH_STATUS(WINAPI*)(PDH_HQUERY, LPCWSTR, DWORD_PTR, PDH_HCOUNTER*);
using CollectFn = PDH_STATUS(WINAPI*)(PDH_HQUERY);
using ArrayFn = PDH_STATUS(WINAPI*)(PDH_HCOUNTER, DWORD, LPDWORD, LPDWORD, PPDH_FMT_COUNTERVALUE_ITEM_W);
using CloseQueryFn = PDH_STATUS(WINAPI*)(PDH_HQUERY);

struct Pdh {
  HMODULE dll = nullptr;
  OpenQueryFn open = nullptr;
  AddCounterFn add = nullptr;
  CollectFn collect = nullptr;
  ArrayFn array = nullptr;
  CloseQueryFn close = nullptr;
  PDH_HQUERY query = nullptr;
  PDH_HCOUNTER engine = nullptr, dedicated = nullptr, shared = nullptr;
  bool primed = false;  // busy % needs two collections
} g_pdh;

template <typename F>
bool Load(F* f, const char* name) {
  *f = reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(g_pdh.dll, name)));
  return *f != nullptr;
}

// Each instance of a wildcard counter, formatted.
template <typename Each>
void ForEach(PDH_HCOUNTER c, DWORD format, Each each) {
  if (!c) return;
  DWORD bytes = 0, count = 0;
  if (g_pdh.array(c, format, &bytes, &count, nullptr) != (PDH_STATUS)PDH_MORE_DATA || !bytes) return;
  std::vector<BYTE> buf(bytes);
  auto* items = reinterpret_cast<PPDH_FMT_COUNTERVALUE_ITEM_W>(buf.data());
  if (g_pdh.array(c, format, &bytes, &count, items) != ERROR_SUCCESS) return;
  for (DWORD i = 0; i < count; ++i)
    if (items[i].FmtValue.CStatus == ERROR_SUCCESS && items[i].szName) each(std::wstring(items[i].szName), items[i].FmtValue);
}

}  // namespace

bool GpuStatsOpen() {
  if (g_pdh.query) return true;
  g_pdh.dll = LoadLibraryExW(L"pdh.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!g_pdh.dll) return false;
  if (!Load(&g_pdh.open, "PdhOpenQueryW") || !Load(&g_pdh.add, "PdhAddEnglishCounterW") ||
      !Load(&g_pdh.collect, "PdhCollectQueryData") || !Load(&g_pdh.array, "PdhGetFormattedCounterArrayW") ||
      !Load(&g_pdh.close, "PdhCloseQuery") || g_pdh.open(nullptr, 0, &g_pdh.query) != ERROR_SUCCESS) {
    GpuStatsClose();
    return false;
  }
  // Windows 10 1709 and later; on a PC without these counters, nothing is added.
  g_pdh.add(g_pdh.query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &g_pdh.engine);
  g_pdh.add(g_pdh.query, L"\\GPU Process Memory(*)\\Dedicated Usage", 0, &g_pdh.dedicated);
  g_pdh.add(g_pdh.query, L"\\GPU Process Memory(*)\\Shared Usage", 0, &g_pdh.shared);
  if (!g_pdh.engine && !g_pdh.dedicated) {
    GpuStatsClose();
    return false;
  }
  g_pdh.collect(g_pdh.query);
  g_pdh.primed = false;
  return true;
}

void GpuStatsClose() {
  if (g_pdh.query && g_pdh.close) g_pdh.close(g_pdh.query);
  if (g_pdh.dll) FreeLibrary(g_pdh.dll);
  g_pdh = Pdh{};
}

// Since the last sample (the first one after Open only primes: false).
bool GpuStatsSample(const std::vector<DWORD>& pids, vrbench::GpuUse* out, const std::vector<DWORD>& hosts) {
  *out = vrbench::GpuUse{};
  if (!g_pdh.query || g_pdh.collect(g_pdh.query) != ERROR_SUCCESS) return false;
  if (!g_pdh.primed) {
    g_pdh.primed = true;
    return false;
  }
  auto ours = [&pids](const std::wstring& instance) {
    DWORD pid = vrbench::PidOf(instance);
    return pid && std::find(pids.begin(), pids.end(), pid) != pids.end();
  };
  ForEach(g_pdh.engine, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, [&](const std::wstring& name, const PDH_FMT_COUNTERVALUE& v) {
    if (ours(name)) vrbench::AddEngine(out, vrbench::EngineOf(name), v.doubleValue);
  });
  auto host = [&hosts](const std::wstring& instance) {
    DWORD pid = vrbench::PidOf(instance);
    return pid && std::find(hosts.begin(), hosts.end(), pid) != hosts.end();
  };
  ForEach(g_pdh.dedicated, PDH_FMT_LARGE, [&](const std::wstring& name, const PDH_FMT_COUNTERVALUE& v) {
    double mb = (double)v.largeValue / (1024 * 1024);
    if (ours(name)) out->dedicatedMB += mb;
    if (host(name)) out->hostDedicatedMB += mb;
  });
  ForEach(g_pdh.shared, PDH_FMT_LARGE, [&](const std::wstring& name, const PDH_FMT_COUNTERVALUE& v) {
    double mb = (double)v.largeValue / (1024 * 1024);
    if (ours(name)) out->sharedMB += mb;
    if (host(name)) out->hostSharedMB += mb;
  });
  out->samples = 1;
  return true;
}

// ---- G-3: the GPU scheduler's priority class of a process ----
// D3DKMTSetProcessSchedulingPriorityClass (gdi32.dll): below normal, the GPU
// runs the game's work before Chromium's drawing and video when both wait.

namespace {

using SetClassFn = LONG(APIENTRY*)(HANDLE, INT);   // NTSTATUS, D3DKMT_SCHEDULINGPRIORITYCLASS
using GetClassFn = LONG(APIENTRY*)(HANDLE, INT*);

template <typename F>
F Gdi(const char* name) {
  HMODULE gdi = GetModuleHandleW(L"gdi32.dll");
  return gdi ? reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(gdi, name))) : nullptr;
}

// The process, with the first of these rights it gives (*error: OpenProcess's, if none).
HANDLE OpenFor(DWORD pid, DWORD a, DWORD b, long* error) {
  if (pid == GetCurrentProcessId()) return GetCurrentProcess();
  HANDLE p = OpenProcess(a, FALSE, pid);
  if (!p) p = OpenProcess(b, FALSE, pid);
  if (!p && error) *error = (long)GetLastError();
  return p;
}

void Close(HANDLE p) {
  if (p && p != GetCurrentProcess()) CloseHandle(p);
}

}  // namespace

bool GpuSetPriority(DWORD pid, int priorityClass, long* error) {
  static SetClassFn set = Gdi<SetClassFn>("D3DKMTSetProcessSchedulingPriorityClass");
  if (!set || !pid) return false;
  HANDLE p = OpenFor(pid, PROCESS_SET_INFORMATION | PROCESS_QUERY_INFORMATION,
                     PROCESS_SET_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION, error);
  if (!p) return false;
  LONG s = set(p, priorityClass);
  if (s < 0 && error) *error = s;
  Close(p);
  return s >= 0;
}

int GpuPriority(DWORD pid, long* error) {
  static GetClassFn get = Gdi<GetClassFn>("D3DKMTGetProcessSchedulingPriorityClass");
  if (!get || !pid) return -1;
  HANDLE p = OpenFor(pid, PROCESS_QUERY_INFORMATION, PROCESS_QUERY_LIMITED_INFORMATION, error);
  if (!p) return -1;
  INT c = -1;
  LONG s = get(p, &c);
  if (s < 0) {
    c = -1;
    if (error) *error = s;
  }
  Close(p);
  return c;
}
