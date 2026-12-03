#include "core/form_data.h"

#include <algorithm>

#include "core/json_text.h"
#include "core/records.h"
#include "core/utf.h"

namespace sill {
namespace {

constexpr std::string_view kHeader = "sill-forms 1";
constexpr size_t kMaxText = 300;
constexpr size_t kMaxEntries = 100;

std::wstring Clean(std::wstring_view text) {
  std::wstring out;
  for (const wchar_t c : text.substr(0, kMaxText)) out += c < L' ' ? L' ' : c;
  while (!out.empty() && out.back() == L' ') out.pop_back();
  out.erase(0, std::min(out.find_first_not_of(L' '), out.size()));
  return out;
}

std::wstring Digits(std::wstring_view text) {
  std::wstring out;
  for (const wchar_t c : text) {
    if (c >= L'0' && c <= L'9') out += c;
  }
  return out;
}

}  // namespace

std::wstring FormEntry::Value(std::string_view name) const {
  for (const auto& [key, value] : values) {
    if (key == name) return value;
  }
  return {};
}

std::wstring FormEntry::Label() const {
  if (card) {
    const std::wstring number = Value("cc-number");
    return L"Card ending in " + number.substr(number.size() - std::min<size_t>(4, number.size()));
  }
  const std::wstring street = Value("street-address");
  return street.empty() ? Value("name") : Value("name") + L", " + street;
}

const std::vector<FormField>& AddressFields() {
  static const std::vector<FormField> kFields = {{"name", L"Name"},
                                                 {"street-address", L"Street"},
                                                 {"postal-code", L"Postal code"},
                                                 {"address-level2", L"City"},
                                                 {"address-level1", L"Region"},
                                                 {"country-name", L"Country"},
                                                 {"email", L"Email"},
                                                 {"tel", L"Phone"}};
  return kFields;
}

const std::vector<FormField>& CardFields() {
  static const std::vector<FormField> kFields = {
      {"cc-name", L"Name on the card"}, {"cc-number", L"Number"}, {"cc-exp", L"Expires (MM/YY)"}};
  return kFields;
}

bool IsCardNumber(std::wstring_view digits) {
  if (digits.size() < 12 || digits.size() > 19) return false;
  int sum = 0;
  for (size_t i = 0; i < digits.size(); ++i) {
    const wchar_t c = digits[digits.size() - 1 - i];
    if (c < L'0' || c > L'9') return false;
    int value = c - L'0';
    if (i % 2 == 1 && (value *= 2) > 9) value -= 9;
    sum += value;
  }
  return sum % 10 == 0;
}

std::optional<FormEntry> MakeEntry(bool card, const std::vector<std::wstring>& written) {
  const std::vector<FormField>& fields = card ? CardFields() : AddressFields();
  if (written.size() != fields.size()) return std::nullopt;
  FormEntry out;
  out.card = card;
  for (size_t i = 0; i < fields.size(); ++i) {
    std::wstring value = Clean(written[i]);
    const std::string_view name = fields[i].name;
    if (name == "cc-number") {
      // Only spaces and dashes are written between digits.
      if (value.find_first_not_of(L"0123456789 -") != std::wstring::npos) return std::nullopt;
      value = Digits(value);
      if (!IsCardNumber(value)) return std::nullopt;
    } else if (name == "cc-exp") {
      const std::wstring digits = Digits(value);
      if (digits.size() != 4 && digits.size() != 6) return std::nullopt;
      const int month = (digits[0] - L'0') * 10 + (digits[1] - L'0');
      if (month < 1 || month > 12) return std::nullopt;
      value = digits.substr(0, 2) + L"/" + digits.substr(digits.size() - 2);
    }
    if (!value.empty()) out.values.emplace_back(name, std::move(value));
  }
  if (!card && out.Value("name").empty() && out.Value("street-address").empty()) {
    return std::nullopt;
  }
  return out;
}

FormData::~FormData() {
  for (FormEntry& entry : items_) {
    for (auto& [name, value] : entry.values) {
      volatile wchar_t* text = value.data();
      for (size_t i = 0; i < value.size(); ++i) text[i] = 0;
    }
  }
}

std::vector<FormEntry> FormData::Of(bool card) const {
  std::vector<FormEntry> out;
  for (const FormEntry& entry : items_) {
    if (entry.card == card) out.push_back(entry);
  }
  return out;
}

const FormEntry* FormData::Find(uint32_t id) const {
  const auto it = std::ranges::find(items_, id, &FormEntry::id);
  return it == items_.end() ? nullptr : &*it;
}

bool FormData::Put(FormEntry entry) {
  if (const auto it = std::ranges::find(items_, entry.id, &FormEntry::id);
      entry.id != 0 && it != items_.end()) {
    *it = std::move(entry);
    return true;
  }
  if (items_.size() >= kMaxEntries) return false;
  uint32_t last = 0;
  for (const FormEntry& one : items_) last = std::max(last, one.id);
  entry.id = last + 1;
  items_.push_back(std::move(entry));
  return true;
}

void FormData::Remove(uint32_t id) {
  std::erase_if(items_, [id](const FormEntry& entry) { return entry.id == id; });
}

// A line for each: its id, its kind, and names and values. No value has a tab or a line end.
std::string FormData::Encode() const {
  std::string out(kHeader);
  out += '\n';
  for (const FormEntry& entry : items_) {
    out += std::to_string(entry.id) + (entry.card ? "\tcard" : "\taddress");
    for (const auto& [name, value] : entry.values) out += '\t' + name + '\t' + ToUtf8(value);
    out += '\n';
  }
  return out;
}

std::optional<FormData> FormData::Decode(std::string_view data) {
  if (TakeField(data, '\n') != kHeader) return std::nullopt;
  FormData out;
  while (!data.empty()) {
    std::string_view line = TakeField(data, '\n');
    FormEntry entry;
    entry.id = static_cast<uint32_t>(ToNumber(TakeField(line, '\t')).value_or(0));
    const std::string_view kind = TakeField(line, '\t');
    entry.card = kind == "card";
    if (entry.id == 0 || (!entry.card && kind != "address") || out.Find(entry.id)) continue;
    while (!line.empty()) {
      const std::string name(TakeField(line, '\t'));
      const std::string_view value = TakeField(line, '\t');
      if (!value.empty()) entry.values.emplace_back(name, FromUtf8(value));
    }
    if (!entry.values.empty()) out.items_.push_back(std::move(entry));
  }
  return out;
}

std::wstring ToScript(const FormEntry& entry) {
  std::wstring out = L"{";
  for (const auto& [name, value] : entry.values) {
    if (out.size() > 1) out += L',';
    out += ToJsonString(FromUtf8(name)) + L':' + ToJsonString(value);
  }
  return out + L'}';
}

}  // namespace sill
