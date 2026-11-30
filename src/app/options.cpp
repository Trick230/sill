#include "app/options.h"

#include <windows.h>

#include <shellapi.h>

#include <cwchar>
#include <string_view>

#include "platform/file.h"

namespace sill {

Options ParseCommandLine() {
  constexpr std::wstring_view kDataDir = L"--data-dir=";
  constexpr std::wstring_view kBudget = L"--budget-mb=";
  constexpr std::wstring_view kSuspendAfter = L"--suspend-after-ms=";
  constexpr std::wstring_view kFilterList = L"--filter-list=";
  Options options;
  int count = 0;
  wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count);
  for (int i = 1; arguments && i < count; ++i) {
    const std::wstring_view argument = arguments[i];
    if (argument.starts_with(kDataDir)) {
      options.data_dir = argument.substr(kDataDir.size());
    } else if (argument.starts_with(kBudget)) {
      options.budget_mb = std::wcstoull(argument.data() + kBudget.size(), nullptr, 10);
    } else if (argument.starts_with(kSuspendAfter)) {
      options.suspend_after_ms = std::wcstoull(argument.data() + kSuspendAfter.size(), nullptr, 10);
    } else if (argument.starts_with(kFilterList)) {
      options.filter_lists.emplace_back(argument.substr(kFilterList.size()));
    } else if (argument == L"--no-blocking") {
      options.blocking = false;
    } else if (argument == L"--test-hooks") {
      options.test_hooks = true;
    } else if (!argument.starts_with(L"--") && options.url.empty()) {
      options.url = argument;
    }
  }
  LocalFree(arguments);
  if (options.data_dir.empty()) options.data_dir = DefaultDataDir();
  return options;
}

}  // namespace sill
