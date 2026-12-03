#include "app/options.h"

#include <windows.h>

#include <shellapi.h>

#include <cwchar>
#include <string_view>

#include "core/url_input.h"
#include "platform/file.h"

namespace sill {

Options ParseCommandLine() {
  constexpr std::wstring_view kDataDir = L"--data-dir=";
  constexpr std::wstring_view kBudget = L"--budget-mb=";
  constexpr std::wstring_view kSuspendAfter = L"--suspend-after-ms=";
  constexpr std::wstring_view kFilterList = L"--filter-list=";
  constexpr std::wstring_view kFinishUpdate = L"--finish-update=";
  constexpr std::wstring_view kUpdateUrl = L"--update-url=";
  constexpr std::wstring_view kUpdateKey = L"--update-key=";
  constexpr std::wstring_view kTrustedList = L"--trusted-filter-list=";
  Options options;
  int count = 0;
  wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count);
  for (int i = 1; arguments && i < count; ++i) {
    const std::wstring_view argument = arguments[i];
    if (argument == L"--url") {
      // From another program: an address and nothing else, whatever comes with it.
      if (i + 1 < count && i == 1) {
        options.url = arguments[2];
        if (!IsWebUrl(options.url)) options.url.clear();
      }
      break;
    }
    if (argument.starts_with(kDataDir)) {
      options.data_dir = argument.substr(kDataDir.size());
    } else if (argument.starts_with(kBudget)) {
      options.budget_mb = std::wcstoull(argument.data() + kBudget.size(), nullptr, 10);
    } else if (argument.starts_with(kSuspendAfter)) {
      options.suspend_after_ms = std::wcstoull(argument.data() + kSuspendAfter.size(), nullptr, 10);
    } else if (argument.starts_with(kFilterList)) {
      options.filter_lists.emplace_back(argument.substr(kFilterList.size()));
    } else if (argument.starts_with(kTrustedList)) {
      options.filter_lists.emplace_back(argument.substr(kTrustedList.size()));
      options.trusted_lists.emplace_back(argument.substr(kTrustedList.size()));
    } else if (argument.starts_with(kFinishUpdate)) {
      options.finish_update = std::wcstoul(argument.data() + kFinishUpdate.size(), nullptr, 10);
    } else if (argument.starts_with(kUpdateUrl)) {
      options.update_url = argument.substr(kUpdateUrl.size());
    } else if (argument.starts_with(kUpdateKey)) {
      options.update_key = argument.substr(kUpdateKey.size());
    } else if (argument == L"--no-blocking") {
      options.blocking = false;
    } else if (argument == L"--install") {
      options.install = true;
    } else if (argument == L"--uninstall") {
      options.uninstall = true;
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
