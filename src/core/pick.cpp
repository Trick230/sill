#include "core/pick.h"

#include <cwchar>

namespace sill {
namespace {

constexpr size_t kMaxOptions = 5'000;
constexpr size_t kMaxText = 300;

std::wstring_view TakeLine(std::wstring_view& rest) {
  const size_t end = rest.find(L'\n');
  const std::wstring_view line = rest.substr(0, end);
  rest.remove_prefix(end == std::wstring_view::npos ? rest.size() : end + 1);
  return line.substr(0, kMaxText);
}

int Number(std::wstring_view text) {
  const long value = std::wcstol(std::wstring(text).c_str(), nullptr, 10);
  constexpr long kMost = 100'000;
  return static_cast<int>(value > kMost ? kMost : value < -kMost ? -kMost : value);
}

std::optional<PickRequest::Kind> KindOf(std::wstring_view name) {
  using Kind = PickRequest::Kind;
  if (name == L"list") return Kind::kList;
  if (name == L"date") return Kind::kDate;
  if (name == L"month") return Kind::kMonth;
  if (name == L"week") return Kind::kWeek;
  if (name == L"time") return Kind::kTime;
  if (name == L"datetime-local") return Kind::kDateTime;
  if (name == L"color") return Kind::kColor;
  if (name == L"login") return Kind::kLogin;
  if (name == L"address") return Kind::kAddress;
  if (name == L"card") return Kind::kCard;
  return std::nullopt;
}

}  // namespace

std::optional<PickRequest> ParsePick(std::wstring_view lines) {
  const auto kind = KindOf(TakeLine(lines));
  if (!kind) return std::nullopt;
  PickRequest request;
  request.kind = *kind;
  request.turn = Number(TakeLine(lines));
  request.x = Number(TakeLine(lines));
  request.y = Number(TakeLine(lines));
  request.width = Number(TakeLine(lines));
  request.height = Number(TakeLine(lines));
  if (request.width <= 0 || request.height <= 0) return std::nullopt;
  if (*kind != PickRequest::Kind::kList) {
    request.value = TakeLine(lines);
    request.min = TakeLine(lines);
    request.max = TakeLine(lines);
    return request;
  }
  request.selected = Number(TakeLine(lines));
  // Each is its place and a letter: "3 ", "3d" for one that cannot be chosen, "g" for a group.
  while (!lines.empty() && request.options.size() < kMaxOptions) {
    const std::wstring_view line = TakeLine(lines);
    const size_t bar = line.find(L'|');
    if (bar == std::wstring_view::npos) continue;
    const std::wstring_view mark = line.substr(0, bar);
    PickOption option;
    option.text = line.substr(bar + 1);
    option.enabled = !mark.ends_with(L'd') && mark != L"g";
    option.index = mark == L"g" ? -1 : Number(mark);
    request.options.push_back(std::move(option));
  }
  if (request.options.empty()) return std::nullopt;
  return request;
}

}  // namespace sill
