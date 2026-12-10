// The Discord window (Float.exe --discord): Discord's own web app in a second
// Float window, kept to Discord, as light as Float can make it from outside
// the page. Pure functions here (tests/discord); the rest in browser.cpp.
//
// Float only hosts the official web app: it does not log in for the user,
// read the user's token, or change what the app's code does (an unofficial
// client or a modified one is against Discord's terms).
#pragma once
#include <string>

namespace discord {

const wchar_t kHome[] = L"https://discord.com/channels/@me";
// Where its notifications are allowed from (D-2).
const wchar_t kOrigin[] = L"https://discord.com";
// The self-test's page on Discord's origin, served by Float (never fetched).
const wchar_t kTestPage[] = L"https://discord.com/_float/test";

// Requests answered with an empty 204 by Float (BlockAds): the app's usage
// analytics, its client metrics and its error reports. Same-origin requests,
// so the app sees them succeed and does not retry.
const wchar_t* const kBlocked[] = {
    L"*://*discord.com/api/v*/science*",
    L"*://*discord.com/api/v*/metrics*",
    L"*://*discord.com/error-reporting-proxy/*",
};

inline std::wstring Lower(std::wstring s) {
  for (auto& c : s)
    if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
  return s;
}

// The host of an http(s) URL in lower case, without user info, port or a
// trailing dot; empty if it is not http(s).
inline std::wstring HostOf(const std::wstring& url) {
  std::wstring head = Lower(url.substr(0, 8));
  size_t start;
  if (head.compare(0, 8, L"https://") == 0) start = 8;
  else if (head.compare(0, 7, L"http://") == 0) start = 7;
  else return L"";
  size_t end = url.find_first_of(L"/?#\\", start);
  std::wstring host = Lower(url.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start));
  size_t at = host.rfind(L'@');
  if (at != std::wstring::npos) host.erase(0, at + 1);
  size_t colon = host.find(L':');
  if (colon != std::wstring::npos) host.erase(colon);
  while (!host.empty() && host.back() == L'.') host.pop_back();
  return host;
}

// Pages that stay in the Discord window: the app (and its test builds), its
// login, invites and the old domain, which redirect to it. Everything else
// (links in messages, attachments opened in a browser, help pages) goes to the
// main Float window.
inline bool IsDiscordPage(const std::wstring& url) {
  std::wstring h = HostOf(url);
  return h == L"discord.com" || h == L"www.discord.com" || h == L"ptb.discord.com" || h == L"canary.discord.com" ||
         h == L"discord.gg" || h == L"discordapp.com" || h == L"www.discordapp.com";
}

}  // namespace discord
