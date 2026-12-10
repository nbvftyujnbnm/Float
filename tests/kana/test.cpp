// Checks src/kana.h: romaji typed on SteamVR's keyboard, as the hiragana reading.
//   g++ -std=c++17 -Wall -Wextra -o kana-test tests/kana/test.cpp && ./kana-test
#include <cstdio>
#include <string>

#include "../../src/kana.h"

static int failures = 0;

static std::string Utf8(const std::wstring& w) {
  std::string s;
  for (wchar_t c : w) {
    unsigned u = (unsigned)c;
    if (u < 0x80) s += (char)u;
    else if (u < 0x800) { s += (char)(0xC0 | (u >> 6)); s += (char)(0x80 | (u & 0x3F)); }
    else { s += (char)(0xE0 | (u >> 12)); s += (char)(0x80 | ((u >> 6) & 0x3F)); s += (char)(0x80 | (u & 0x3F)); }
  }
  return s;
}

static void Reads(const wchar_t* typed, const wchar_t* want) {
  std::wstring got;
  bool ok = kana::Readings(typed, &got);
  bool pass = want ? ok && got == want : !ok;
  std::printf("%s %s -> %s\n", pass ? "ok  " : "FAIL", Utf8(typed).c_str(),
              ok ? Utf8(got).c_str() : "(as typed)");
  if (!pass) ++failures;
}

int main() {
  Reads(L"nekonoshashin", L"ねこのしゃしん");
  Reads(L"nekonosyasin", L"ねこのしゃしん");
  Reads(L"konnichiha", L"こんにちは");  // nn + a vowel: ん, then に
  Reads(L"konnnichiha", L"こんにちは");
  Reads(L"onna", L"おんな");
  Reads(L"kan'i", L"かんい");
  Reads(L"shinbun", L"しんぶん");  // n before a consonant, at the end
  Reads(L"gakkou", L"がっこう");
  Reads(L"matcha", L"まっちゃ");
  Reads(L"ra-men", L"らーめん");
  Reads(L"fan", L"ふぁん");
  Reads(L"wo", L"を");
  Reads(L"xtsu", L"っ");
  Reads(L"kinyou", L"きにょう");  // ny + vowel is a syllable (as in the IME)
  Reads(L"kin'you", L"きんよう");
  Reads(L"toukyou tawa-", L"とうきょう たわー");
  Reads(L"  kyouha  ii tenki ", L"きょうは いい てんき");
  Reads(L"2kai", L"2かい");
  Reads(L"ねこ", L"ねこ");  // hiragana as typed
  Reads(L"ねこ shashin", L"ねこ しゃしん");
  // As typed: not all romaji.
  Reads(L"hip hop", nullptr);
  Reads(L"Tokyo", nullptr);
  Reads(L"youtube.com", nullptr);
  Reads(L"https://example.com", nullptr);
  Reads(L"lofi \"hip\" hop", nullptr);
  Reads(L"2ch", nullptr);
  Reads(L"123", nullptr);
  Reads(L"", nullptr);
  Reads(L"猫", nullptr);

  bool kata = kana::ToKatakana(L"らーめん ゔぁ") == L"ラーメン ヴァ";
  std::printf("%s katakana\n", kata ? "ok  " : "FAIL");
  if (!kata) ++failures;

  std::printf("%s (%d failed)\n", failures ? "FAILED" : "all passed", failures);
  return failures ? 1 : 0;
}
