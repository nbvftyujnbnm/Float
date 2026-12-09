// Which GitHub release, if any, is an update for this build (update.cpp).
// Plain C++ without Windows headers: tests/update/test.cpp checks it on Linux.
#pragma once
#include <string>
#include <vector>

namespace update {

// "v2.0.0-beta.1" (build metadata after '+' is ignored). ok = false if it is not one.
struct Version {
  bool ok = false;
  long major = 0, minor = 0, patch = 0;
  std::vector<std::string> pre;  // "beta", "1"
};

inline bool Digits(const std::string& s) {
  if (s.empty()) return false;
  for (char c : s)
    if (c < '0' || c > '9') return false;
  return true;
}

inline bool Alnum(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

inline Version ParseVersion(std::string s) {
  Version v;
  if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.erase(0, 1);
  size_t plus = s.find('+');
  if (plus != std::string::npos) s.resize(plus);
  size_t dash = s.find('-');
  std::string core = s.substr(0, dash);
  long* parts[3] = {&v.major, &v.minor, &v.patch};
  size_t from = 0;
  for (int i = 0; i < 3; ++i) {
    size_t dot = i < 2 ? core.find('.', from) : core.size();
    if (dot == std::string::npos) return v;
    std::string n = core.substr(from, dot - from);
    if (!Digits(n) || n.size() > 9) return v;
    for (char c : n) *parts[i] = *parts[i] * 10 + (c - '0');
    from = dot + 1;
  }
  if (dash != std::string::npos) {
    std::string pre = s.substr(dash + 1);
    size_t at = 0;
    while (true) {
      size_t dot = pre.find('.', at);
      std::string id = pre.substr(at, dot == std::string::npos ? std::string::npos : dot - at);
      if (id.empty()) return v;
      for (char c : id)  // SemVer identifiers: [0-9A-Za-z-]
        if (!Alnum(c) && c != '-') return v;
      v.pre.push_back(id);
      if (dot == std::string::npos) break;
      at = dot + 1;
    }
  }
  v.ok = true;
  return v;
}

// Semantic Versioning 2.0.0 precedence: <0, 0, >0.
inline int Compare(const Version& a, const Version& b) {
  if (a.major != b.major) return a.major < b.major ? -1 : 1;
  if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
  if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
  if (a.pre.empty() || b.pre.empty()) return a.pre.empty() == b.pre.empty() ? 0 : a.pre.empty() ? 1 : -1;
  for (size_t i = 0; i < a.pre.size() && i < b.pre.size(); ++i) {
    const std::string &x = a.pre[i], &y = b.pre[i];
    bool nx = Digits(x), ny = Digits(y);
    if (nx && ny) {
      if (x.size() != y.size()) return x.size() < y.size() ? -1 : 1;  // no leading zeros in SemVer
      if (x != y) return x < y ? -1 : 1;
    } else if (nx != ny) {
      return nx ? -1 : 1;  // numbers sort before words
    } else if (x != y) {
      return x < y ? -1 : 1;
    }
  }
  return a.pre.size() == b.pre.size() ? 0 : a.pre.size() < b.pre.size() ? -1 : 1;
}

struct Release {
  std::string tag;
  bool draft = false, prerelease = false;
};

// The releases in GitHub's "list releases" answer: tag_name, draft and
// prerelease of each object of the top-level array; nested values are skipped.
class ReleaseList {
 public:
  explicit ReleaseList(const std::string& json) : j_(json) {}
  ReleaseList(std::string&&) = delete;  // keeps a reference: the text must outlive it

  bool Parse(std::vector<Release>* out) {
    Space();
    if (!Take('[')) return false;
    Space();
    if (Take(']')) return true;
    while (true) {
      Release r;
      if (!Object(&r)) return false;
      out->push_back(r);
      Space();
      if (Take(']')) return true;
      if (!Take(',')) return false;
      Space();
    }
  }

 private:
  bool Object(Release* r) {
    if (!Take('{')) return false;
    Space();
    if (Take('}')) return true;
    while (true) {
      std::string key, text;
      if (!String(&key)) return false;
      Space();
      if (!Take(':')) return false;
      Space();
      if (Peek() == '"') {
        if (!String(&text)) return false;
        if (key == "tag_name") r->tag = text;
      } else if (Peek() == 't' || Peek() == 'f') {
        bool b = Word("true");
        if (!b && !Word("false")) return false;
        if (key == "draft") r->draft = b;
        if (key == "prerelease") r->prerelease = b;
      } else if (!Skip(0)) {
        return false;
      }
      Space();
      if (Take('}')) return true;
      if (!Take(',')) return false;
      Space();
    }
  }

  // Any value (objects and arrays nested at most 64 deep).
  bool Skip(int depth) {
    if (depth > 64) return false;
    char c = Peek();
    if (c == '"') return String(nullptr);
    if (c == '{' || c == '[') {
      char close = c == '{' ? '}' : ']';
      ++i_;
      Space();
      if (Take(close)) return true;
      while (true) {
        if (c == '{') {
          if (!String(nullptr)) return false;
          Space();
          if (!Take(':')) return false;
          Space();
        }
        if (!Skip(depth + 1)) return false;
        Space();
        if (Take(close)) return true;
        if (!Take(',')) return false;
        Space();
      }
    }
    size_t start = i_;  // number, true, false, null
    while (i_ < j_.size() && (Alnum(j_[i_]) || j_[i_] == '-' || j_[i_] == '+' || j_[i_] == '.'))
      ++i_;
    return i_ > start;
  }

  bool String(std::string* out) {
    if (!Take('"')) return false;
    while (i_ < j_.size()) {
      char c = j_[i_++];
      if (c == '"') return true;
      if (c == '\\') {
        if (i_ >= j_.size()) return false;
        char e = j_[i_++];
        if (e == 'u') {  // tags are ASCII: keep a placeholder for anything else
          if (i_ + 4 > j_.size()) return false;
          i_ += 4;
          c = '?';
        } else {
          c = e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e == 'b' ? '\b' : e == 'f' ? '\f' : e;
        }
      }
      if (out) out->push_back(c);
    }
    return false;
  }

  bool Word(const char* w) {
    size_t n = std::char_traits<char>::length(w);
    if (j_.compare(i_, n, w) != 0) return false;
    i_ += n;
    return true;
  }
  char Peek() const { return i_ < j_.size() ? j_[i_] : '\0'; }
  bool Take(char c) {
    if (Peek() != c) return false;
    ++i_;
    return true;
  }
  void Space() {
    while (i_ < j_.size() && (j_[i_] == ' ' || j_[i_] == '\t' || j_[i_] == '\r' || j_[i_] == '\n')) ++i_;
  }

  const std::string& j_;
  size_t i_ = 0;
};

inline bool ParseReleases(const std::string& json, std::vector<Release>* out) {
  return ReleaseList(json).Parse(out);
}

// The newest release that is an update for a build of major version `major`
// whose newest release tag in its history is `base` ("" when it has none: every
// release of this major version is newer). Other major versions are other
// lines (v1 = the general version, v2 = YouTube) and never offered. Pre-releases
// are offered unless the build is a final release. "" when there is none.
inline std::string Pick(const std::vector<Release>& releases, long major, const std::string& base, bool finalBuild) {
  Version own = ParseVersion(base);
  const Release* best = nullptr;
  Version bestV;
  for (const Release& r : releases) {
    if (r.draft) continue;
    Version v = ParseVersion(r.tag);
    if (!v.ok || v.major != major) continue;
    if (finalBuild && (r.prerelease || !v.pre.empty())) continue;
    if (own.ok && Compare(v, own) <= 0) continue;
    if (!best || Compare(v, bestV) > 0) {
      best = &r;
      bestV = v;
    }
  }
  return best ? best->tag : std::string();
}

}  // namespace update
