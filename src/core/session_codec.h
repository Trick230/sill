// Text format of the saved session: a version line, then one line per tab.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/tab_model.h"

namespace sill {

struct Session {
  std::vector<Tab> tabs;  // ids are assigned by TabModel
  size_t active = 0;
};

std::string EncodeSession(const std::vector<Tab>& tabs, size_t active);

// Empty when the data is not a session this version understands.
std::optional<Session> DecodeSession(std::string_view data);

}  // namespace sill
