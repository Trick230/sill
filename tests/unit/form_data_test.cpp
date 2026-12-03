#include "core/form_data.h"

#include "test.h"

using namespace sill;

namespace {

const std::vector<std::wstring> kHome = {L" Ana Reis ", L"Rua \"A\", 1", L"1000-001", L"Lisboa",
                                         L"",           L"Portugal",     L"a@b.test", L""};

}  // namespace

TEST(FormCardsAreChecked) {
  const auto card = MakeEntry(true, {L"Ana Reis", L"4242 4242-4242 4242", L"03 / 2031"});
  CHECK(card && card->Value("cc-number") == L"4242424242424242" &&
        card->Value("cc-exp") == L"03/31" && card->Label() == L"Card ending in 4242");
  CHECK(!MakeEntry(true, {L"", L"4242 4242 4242 4241", L"03/31"}));
  CHECK(!MakeEntry(true, {L"", L"4242x4242424242424242", L"03/31"}));
  CHECK(!MakeEntry(true, {L"", L"4242424242424242", L"13/31"}));
  CHECK(!MakeEntry(true, {L"", L"4242424242424242", L""}));
  CHECK(!MakeEntry(true, {L"4242424242424242"}));
  // Nothing of a card that is asked for is its code.
  for (const FormField& field : CardFields()) CHECK(std::string_view(field.name) != "cc-csc");
}

TEST(FormAddresses) {
  const auto home = MakeEntry(false, kHome);
  CHECK(home && home->values.size() == 6 && home->Value("name") == L"Ana Reis");
  CHECK(home->Label() == L"Ana Reis, Rua \"A\", 1");
  CHECK(!MakeEntry(false, std::vector<std::wstring>(8)));
  CHECK(ToScript(*home).find(L"\"street-address\":\"Rua \\\"A\\\", 1\"") != std::wstring::npos);
}

TEST(FormDataComesBack) {
  FormData data;
  data.Put(*MakeEntry(false, kHome));
  data.Put(*MakeEntry(true, {L"N", L"4242424242424242", L"0331"}));
  const auto again = FormData::Decode(data.Encode());
  CHECK(again && again->Encode() == data.Encode() && again->Of(true).size() == 1);
  CHECK(!FormData::Decode("something else\n"));
  CHECK(FormData::Decode("sill-forms 1\n0\tcard\tx\ty\n1\tother\tx\ty\n")->items().empty());
  FormEntry changed = data.items()[0];
  changed.values = {{"name", L"Rui"}};
  data.Put(changed);
  CHECK(data.items().size() == 2 && data.Find(1)->Value("name") == L"Rui");
  data.Remove(1);
  CHECK(data.items().size() == 1 && !data.Find(1));
}
