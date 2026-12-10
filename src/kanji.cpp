// Japanese input in VR: see kanji.h.
#include "kanji.h"

#if defined(FLOAT_VR) && defined(_MSC_VER) && __has_include(<windows.data.text.h>)

#include <windows.h>
#include <roapi.h>
#include <winstring.h>
#include <windows.data.text.h>

namespace kanji {
namespace {

namespace wdt = ABI::Windows::Data::Text;

// combase.dll's functions, looked up when first used (as vr.cpp does).
template <class F>
F Combase(const char* name) {
  HMODULE m = GetModuleHandleW(L"combase.dll");
  if (!m) m = LoadLibraryExW(L"combase.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  return m ? reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m, name))) : nullptr;
}

struct Str {  // an HSTRING of our own
  HSTRING h = nullptr;
  explicit Str(const std::wstring& s) {
    auto create = Combase<HRESULT(WINAPI*)(PCWSTR, UINT32, HSTRING*)>("WindowsCreateString");
    if (create) create(s.c_str(), (UINT32)s.size(), &h);
  }
  ~Str() { Delete(h); }
  static void Delete(HSTRING s) {
    auto del = Combase<HRESULT(WINAPI*)(HSTRING)>("WindowsDeleteString");
    if (s && del) del(s);
  }
};

std::wstring Text(HSTRING h) {
  auto raw = Combase<PCWSTR(WINAPI*)(HSTRING, UINT32*)>("WindowsGetStringRawBuffer");
  UINT32 n = 0;
  PCWSTR p = h && raw ? raw(h, &n) : nullptr;
  return p ? std::wstring(p, n) : std::wstring();
}

// The types of the asynchronous answer, as the SDK's header names them.
template <class M>
struct OutOf;
template <class C, class A, class B, class R>
struct OutOf<HRESULT (STDMETHODCALLTYPE C::*)(A, B, R**)> {
  using type = R;
};
template <class C, class R>
struct OutOf<HRESULT (STDMETHODCALLTYPE C::*)(R**)> {
  using type = R;
};
template <class C, class R>
struct OutOf<HRESULT (STDMETHODCALLTYPE C::*)(R*)> {
  using type = R;
};
using Op = OutOf<decltype(&wdt::ITextConversionGenerator::GetCandidatesWithMaxCountAsync)>::type;
using List = OutOf<decltype(&Op::GetResults)>::type;
using Status_ = OutOf<decltype(&ABI::Windows::Foundation::IAsyncInfo::get_Status)>::type;

wdt::ITextConversionGenerator* gen = nullptr;
int state = 0;  // 0 not asked yet, 1 there, -1 not
std::wstring status = L"not asked";
Op* op = nullptr;

wchar_t* HexHr(HRESULT hr, wchar_t (&b)[16]) {
  wsprintfW(b, L"0x%08lX", (unsigned long)hr);
  return b;
}

}  // namespace

bool Available() {
  if (state) return state > 0;
  state = -1;
  auto getFactory = Combase<HRESULT(WINAPI*)(HSTRING, REFIID, void**)>("RoGetActivationFactory");
  wdt::ITextConversionGeneratorFactory* factory = nullptr;
  HRESULT hr = E_NOTIMPL;
  if (getFactory) {
    Str cls(L"Windows.Data.Text.TextConversionGenerator");
    hr = getFactory(cls.h, __uuidof(wdt::ITextConversionGeneratorFactory), reinterpret_cast<void**>(&factory));
  }
  if (SUCCEEDED(hr) && factory) {
    Str ja(L"ja");
    hr = factory->Create(ja.h, &gen);
    factory->Release();
  }
  wchar_t b[16];
  if (FAILED(hr) || !gen) {
    status = std::wstring(L"no converter ") + HexHr(hr, b);
    return false;
  }
  boolean missing = false;
  HSTRING lang = nullptr;
  gen->get_LanguageAvailableButNotInstalled(&missing);
  gen->get_ResolvedLanguage(&lang);
  std::wstring resolved = Text(lang);
  Str::Delete(lang);
  status = L"language '" + resolved + L"'" + (missing ? L", not installed" : L"");
  if (missing || resolved.empty() || resolved == L"und") {
    gen->Release();
    gen = nullptr;
    return false;
  }
  state = 1;
  return true;
}

bool Start(const std::wstring& reading, unsigned max) {
  Cancel();
  if (reading.empty() || !Available()) return false;
  Str in(reading);
  HRESULT hr = gen->GetCandidatesWithMaxCountAsync(in.h, max, &op);
  if (FAILED(hr) || !op) {
    wchar_t b[16];
    status = std::wstring(L"asked, refused ") + HexHr(hr, b);
    op = nullptr;
    return false;
  }
  return true;
}

bool Poll(std::vector<std::wstring>* out) {
  out->clear();
  if (!op) return true;
  ABI::Windows::Foundation::IAsyncInfo* info = nullptr;
  int st = 3;  // 0 started, 1 completed, 2 canceled, 3 error
  if (SUCCEEDED(op->QueryInterface(__uuidof(ABI::Windows::Foundation::IAsyncInfo), reinterpret_cast<void**>(&info)))) {
    Status_ s{};
    info->get_Status(&s);
    st = (int)s;
    info->Release();
  }
  if (st == 0) return false;
  if (st == 1) {
    List* list = nullptr;
    if (SUCCEEDED(op->GetResults(&list)) && list) {
      unsigned n = 0;
      list->get_Size(&n);
      for (unsigned i = 0; i < n; ++i) {
        HSTRING s = nullptr;
        if (SUCCEEDED(list->GetAt(i, &s))) out->push_back(Text(s));
        Str::Delete(s);
      }
      list->Release();
    }
  }
  op->Release();
  op = nullptr;
  return true;
}

void Cancel() {
  if (!op) return;
  ABI::Windows::Foundation::IAsyncInfo* info = nullptr;
  if (SUCCEEDED(op->QueryInterface(__uuidof(ABI::Windows::Foundation::IAsyncInfo), reinterpret_cast<void**>(&info)))) {
    info->Cancel();
    info->Release();
  }
  op->Release();
  op = nullptr;
}

std::wstring Status() { return status; }

}  // namespace kanji

#else  // no Japanese IME to ask in this build (MinGW has no windows.data.text.h)

namespace kanji {
bool Available() { return false; }
bool Start(const std::wstring&, unsigned) { return false; }
bool Poll(std::vector<std::wstring>* out) {
  out->clear();
  return true;
}
void Cancel() {}
std::wstring Status() { return L"not in this build"; }
}  // namespace kanji

#endif
