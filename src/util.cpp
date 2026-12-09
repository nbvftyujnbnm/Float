#include "app.h"

#include <cwctype>

std::wstring Trim(const std::wstring& s) {
  size_t b = 0, e = s.size();
  while (b < e && std::iswspace(s[b])) ++b;
  while (e > b && std::iswspace(s[e - 1])) --e;
  return s.substr(b, e - b);
}

bool StartsWithI(const std::wstring& s, const wchar_t* prefix) {
  size_t n = wcslen(prefix);
  return s.size() >= n && _wcsnicmp(s.c_str(), prefix, n) == 0;
}

static std::wstring UrlEncode(const std::wstring& s) {
  int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
  std::string u(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &u[0], n, nullptr, nullptr);
  static const char hex[] = "0123456789ABCDEF";
  std::wstring out;
  for (unsigned char c : u) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') {
      out += (wchar_t)c;
    } else if (c == ' ') {
      out += L'+';
    } else {
      out += L'%';
      out += (wchar_t)hex[c >> 4];
      out += (wchar_t)hex[c & 15];
    }
  }
  return out;
}

// Turns what the user typed into something navigable:
//   "https://..."        as is
//   "C:\movies\a.mp4"    file:///C:/movies/a.mp4
//   "youtube.com/xyz"    https://youtube.com/xyz
//   "lofi hip hop"       search URL
std::wstring NormalizeInput(const std::wstring& input, const std::wstring& searchUrl) {
  std::wstring s = Trim(input);
  if (s.empty()) return s;
  if (StartsWithI(s, L"http://") || StartsWithI(s, L"https://") ||
      StartsWithI(s, L"file:") || StartsWithI(s, L"about:")) {
    return s;
  }
  if (s.size() > 2 && std::iswalpha(s[0]) && s[1] == L':' && (s[2] == L'\\' || s[2] == L'/')) {
    std::wstring f = L"file:///";
    for (wchar_t c : s) f += (c == L'\\') ? L'/' : c;
    return f;
  }
  bool hasSpace = s.find_first_of(L" \t\u3000") != std::wstring::npos;
  bool hostLike = s.find(L'.') != std::wstring::npos || StartsWithI(s, L"localhost");
  if (!hasSpace && hostLike) return L"https://" + s;

  return MakeSearchUrl(s, searchUrl);
}

std::wstring MakeSearchUrl(const std::wstring& words, const std::wstring& searchUrl) {
  std::wstring q = UrlEncode(words);
  std::wstring u = searchUrl.empty() ? L"https://www.youtube.com/results?search_query=%s" : searchUrl;
  size_t p = u.find(L"%s");
  if (p == std::wstring::npos) return u + q;
  return u.replace(p, 2, q);
}

// RCDATA resources are UTF-8 text.
std::wstring LoadTextResource(int id) {
  HRSRC r = FindResourceW(g.inst, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10) /*RT_RCDATA*/);
  if (!r) return L"";
  HGLOBAL h = LoadResource(g.inst, r);
  const char* p = h ? static_cast<const char*>(LockResource(h)) : nullptr;
  int n = (int)SizeofResource(g.inst, r);
  if (!p || n <= 0) return L"";
  if (n >= 3 && (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) {
    p += 3;
    n -= 3;
  }
  int wn = MultiByteToWideChar(CP_UTF8, 0, p, n, nullptr, 0);
  std::wstring w(wn, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, p, n, &w[0], wn);
  return w;
}

std::wstring HtmlEscape(const std::wstring& s) {
  std::wstring o;
  for (wchar_t c : s) {
    switch (c) {
      case L'&': o += L"&amp;"; break;
      case L'<': o += L"&lt;"; break;
      case L'>': o += L"&gt;"; break;
      case L'"': o += L"&quot;"; break;
      case L'\'': o += L"&#39;"; break;
      default: o += c;
    }
  }
  return o;
}

std::wstring ExeDir() {
  wchar_t buf[MAX_PATH * 2];
  DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
  std::wstring p(buf, n);
  size_t k = p.find_last_of(L"\\/");
  return k == std::wstring::npos ? L"." : p.substr(0, k);
}

namespace {

std::vector<std::wstring> SplitArgs(const std::wstring& s) {
  std::vector<std::wstring> out;
  std::wstring cur;
  bool quoted = false, any = false;
  for (wchar_t c : s) {
    if (c == L'"') {
      quoted = !quoted;
      cur += c;
      any = true;
    } else if (!quoted && (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n')) {
      if (any) out.push_back(cur);
      cur.clear();
      any = false;
    } else {
      cur += c;
      any = true;
    }
  }
  if (any) out.push_back(cur);
  return out;
}

void Remove(std::vector<std::wstring>& v, const std::wstring& x) {
  for (auto it = v.begin(); it != v.end();) it = *it == x ? v.erase(it) : it + 1;
}

std::wstring Join(const std::vector<std::wstring>& v, wchar_t sep) {
  std::wstring o;
  for (const auto& x : v) {
    if (!o.empty()) o += sep;
    o += x;
  }
  return o;
}

}  // namespace

std::wstring MergeBrowserArgs(const std::vector<std::wstring>& parts) {
  static const wchar_t kEnable[] = L"--enable-features=", kDisable[] = L"--disable-features=";
  const size_t ne = wcslen(kEnable), nd = wcslen(kDisable);
  std::vector<std::wstring> other, enabled, disabled;
  for (const auto& part : parts) {
    for (const auto& a : SplitArgs(part)) {
      bool en = a.compare(0, ne, kEnable) == 0, dis = a.compare(0, nd, kDisable) == 0;
      if (!en && !dis) {
        Remove(other, a);
        other.push_back(a);
        continue;
      }
      std::wstring list = a.substr(en ? ne : nd), item;
      list += L',';
      for (wchar_t c : list) {
        if (c != L',') {
          if (c != L'"') item += c;
          continue;
        }
        item = Trim(item);
        if (!item.empty()) {
          Remove(enabled, item);
          Remove(disabled, item);
          (en ? enabled : disabled).push_back(item);
        }
        item.clear();
      }
    }
  }
  if (!enabled.empty()) other.push_back(kEnable + Join(enabled, L','));
  if (!disabled.empty()) other.push_back(kDisable + Join(disabled, L','));
  return Join(other, L' ');
}

// ---- YouTube URLs ------------------------------------------------------------

// The player page has an origin of its own. On YouTube's origin (tried:
// https://www.youtube.com/float/watch) the embedded player refuses to play
// with error 152.
const wchar_t kPlayerPrefix[] = L"https://float.example/";

static std::wstring Lower(std::wstring s) {
  for (auto& c : s) c = (wchar_t)std::towlower(c);
  return s;
}

static bool IsVideoId(const std::wstring& s) {
  if (s.size() != 11) return false;
  for (wchar_t c : s)
    if (!(std::iswalnum(c) && c < 128) && c != L'-' && c != L'_') return false;
  return true;
}

// Playlists the embedded player can play (not mixes such as RD...).
static bool IsPlaylistId(const std::wstring& s) {
  if (s.size() < 4 || s.size() > 64) return false;
  for (wchar_t c : s)
    if (!(std::iswalnum(c) && c < 128) && c != L'-' && c != L'_') return false;
  return StartsWithI(s, L"PL") || StartsWithI(s, L"UU") || StartsWithI(s, L"OLAK") ||
         StartsWithI(s, L"FL");
}

// "90", "90s", "1m30s", "1h2m3s" -> seconds.
static int ParseSeconds(const std::wstring& t) {
  int total = 0, n = 0;
  bool digits = false;
  for (wchar_t c : t) {
    if (c >= L'0' && c <= L'9') {
      n = n * 10 + (c - L'0');
      digits = true;
      if (n > 1000000) return 0;
    } else if (c == L'h' || c == L'm' || c == L's') {
      total += n * (c == L'h' ? 3600 : c == L'm' ? 60 : 1);
      n = 0;
      digits = false;
    } else {
      return 0;
    }
  }
  return digits ? total + n : total;
}

static std::wstring QueryValue(const std::wstring& query, const wchar_t* name) {
  size_t n = wcslen(name);
  size_t p = 0;
  while (p < query.size()) {
    size_t e = query.find(L'&', p);
    if (e == std::wstring::npos) e = query.size();
    if (e - p > n && query.compare(p, n, name) == 0 && query[p + n] == L'=')
      return query.substr(p + n + 1, e - p - n - 1);
    p = e + 1;
  }
  return L"";
}

bool ParseYouTube(const std::wstring& url, YouTubeRef* ref) {
  YouTubeRef r;
  std::wstring u = Trim(url);
  size_t scheme = u.find(L"://");
  if (scheme == std::wstring::npos) return false;
  std::wstring proto = Lower(u.substr(0, scheme));
  if (proto != L"https" && proto != L"http") return false;
  size_t hostEnd = u.find_first_of(L"/?#", scheme + 3);
  std::wstring host = Lower(u.substr(scheme + 3, hostEnd == std::wstring::npos ? std::wstring::npos
                                                                              : hostEnd - scheme - 3));
  std::wstring rest = hostEnd == std::wstring::npos ? L"/" : u.substr(hostEnd);
  size_t hash = rest.find(L'#');
  if (hash != std::wstring::npos) rest.resize(hash);
  size_t qm = rest.find(L'?');
  std::wstring path = qm == std::wstring::npos ? rest : rest.substr(0, qm);
  std::wstring query = qm == std::wstring::npos ? L"" : rest.substr(qm + 1);
  if (path.empty()) path = L"/";

  auto segment = [&](const wchar_t* prefix) -> std::wstring {
    size_t n = wcslen(prefix);
    if (path.size() <= n || path.compare(0, n, prefix) != 0) return L"";
    std::wstring s = path.substr(n);
    size_t slash = s.find(L'/');
    return slash == std::wstring::npos ? s : s.substr(0, slash);
  };
  bool youtube = host == L"youtube.com" || host == L"www.youtube.com" || host == L"m.youtube.com" ||
                 host == L"youtube-nocookie.com" || host == L"www.youtube-nocookie.com";
  if (host == L"youtu.be") {
    r.id = segment(L"/");
  } else if (youtube || StartsWithI(u, kPlayerPrefix)) {
    if (path == L"/watch") r.id = QueryValue(query, L"v");
    else if (!(r.id = segment(L"/shorts/")).empty() || !(r.id = segment(L"/live/")).empty() ||
             !(r.id = segment(L"/embed/")).empty() || !(r.id = segment(L"/v/")).empty()) {
    } else if (path != L"/playlist") return false;
  } else {
    return false;
  }
  if (!IsVideoId(r.id)) r.id.clear();
  std::wstring list = QueryValue(query, L"list");
  if (IsPlaylistId(list)) r.list = list;
  std::wstring t = QueryValue(query, L"t");
  if (t.empty()) t = QueryValue(query, L"start");
  r.start = ParseSeconds(t);
  if (r.id.empty() && r.list.empty()) return false;
  if (ref) *ref = r;
  return true;
}

bool IsPlayerUrl(const std::wstring& url) {
  return StartsWithI(url, kPlayerPrefix);
}

static std::wstring RefQuery(const YouTubeRef& r, bool first) {
  std::wstring q;
  auto add = [&](const wchar_t* k, const std::wstring& v) {
    q += (q.empty() && first ? L"?" : L"&") + std::wstring(k) + L"=" + v;
  };
  if (!r.id.empty()) add(L"v", r.id);
  if (!r.list.empty()) add(L"list", r.list);
  if (r.start > 0) add(L"t", std::to_wstring(r.start));
  return q;
}

std::wstring PlayerUrl(const YouTubeRef& r) {
  return std::wstring(kPlayerPrefix) + L"watch" + RefQuery(r, true);
}

// Float's light YouTube home and search page. On YouTube's origin, so that it
// can call YouTube's API with the user's sign-in; "_float" is no YouTube path
// (custom channel URLs cannot start with "_").
const wchar_t kLightPrefix[] = L"https://www.youtube.com/_float/";

bool IsLightUrl(const std::wstring& url) {
  return StartsWithI(url, kLightPrefix);
}

std::wstring LightUrl(const std::wstring& url) {
  std::wstring u = Trim(url);
  size_t scheme = u.find(L"://");
  if (scheme == std::wstring::npos) return L"";
  std::wstring proto = Lower(u.substr(0, scheme));
  if (proto != L"https" && proto != L"http") return L"";
  size_t hostEnd = u.find_first_of(L"/?#", scheme + 3);
  std::wstring host = Lower(u.substr(scheme + 3, hostEnd == std::wstring::npos ? std::wstring::npos
                                                                              : hostEnd - scheme - 3));
  if (host != L"youtube.com" && host != L"www.youtube.com" && host != L"m.youtube.com") return L"";
  std::wstring rest = hostEnd == std::wstring::npos ? L"/" : u.substr(hostEnd);
  size_t hash = rest.find(L'#');
  if (hash != std::wstring::npos) rest.resize(hash);
  size_t qm = rest.find(L'?');
  std::wstring path = qm == std::wstring::npos ? rest : rest.substr(0, qm);
  std::wstring query = qm == std::wstring::npos ? L"" : rest.substr(qm + 1);
  if (QueryValue(query, L"float") == L"off") return L"";  // "YouTube のページで開く"
  std::wstring home = std::wstring(kLightPrefix) + L"home";
  if (path.empty() || path == L"/") return home;
  if (path == L"/feed/subscriptions") return home + L"?tab=subs";
  if (path == L"/results" || path == L"/search") {
    std::wstring q = QueryValue(query, L"search_query");
    if (q.empty()) q = QueryValue(query, L"q");
    for (wchar_t c : q)  // already URL-encoded: keep it, but nothing that ends the query
      if (c == L'&' || c == L'#' || c <= L' ') return home;
    return q.empty() ? home : home + L"?q=" + q;
  }
  // Channels: /@handle, /channel/UC…, /c/name, /user/name, then an optional
  // tab the light page shows (videos, streams, playlists; featured = videos).
  size_t a = path.find(L'/', 1);
  std::wstring first = path.substr(1, a == std::wstring::npos ? std::wstring::npos : a - 1);
  std::wstring base, tab;
  if (first.size() > 1 && first[0] == L'@') {
    base = L"/" + first;
  } else if (first == L"channel" || first == L"c" || first == L"user") {
    if (a == std::wstring::npos) return L"";
    size_t b = path.find(L'/', a + 1);
    std::wstring name = path.substr(a + 1, b == std::wstring::npos ? std::wstring::npos : b - a - 1);
    if (name.empty() || (first == L"channel" && (name.size() != 24 || !StartsWithI(name, L"UC"))))
      return L"";
    base = L"/" + first + L"/" + name;
    a = b;
  } else {
    return L"";
  }
  for (wchar_t c : base)  // goes into a query: nothing that would end or change it
    if (c == L'&' || c == L'+' || c == L'?' || c == L'#' || c <= L' ') return L"";
  std::wstring sub = a == std::wstring::npos ? L"" : path.substr(a);
  if (sub == L"/videos" || sub == L"/streams" || sub == L"/playlists") tab = sub.substr(1);
  else if (!sub.empty() && sub != L"/" && sub != L"/featured") return L"";  // shorts, community, about…
  return home + L"?ch=" + base + (tab.empty() ? L"" : L"&tab=" + tab);
}

std::wstring WatchUrl(const YouTubeRef& r) {
  if (r.id.empty()) return L"https://www.youtube.com/playlist?list=" + r.list;
  return L"https://www.youtube.com/watch" + RefQuery(r, true);
}
