// Checks src/update_rules.h: which GitHub release is offered as an update.
//   g++ -std=c++17 -Wall -Wextra -o update-test tests/update/test.cpp && ./update-test
#include <cstdio>

#include "../../src/update_rules.h"

static int failures = 0;

static void Expect(bool ok, const char* what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) ++failures;
}

static int Cmp(const char* a, const char* b) {
  return update::Compare(update::ParseVersion(a), update::ParseVersion(b));
}

// Shaped like GitHub's answer: nested objects with their own "tag_name"-like keys
// and "html_url"s, escapes, numbers, nulls and the release fields in any order.
static const char kReleases[] = R"([
  {
    "url": "https://api.github.com/repos/o/r/releases/3",
    "author": {"login": "x", "id": 1, "site_admin": false, "tag_name": "v9.9.9"},
    "tag_name": "v2.0.0-beta.2",
    "draft": false,
    "prerelease": true,
    "assets": [{"name": "Float-2.0.0-beta.2-win-x64.zip", "size": 123456, "uploader": {"login": "y"}}],
    "body": "\"quoted\" \\ あ [not] {json}",
    "mentions_count": null
  },
  {"tag_name": "v2.0.0-beta.10", "prerelease": true, "draft": true, "assets": []},
  {"prerelease": true, "tag_name": "v2.0.0-beta.1", "draft": false, "reactions": {"+1": 2, "total_count": 2}},
  {"tag_name": "v1.0.1", "draft": false, "prerelease": false},
  {"tag_name": "v1.0.0-beta.1", "draft": false, "prerelease": true},
  {"tag_name": "nightly", "draft": false, "prerelease": true},
  {"tag_name": "v2.1.0-rc.1", "draft": false, "prerelease": false, "score": -1.5e3}
])";

int main() {
  // Precedence (semver.org, section 11)
  Expect(Cmp("1.0.0-alpha", "1.0.0-alpha.1") < 0, "alpha < alpha.1");
  Expect(Cmp("1.0.0-alpha.1", "1.0.0-alpha.beta") < 0, "alpha.1 < alpha.beta");
  Expect(Cmp("1.0.0-beta.2", "1.0.0-beta.11") < 0, "beta.2 < beta.11 (numeric)");
  Expect(Cmp("1.0.0-rc.1", "1.0.0") < 0, "rc.1 < final");
  Expect(Cmp("v2.0.0", "2.0.0+build.5") == 0, "leading v and build metadata ignored");
  Expect(Cmp("1.10.0", "1.9.9") > 0, "1.10.0 > 1.9.9");
  Expect(!update::ParseVersion("nightly").ok && !update::ParseVersion("v2.0").ok &&
             !update::ParseVersion("v2.0.0-").ok && !update::ParseVersion("v2.0.0-beta..1").ok &&
             !update::ParseVersion("v2.0.0-x\");alert(1)").ok,
         "not versions");

  std::vector<update::Release> list;
  Expect(update::ParseReleases(kReleases, &list) && list.size() == 7, "parse GitHub's list (7 releases)");
  Expect(list.size() == 7 && list[0].tag == "v2.0.0-beta.2" && list[0].prerelease && !list[0].draft,
         "top-level tag_name, not the nested one");
  Expect(list.size() == 7 && list[1].draft && list[2].tag == "v2.0.0-beta.1", "fields in any order");

  using update::Pick;
  Expect(Pick(list, 2, "v2.0.0-beta.1", false) == "v2.1.0-rc.1", "dev build after beta.1 -> newest v2");
  Expect(Pick(list, 2, "v2.1.0-rc.1", false).empty(), "already the newest -> none");
  Expect(Pick(list, 2, "", false) == "v2.1.0-rc.1", "no v2 tag in the build's history -> newest v2");
  Expect(Pick(list, 1, "v1.0.0-beta.1", false) == "v1.0.1", "general version (v1) stays on v1");
  Expect(Pick(list, 1, "v1.0.1", true).empty(), "final v1.0.1 -> none");
  Expect(Pick(list, 2, "v2.0.0", true).empty(), "final build: pre-releases are not offered");
  Expect(Pick(list, 3, "", false).empty(), "no release of this major version");

  std::vector<update::Release> broken;
  Expect(!update::ParseReleases(R"([{"tag_name": "v2.0.0", "draft": fals}])", &broken), "malformed JSON is rejected");
  Expect(!update::ParseReleases(R"({"message": "API rate limit exceeded"})", &broken), "an error object is not a list");
  Expect(!update::ParseReleases(R"([{"tag_name": "v2.0.0")", &broken), "cut-off answer is rejected");
  Expect(update::ParseReleases(" [ ] ", &broken) && broken.empty(), "no releases");

  std::printf(failures ? "%d failure(s)\n" : "all passed\n", failures);
  return failures ? 1 : 0;
}
