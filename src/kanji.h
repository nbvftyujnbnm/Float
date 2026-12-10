// Japanese input in VR: kanji for a hiragana reading, from the system's
// Japanese IME (Windows.Data.Text.TextConversionGenerator, kanji.cpp). No
// dictionary of Float's own and nothing sent anywhere. Without a Japanese IME
// (or in a build without the Windows SDK's header) there are no candidates.
#pragma once

#include <string>
#include <vector>

namespace kanji {

bool Available();  // the IME can be asked (asked once; slow the first time)
// Ask for up to max candidates for one reading (no spaces); false if it cannot.
bool Start(const std::wstring& reading, unsigned max);
// True once it has answered: out holds its candidates, best first (maybe none).
bool Poll(std::vector<std::wstring>* out);
void Cancel();
std::wstring Status();  // what the IME said (the self-test)

}  // namespace kanji
