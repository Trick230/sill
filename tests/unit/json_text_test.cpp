#include "core/json_text.h"

#include "test.h"

using namespace sill;

TEST(JsonTextComesBack) {
  const std::wstring text = L"a \"b\" \\ \n\t\x01 \x2028 \x00e9";
  const std::wstring json = L"{\"name\":\"x\",\"payload\":" + ToJsonString(text) + L",\"id\":3}";
  CHECK(JsonStringValue(json, L"payload") == text);
  CHECK(JsonStringValue(json, L"name") == L"x");
  CHECK(JsonNumberValue(json, L"id") == 3);
}

TEST(JsonThatIsNotThereIsEmpty) {
  CHECK(JsonStringValue(L"{\"a\":1}", L"a").empty());
  CHECK(JsonStringValue(L"{}", L"a").empty());
  CHECK(JsonStringValue(L"{\"a\":\"cut \\", L"a") == L"cut ");
  CHECK(JsonStringValue(L"{\"a\":\"cut \\u00", L"a").starts_with(L"cut "));
  CHECK(JsonNumberValue(L"{\"a\":\"1\"}", L"a") == -1);
  CHECK(JsonNumberValue(L"", L"a") == -1);
}
