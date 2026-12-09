// Update check: once per start, on a worker thread, asks GitHub for the
// releases of FLOAT_UPDATE_REPO and offers the newest one of this major version
// that is newer than this build (update_rules.h). Nothing is downloaded or run:
// the menu opens the release page in the default browser.
#include "app.h"

#include <shellapi.h>
#include <winhttp.h>

#include "update_rules.h"
#include "version.h"

#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif

namespace {

struct Result {
  std::wstring tag;     // the newer release, or ""
  std::wstring status;  // what happened, for the self-test
};

std::wstring g_tag;
std::wstring g_status = L"not run";
LONG g_running = 0;

std::wstring Wide(const std::string& s) {
  std::wstring w;
  for (char c : s) w += (wchar_t)(unsigned char)c;  // tags are ASCII
  return w;
}

// GET https://api.github.com/repos/<repo>/releases -> body, or "" with *status set.
// winhttp.dll is loaded here, so that it is never loaded when the check is off.
std::string FetchReleases(std::wstring* status) {
  HMODULE dll = LoadLibraryExW(L"winhttp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!dll) return *status = L"winhttp.dll not loaded", "";
#define FN(name) auto p##name = reinterpret_cast<decltype(&name)>(reinterpret_cast<void*>(GetProcAddress(dll, #name)))
  FN(WinHttpOpen);
  FN(WinHttpConnect);
  FN(WinHttpOpenRequest);
  FN(WinHttpSendRequest);
  FN(WinHttpReceiveResponse);
  FN(WinHttpQueryHeaders);
  FN(WinHttpQueryDataAvailable);
  FN(WinHttpReadData);
  FN(WinHttpSetTimeouts);
  FN(WinHttpCloseHandle);
#undef FN
  if (!pWinHttpOpen || !pWinHttpConnect || !pWinHttpOpenRequest || !pWinHttpSendRequest ||
      !pWinHttpReceiveResponse || !pWinHttpQueryHeaders || !pWinHttpQueryDataAvailable || !pWinHttpReadData ||
      !pWinHttpSetTimeouts || !pWinHttpCloseHandle)
    return *status = L"winhttp.dll without the functions", "";

  std::string body;
  const wchar_t* step = L"WinHttpOpen";
  // The system's proxy settings (automatic on Windows 8.1 and later).
  HINTERNET session = pWinHttpOpen(L"Float/" FLOAT_VER_LABEL, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                   WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  HINTERNET connect = nullptr, request = nullptr;
  DWORD code = 0, size = sizeof(code);
  if (session) {
    pWinHttpSetTimeouts(session, 10000, 10000, 10000, 15000);
    step = L"WinHttpConnect";
    connect = pWinHttpConnect(session, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
  }
  if (connect) {
    step = L"WinHttpOpenRequest";
    request = pWinHttpOpenRequest(connect, L"GET", L"/repos/" FLOAT_UPDATE_REPO L"/releases?per_page=30", nullptr,
                                  WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
  }
  if (request) {
    step = L"WinHttpSendRequest";
    const wchar_t headers[] = L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
    if (pWinHttpSendRequest(request, headers, (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        (step = L"WinHttpReceiveResponse", pWinHttpReceiveResponse(request, nullptr)) &&
        (step = L"WinHttpQueryHeaders",
         pWinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                              WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX))) {
      step = nullptr;
      DWORD avail = 0;
      while (body.size() < (4u << 20) && pWinHttpQueryDataAvailable(request, &avail) && avail) {
        size_t at = body.size();
        body.resize(at + avail);
        DWORD got = 0;
        if (!pWinHttpReadData(request, &body[at], avail, &got)) {
          body.resize(at);
          step = L"WinHttpReadData";
          break;
        }
        body.resize(at + got);
      }
    }
  }
  DWORD error = GetLastError();
  if (request) pWinHttpCloseHandle(request);
  if (connect) pWinHttpCloseHandle(connect);
  if (session) pWinHttpCloseHandle(session);
  // winhttp.dll stays loaded: its own threads may still be finishing.

  if (step) {
    *status = std::wstring(L"error ") + std::to_wstring(error) + L" in " + step;
    return "";
  }
  if (code != 200 || body.empty()) {
    *status = L"HTTP " + std::to_wstring(code) + (body.empty() ? L", empty" : L"");
    return "";
  }
  return body;
}

DWORD WINAPI Worker(void* param) {
  Sleep((DWORD)(UINT_PTR)param);  // after the first page has had its start
  auto* r = new Result;
  std::string body = FetchReleases(&r->status);
  if (!body.empty()) {
    std::vector<update::Release> list;
    if (!update::ParseReleases(body, &list)) {
      r->status = L"unreadable answer (" + std::to_wstring(body.size()) + L" bytes)";
    } else {
      r->tag = Wide(update::Pick(list, FLOAT_VER_MAJOR, FLOAT_BASE_TAG, FLOAT_FINAL_BUILD != 0));
      r->status = (r->tag.empty() ? L"none newer than '" FLOAT_BASE_TAG L"'" : L"newer " + r->tag) + L" (" +
                  std::to_wstring(list.size()) + L" releases)";
    }
  }
  if (!g.hwnd || !PostMessageW(g.hwnd, WM_APP_UPDATE, 0, (LPARAM)r)) delete r;
  InterlockedExchange(&g_running, 0);
  return 0;
}

}  // namespace

void UpdateCheckStart(DWORD delayMs) {
  if (InterlockedExchange(&g_running, 1)) return;
  g_status = L"running";
  HANDLE t = CreateThread(nullptr, 64 * 1024, Worker, (void*)(UINT_PTR)delayMs, STACK_SIZE_PARAM_IS_A_RESERVATION,
                          nullptr);
  if (t) {
    CloseHandle(t);
  } else {
    g_status = L"no thread";
    InterlockedExchange(&g_running, 0);
  }
}

void UpdateOnResult(LPARAM lp) {
  auto* r = reinterpret_cast<Result*>(lp);
  g_tag = r->tag;
  g_status = r->status;
  delete r;
  if (g_tag.empty() || g_tag == g.cfg.updateNotified) return;
  // Said once per new release: after that, the menu item is enough.
  g.cfg.updateNotified = g_tag;
  // The tag is a version ([0-9A-Za-z.-]): nothing to escape.
  RunScript((L"window.__float&&__float.notice(\"Float の新しいバージョン " + g_tag +
             L" があります（右クリックのメニューから）\")").c_str());
}

const std::wstring& UpdateTag() { return g_tag; }
const std::wstring& UpdateStatus() { return g_status; }

void UpdateOpenPage() {
  if (g_tag.empty()) return;
  std::wstring url = L"https://github.com/" FLOAT_UPDATE_REPO L"/releases/tag/" + g_tag;
  ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
