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

TEST(EditableUrls) {
  CHECK(EditableUrl(L"https://github.com/Trick230/sill") == L"github.com/Trick230/sill");
  CHECK(EditableUrl(L"https://example.com/") == L"example.com");
  CHECK(EditableUrl(L"https://example.com/a/") == L"example.com/a/");
  // Typed back, these would not give the same page.
  CHECK(EditableUrl(L"http://example.com/") == L"http://example.com/");
  CHECK(EditableUrl(L"https://localhost:3000/") == L"https://localhost:3000/");
  CHECK(EditableUrl(L"https://192.168.1.1/") == L"https://192.168.1.1/");
  CHECK(EditableUrl(L"https://intranet/x") == L"https://intranet/x");
  CHECK(EditableUrl(L"about:blank") == L"about:blank");
  CHECK(EditableUrl(L"https://") == L"https://");
}

TEST(DisplayHosts) {
  CHECK(DisplayHost(L"https://www.example.com/a") == L"example.com");
  CHECK(DisplayHost(L"https://bank.com@evil.example/") == L"evil.example");
  CHECK(DisplayHost(L"about:blank") == L"about:blank");
}

TEST(HostOfUrl) {
  CHECK(Host(L"https://u@www.a.example:8080/x?y") == L"www.a.example:8080");
  CHECK(Host(L"about:blank").empty());
  CHECK(DisplayHost(L"https://www.a.example/x") == L"a.example");
  CHECK(DisplayHost(L"about:blank") == L"about:blank");
}

TEST(ResolveInputPagesOfSill) {
  CHECK(ResolveInput(L"sill:settings") == L"sill:settings");
  CHECK(ResolveInput(L"sill://x")->starts_with(L"https://www.google.com/search"));
  CHECK(ResolveInput(L"a b", L"https://s.example/?q=") == L"https://s.example/?q=a%20b");
}
