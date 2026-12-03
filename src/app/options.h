// Command line.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sill {

struct Options {
  std::wstring data_dir;                     // --data-dir=PATH
  std::optional<uint64_t> budget_mb;         // --budget-mb=N
  std::optional<uint64_t> suspend_after_ms;  // --suspend-after-ms=N
  bool blocking = true;                      // --no-blocking
  std::vector<std::wstring> filter_lists;    // --filter-list=URL, instead of the built-in ones
  std::vector<std::wstring> trusted_lists;   // --trusted-filter-list=URL, one of them, trusted
  bool install = false;                      // --install, and nothing else
  unsigned long finish_update = 0;           // --finish-update=PROCESS, and nothing else
  bool uninstall = false;                    // --uninstall
  bool test_hooks = false;                   // --test-hooks
  std::wstring update_url;                   // --update-url=URL, only with it
  std::wstring update_key;                   // --update-key=FILE, the same
  std::wstring url;                          // first argument that is not an option
};

Options ParseCommandLine();

}  // namespace sill
