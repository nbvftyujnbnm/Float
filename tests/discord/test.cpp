// Which pages stay in the Discord window (src/discord.h).
//   g++ -std=c++17 -Wall -Wextra -Werror -o discord-test tests/discord/test.cpp && ./discord-test
#include <cstdio>

#include "../../src/discord.h"

static int failed = 0, passed = 0;

static void Check(bool ok, const char* what) {
  if (ok) {
    ++passed;
  } else {
    ++failed;
    std::printf("FAIL: %s\n", what);
  }
}

int main() {
  using discord::HostOf;
  using discord::IsDiscordPage;

  Check(HostOf(L"https://discord.com/channels/@me") == L"discord.com", "host of the app");
  Check(HostOf(L"HTTPS://Discord.COM/login") == L"discord.com", "host: case");
  Check(HostOf(L"https://user:pw@discord.com:443/x") == L"discord.com", "host: user info and port");
  Check(HostOf(L"https://discord.com./x") == L"discord.com", "host: trailing dot");
  Check(HostOf(L"https://discord.com") == L"discord.com", "host: no path");
  Check(HostOf(L"https://discord.com?x=1") == L"discord.com", "host: query right after");
  Check(HostOf(L"about:blank").empty(), "host: not http(s)");
  Check(HostOf(L"javascript:alert(1)").empty(), "host: script");
  Check(HostOf(L"https://evil.example\\@discord.com/").find(L"discord") == std::wstring::npos,
        "host: backslash ends the host (as the browser reads it)");

  Check(IsDiscordPage(L"https://discord.com/channels/@me"), "the app");
  Check(IsDiscordPage(L"https://discord.com/login?redirect_to=%2Fchannels%2F%40me"), "login");
  Check(IsDiscordPage(L"https://ptb.discord.com/app"), "PTB");
  Check(IsDiscordPage(L"https://canary.discord.com/app"), "Canary");
  Check(IsDiscordPage(L"https://discord.gg/abc"), "invite");
  Check(IsDiscordPage(L"https://discordapp.com/channels/@me"), "old domain");
  Check(IsDiscordPage(L"http://discord.com/app"), "http (upgraded by the site)");

  Check(!IsDiscordPage(L"https://www.youtube.com/watch?v=aqz-KE-bpKQ"), "a video link");
  Check(!IsDiscordPage(L"https://cdn.discordapp.com/attachments/1/2/a.png"), "an attachment");
  Check(!IsDiscordPage(L"https://media.discordapp.net/attachments/1/2/a.png"), "a media proxy link");
  Check(!IsDiscordPage(L"https://support.discord.com/hc"), "help pages");
  Check(!IsDiscordPage(L"https://discord.com.evil.example/login"), "a look-alike host");
  Check(!IsDiscordPage(L"https://evildiscord.com/login"), "a look-alike name");
  Check(!IsDiscordPage(L"https://evil.example/?u=https://discord.com/"), "Discord in the query");
  Check(!IsDiscordPage(L"https://discord.com@evil.example/"), "Discord as user info");
  Check(!IsDiscordPage(L"about:blank"), "about:blank");
  Check(!IsDiscordPage(L"data:text/html,discord.com"), "data URL");

  std::printf("%d passed, %d failed\n", passed, failed);
  return failed ? 1 : 0;
}
