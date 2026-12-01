#include "core/base64.h"

#include "test.h"

using namespace sill;

TEST(Base64IsRead) {
  CHECK(DecodeBase64(L"") == "");
  CHECK(DecodeBase64(L"TQ==") == "M");
  CHECK(DecodeBase64(L"TWE=") == "Ma");
  CHECK(DecodeBase64(L"TWFu") == "Man");
  CHECK(DecodeBase64(L"/+8A") == std::string("\xFF\xEF\0", 3));
}

TEST(Base64ThatIsNotIsRefused) {
  CHECK(!DecodeBase64(L"TWF"));
  CHECK(!DecodeBase64(L"TW\\u"));
  CHECK(!DecodeBase64(L"T==="));
}
