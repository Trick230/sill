#include "app/single_instance.h"

#include <cstdint>
#include <cwctype>

#include "ui/main_window.h"

namespace sill {
namespace {

constexpr UINT kForwardTimeoutMs = 3'000;

struct Search {
  const std::wstring& key;
  HWND found = nullptr;
};

uint64_t HashPath(const std::wstring& path) {
  uint64_t hash = 14695981039346656037ull;  // FNV-1a
  for (const wchar_t c : path) {
    hash ^= static_cast<uint64_t>(std::towlower(c));
    hash *= 1099511628211ull;
  }
  return hash;
}

}  // namespace

SingleInstance::SingleInstance(const std::wstring& data_dir)
    : key_(L"Sill-" + std::to_wstring(HashPath(data_dir))) {}

bool SingleInstance::Acquire() {
  mutex_ = UniqueHandle(CreateMutexW(nullptr, TRUE, (L"Local\\" + key_).c_str()));
  return mutex_ && GetLastError() != ERROR_ALREADY_EXISTS;
}

void SingleInstance::Mark(HWND hwnd) const {
  SetPropW(hwnd, key_.c_str(), reinterpret_cast<HANDLE>(static_cast<INT_PTR>(1)));
}

void SingleInstance::Unmark(HWND hwnd) const { RemovePropW(hwnd, key_.c_str()); }

void SingleInstance::ForwardToOwner(const std::wstring& url) const {
  Search search{key_};
  EnumWindows(FindOwner, reinterpret_cast<LPARAM>(&search));
  if (!search.found) return;
  DWORD owner = 0;
  GetWindowThreadProcessId(search.found, &owner);
  AllowSetForegroundWindow(owner);
  COPYDATASTRUCT data{};
  data.cbData = static_cast<DWORD>(url.size() * sizeof(wchar_t));
  data.lpData = const_cast<wchar_t*>(url.data());
  SendMessageTimeoutW(search.found, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data),
                      SMTO_ABORTIFHUNG, kForwardTimeoutMs, nullptr);
}

BOOL CALLBACK SingleInstance::FindOwner(HWND hwnd, LPARAM lparam) {
  auto& search = *reinterpret_cast<Search*>(lparam);
  wchar_t name[32];
  if (!GetClassNameW(hwnd, name, ARRAYSIZE(name)) || lstrcmpW(name, kMainWindowClass) != 0 ||
      !GetPropW(hwnd, search.key.c_str())) {
    return TRUE;
  }
  search.found = hwnd;
  return FALSE;
}

}  // namespace sill
