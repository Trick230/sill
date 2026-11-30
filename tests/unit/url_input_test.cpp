#include "core/url_input.h"

#include "test.h"

using namespace sill;

TEST(ResolveInputAddresses) {
  CHECK(ResolveInput(L"example.com") == L"https://example.com");
  CHECK(ResolveInput(L"  example.com/a?b=c \n") == L"https://example.com/a?b=c");
  CHECK(ResolveInput(L"http://example.com") == L"http://example.com");
  CHECK(ResolveInput(L"localhost:3000/x") == L"http://localhost:3000/x");
  CHECK(ResolveInput(L"192.168.1.1:8080") == L"http://192.168.1.1:8080");
  CHECK(ResolveInput(L"about:blank") == L"about:blank");
}

TEST(ResolveInputSearches) {
  CHECK(ResolveInput(L"hello world") == L"https://www.google.com/search?q=hello%20world");
  CHECK(ResolveInput(L"caf\u00e9") == L"https://www.google.com/search?q=caf%C3%A9");
  CHECK(ResolveInput(L"c++ a&b") == L"https://www.google.com/search?q=c%2B%2B%20a%26b");
  CHECK(ResolveInput(L"hello.") == L"https://www.google.com/search?q=hello.");
  CHECK(!ResolveInput(L"   "));
}

TEST(ResolveInputKeepsLongText) {
  const std::wstring text(20'000, L'\u00e9');
  CHECK(ResolveInput(text)->ends_with(L"%C3%A9"));
  CHECK(ResolveInput(text)->size() > text.size() * 6);
}

TEST(WebUrls) {
  CHECK(IsWebUrl(L"https://a.b"));
  CHECK(IsWebUrl(L"HTTP://a.b"));
  CHECK(!IsWebUrl(L"file:///c:/x"));
  CHECK(!IsWebUrl(L"javascript:alert(1)"));
}

TEST(DisplayHosts) {
  CHECK(DisplayHost(L"https://www.example.com/a") == L"example.com");
  CHECK(DisplayHost(L"https://bank.com@evil.example/") == L"evil.example");
  CHECK(DisplayHost(L"about:blank") == L"about:blank");
}
