// Japanese input in VR: romaji typed on SteamVR's keyboard (it has no Japanese
// input) as hiragana, the reading the system's Japanese IME converts (vr.cpp).
// The Microsoft IME's romaji rules, the common part. Header-only, without
// Windows, so tests/kana/test.cpp checks it anywhere:
//   g++ -std=c++17 -Wall -Wextra -o kana-test tests/kana/test.cpp && ./kana-test
#pragma once

#include <cwchar>
#include <string>

namespace kana {

struct Rule {
  const wchar_t* romaji;
  const wchar_t* kana;
};

// Longest first is not needed: FromRomaji tries 4, 3, 2 then 1 letters.
const Rule kRules[] = {
    {L"a", L"あ"}, {L"i", L"い"}, {L"u", L"う"}, {L"e", L"え"}, {L"o", L"お"},
    {L"ka", L"か"}, {L"ki", L"き"}, {L"ku", L"く"}, {L"ke", L"け"}, {L"ko", L"こ"},
    {L"kya", L"きゃ"}, {L"kyi", L"きぃ"}, {L"kyu", L"きゅ"}, {L"kye", L"きぇ"}, {L"kyo", L"きょ"},
    {L"ca", L"か"}, {L"ci", L"し"}, {L"cu", L"く"}, {L"ce", L"せ"}, {L"co", L"こ"},
    {L"qa", L"くぁ"}, {L"qi", L"くぃ"}, {L"qu", L"く"}, {L"qe", L"くぇ"}, {L"qo", L"くぉ"},
    {L"sa", L"さ"}, {L"si", L"し"}, {L"su", L"す"}, {L"se", L"せ"}, {L"so", L"そ"},
    {L"sya", L"しゃ"}, {L"syi", L"しぃ"}, {L"syu", L"しゅ"}, {L"sye", L"しぇ"}, {L"syo", L"しょ"},
    {L"sha", L"しゃ"}, {L"shi", L"し"}, {L"shu", L"しゅ"}, {L"she", L"しぇ"}, {L"sho", L"しょ"},
    {L"ta", L"た"}, {L"ti", L"ち"}, {L"tu", L"つ"}, {L"te", L"て"}, {L"to", L"と"},
    {L"tya", L"ちゃ"}, {L"tyi", L"ちぃ"}, {L"tyu", L"ちゅ"}, {L"tye", L"ちぇ"}, {L"tyo", L"ちょ"},
    {L"cha", L"ちゃ"}, {L"chi", L"ち"}, {L"chu", L"ちゅ"}, {L"che", L"ちぇ"}, {L"cho", L"ちょ"},
    {L"cya", L"ちゃ"}, {L"cyi", L"ちぃ"}, {L"cyu", L"ちゅ"}, {L"cye", L"ちぇ"}, {L"cyo", L"ちょ"},
    {L"tsa", L"つぁ"}, {L"tsi", L"つぃ"}, {L"tsu", L"つ"}, {L"tse", L"つぇ"}, {L"tso", L"つぉ"},
    {L"tha", L"てゃ"}, {L"thi", L"てぃ"}, {L"thu", L"てゅ"}, {L"the", L"てぇ"}, {L"tho", L"てょ"},
    {L"twu", L"とぅ"},
    {L"na", L"な"}, {L"ni", L"に"}, {L"nu", L"ぬ"}, {L"ne", L"ね"}, {L"no", L"の"},
    {L"nya", L"にゃ"}, {L"nyi", L"にぃ"}, {L"nyu", L"にゅ"}, {L"nye", L"にぇ"}, {L"nyo", L"にょ"},
    {L"ha", L"は"}, {L"hi", L"ひ"}, {L"hu", L"ふ"}, {L"he", L"へ"}, {L"ho", L"ほ"},
    {L"hya", L"ひゃ"}, {L"hyi", L"ひぃ"}, {L"hyu", L"ひゅ"}, {L"hye", L"ひぇ"}, {L"hyo", L"ひょ"},
    {L"fa", L"ふぁ"}, {L"fi", L"ふぃ"}, {L"fu", L"ふ"}, {L"fe", L"ふぇ"}, {L"fo", L"ふぉ"},
    {L"fya", L"ふゃ"}, {L"fyu", L"ふゅ"}, {L"fyo", L"ふょ"},
    {L"ma", L"ま"}, {L"mi", L"み"}, {L"mu", L"む"}, {L"me", L"め"}, {L"mo", L"も"},
    {L"mya", L"みゃ"}, {L"myi", L"みぃ"}, {L"myu", L"みゅ"}, {L"mye", L"みぇ"}, {L"myo", L"みょ"},
    {L"ya", L"や"}, {L"yi", L"い"}, {L"yu", L"ゆ"}, {L"ye", L"いぇ"}, {L"yo", L"よ"},
    {L"ra", L"ら"}, {L"ri", L"り"}, {L"ru", L"る"}, {L"re", L"れ"}, {L"ro", L"ろ"},
    {L"rya", L"りゃ"}, {L"ryi", L"りぃ"}, {L"ryu", L"りゅ"}, {L"rye", L"りぇ"}, {L"ryo", L"りょ"},
    {L"wa", L"わ"}, {L"wi", L"うぃ"}, {L"wu", L"う"}, {L"we", L"うぇ"}, {L"wo", L"を"},
    {L"wha", L"うぁ"}, {L"whi", L"うぃ"}, {L"whu", L"う"}, {L"whe", L"うぇ"}, {L"who", L"うぉ"},
    {L"ga", L"が"}, {L"gi", L"ぎ"}, {L"gu", L"ぐ"}, {L"ge", L"げ"}, {L"go", L"ご"},
    {L"gya", L"ぎゃ"}, {L"gyi", L"ぎぃ"}, {L"gyu", L"ぎゅ"}, {L"gye", L"ぎぇ"}, {L"gyo", L"ぎょ"},
    {L"za", L"ざ"}, {L"zi", L"じ"}, {L"zu", L"ず"}, {L"ze", L"ぜ"}, {L"zo", L"ぞ"},
    {L"zya", L"じゃ"}, {L"zyi", L"じぃ"}, {L"zyu", L"じゅ"}, {L"zye", L"じぇ"}, {L"zyo", L"じょ"},
    {L"ja", L"じゃ"}, {L"ji", L"じ"}, {L"ju", L"じゅ"}, {L"je", L"じぇ"}, {L"jo", L"じょ"},
    {L"jya", L"じゃ"}, {L"jyi", L"じぃ"}, {L"jyu", L"じゅ"}, {L"jye", L"じぇ"}, {L"jyo", L"じょ"},
    {L"da", L"だ"}, {L"di", L"ぢ"}, {L"du", L"づ"}, {L"de", L"で"}, {L"do", L"ど"},
    {L"dya", L"ぢゃ"}, {L"dyi", L"ぢぃ"}, {L"dyu", L"ぢゅ"}, {L"dye", L"ぢぇ"}, {L"dyo", L"ぢょ"},
    {L"dha", L"でゃ"}, {L"dhi", L"でぃ"}, {L"dhu", L"でゅ"}, {L"dhe", L"でぇ"}, {L"dho", L"でょ"},
    {L"dwu", L"どぅ"},
    {L"ba", L"ば"}, {L"bi", L"び"}, {L"bu", L"ぶ"}, {L"be", L"べ"}, {L"bo", L"ぼ"},
    {L"bya", L"びゃ"}, {L"byi", L"びぃ"}, {L"byu", L"びゅ"}, {L"bye", L"びぇ"}, {L"byo", L"びょ"},
    {L"pa", L"ぱ"}, {L"pi", L"ぴ"}, {L"pu", L"ぷ"}, {L"pe", L"ぺ"}, {L"po", L"ぽ"},
    {L"pya", L"ぴゃ"}, {L"pyi", L"ぴぃ"}, {L"pyu", L"ぴゅ"}, {L"pye", L"ぴぇ"}, {L"pyo", L"ぴょ"},
    {L"va", L"ゔぁ"}, {L"vi", L"ゔぃ"}, {L"vu", L"ゔ"}, {L"ve", L"ゔぇ"}, {L"vo", L"ゔぉ"},
    {L"xa", L"ぁ"}, {L"xi", L"ぃ"}, {L"xu", L"ぅ"}, {L"xe", L"ぇ"}, {L"xo", L"ぉ"},
    {L"la", L"ぁ"}, {L"li", L"ぃ"}, {L"lu", L"ぅ"}, {L"le", L"ぇ"}, {L"lo", L"ぉ"},
    {L"xya", L"ゃ"}, {L"xyu", L"ゅ"}, {L"xyo", L"ょ"}, {L"lya", L"ゃ"}, {L"lyu", L"ゅ"}, {L"lyo", L"ょ"},
    {L"xtu", L"っ"}, {L"ltu", L"っ"}, {L"xtsu", L"っ"}, {L"ltsu", L"っ"}, {L"xwa", L"ゎ"}, {L"lwa", L"ゎ"},
    {L"xn", L"ん"}, {L"n'", L"ん"}, {L"-", L"ー"},
};

inline bool IsVowel(wchar_t c) { return c == L'a' || c == L'i' || c == L'u' || c == L'e' || c == L'o'; }
inline bool IsLower(wchar_t c) { return c >= L'a' && c <= L'z'; }
inline bool IsHiragana(wchar_t c) { return (c >= 0x3041 && c <= 0x3096) || c == 0x30FC; }  // with ー

// One word (no spaces) as hiragana. False if it is not all romaji: a letter
// left over ("hip"), an uppercase letter, a symbol (a URL, a name, English).
inline bool WordFromRomaji(const std::wstring& w, std::wstring* out) {
  std::wstring r;
  size_t i = 0;
  while (i < w.size()) {
    wchar_t c = w[i];
    if (c >= L'0' && c <= L'9') {  // digits as they are (fullwidth is the IME's choice)
      r += c;
      ++i;
      continue;
    }
    if (c == L'n') {
      wchar_t d = i + 1 < w.size() ? w[i + 1] : 0;
      // "nn": ん; but "nn" + a vowel or y (konnichiha, onna) is ん then a syllable with n.
      if (d == L'n') {
        wchar_t e = i + 2 < w.size() ? w[i + 2] : 0;
        r += L"ん";
        i += (IsVowel(e) || e == L'y') ? 1 : 2;
        continue;
      }
      if (!d || (IsLower(d) && !IsVowel(d) && d != L'y') || (d >= L'0' && d <= L'9') || d == L'-') {
        r += L"ん";  // before a consonant, at the end
        ++i;
        continue;
      }
    }
    // A doubled consonant (not n), or "tch": っ, then the syllable.
    if (IsLower(c) && !IsVowel(c) && c != L'n' && i + 1 < w.size() &&
        (w[i + 1] == c || (c == L't' && w[i + 1] == L'c' && i + 2 < w.size() && w[i + 2] == L'h'))) {
      r += L"っ";
      ++i;
      continue;
    }
    bool found = false;
    for (size_t len = 4; len >= 1 && !found; --len) {
      if (i + len > w.size()) continue;
      for (const Rule& rule : kRules)
        if (std::wcslen(rule.romaji) == len && w.compare(i, len, rule.romaji) == 0) {
          r += rule.kana;
          i += len;
          found = true;
          break;
        }
    }
    if (!found) return false;
  }
  *out = r;
  return true;
}

// The readings to convert, one per word (the words as typed, split at spaces):
// hiragana as typed, or romaji made hiragana. False when the text is neither
// (then it goes in as typed).
inline bool Readings(const std::wstring& text, std::wstring* joined) {
  std::wstring r, word;
  bool any = false;
  auto flush = [&]() {
    if (word.empty()) return true;
    bool hira = true;
    for (wchar_t c : word) hira = hira && (IsHiragana(c) || (c >= L'0' && c <= L'9'));
    std::wstring k;
    if (hira) k = word;
    else if (!WordFromRomaji(word, &k)) return false;
    for (wchar_t c : k) any = any || IsHiragana(c);
    r += k;
    word.clear();
    return true;
  };
  for (wchar_t c : text) {
    if (c == L' ' || c == 0x3000) {
      if (!flush()) return false;
      if (!r.empty() && r.back() != L' ') r += L' ';
    } else {
      word += c;
    }
  }
  if (!flush()) return false;
  while (!r.empty() && r.back() == L' ') r.pop_back();
  if (!any) return false;  // digits alone
  *joined = r;
  return true;
}

inline std::wstring ToKatakana(const std::wstring& s) {
  std::wstring r = s;
  for (wchar_t& c : r)
    if (c >= 0x3041 && c <= 0x3096) c = (wchar_t)(c + 0x60);
  return r;
}

}  // namespace kana
