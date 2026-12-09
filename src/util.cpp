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
