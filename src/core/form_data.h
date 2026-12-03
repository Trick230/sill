// Addresses and cards that the user keeps to fill forms with. The code on the back of a card is
// never one of the things kept.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sill {

struct FormEntry {
  uint32_t id = 0;
  bool card = false;
  // By the name that pages give such a field ("postal-code"), only those that have something.
  std::vector<std::pair<std::string, std::wstring>> values;

  std::wstring Value(std::string_view name) const;
  // For a list: the name and street, or the last digits of the card.
  std::wstring Label() const;
};

struct FormField {
  const char* name;
  const wchar_t* label;
};
// What is asked of the user for one, in order.
const std::vector<FormField>& AddressFields();
const std::vector<FormField>& CardFields();

// From what the user wrote in those fields. Nothing when it cannot be used: an address without a
// name or a street, a card whose number or month is wrong.
std::optional<FormEntry> MakeEntry(bool card, const std::vector<std::wstring>& written);

class FormData {
 public:
  FormData() = default;
  ~FormData();
  FormData(const FormData&) = default;
  FormData& operator=(const FormData&) = default;

  const std::vector<FormEntry>& items() const { return items_; }
  std::vector<FormEntry> Of(bool card) const;
  const FormEntry* Find(uint32_t id) const;
  bool Put(FormEntry entry);  // one without an id is new; false when there are too many
  void Remove(uint32_t id);

  // To be protected before it is written.
  std::string Encode() const;
  static std::optional<FormData> Decode(std::string_view data);

 private:
  std::vector<FormEntry> items_;
};

// {"name":"value",...} for the script of a page.
std::wstring ToScript(const FormEntry& entry);

bool IsCardNumber(std::wstring_view digits);

}  // namespace sill
