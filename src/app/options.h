// Command line.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace sill {

struct Options {
  std::wstring data_dir;              // --data-dir=PATH
  std::optional<uint64_t> budget_mb;  // --budget-mb=N
  bool test_hooks = false;            // --test-hooks
  std::wstring url;                   // first argument that is not an option
};

Options ParseCommandLine();

}  // namespace sill
