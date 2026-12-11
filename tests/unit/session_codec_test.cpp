#include "core/session_codec.h"

#include "core/utf.h"
#include "test.h"

using namespace sill;

TEST(SessionRoundTrip) {
  std::vector<Tab> tabs(3);
  tabs[0].url = L"https://a.example/";
  tabs[0].title = L"Título \xD83D\xDE00";
  tabs[1].scroll_y = 1234.4;
  tabs[1].url = L"https://b.example/";
  const auto session = DecodeSession(EncodeSession(tabs, 1));
  CHECK(session.has_value());
  if (!session) return;
  CHECK(session->tabs.size() == 3);
  CHECK(session->active == 1);
  CHECK(session->tabs[0].title == tabs[0].title);
  CHECK(session->tabs[1].scroll_y == 1234);
  CHECK(session->tabs[2].IsBlank());
}

TEST(SessionSeparatorsCannotBeInjected) {
  std::vector<Tab> tabs(1);
  tabs[0].url = L"https://a.example/";
  tabs[0].title = L"x\n1\t0\thttps://evil.example/\tx";
  const auto session = DecodeSession(EncodeSession(tabs, 0));
  CHECK(session && session->tabs.size() == 1);
  CHECK(session && session->tabs[0].url == L"https://a.example/");
}

TEST(SessionRejectsOtherData) {
  CHECK(!DecodeSession(""));
  CHECK(!DecodeSession("sill-session 2\n"));
  CHECK(!DecodeSession("sill-session 1\n0\tabc\thttps://a/\tt\n"));
  CHECK(DecodeSession("sill-session 1\n").has_value());
}

TEST(UtfHandlesMalformedInput) {
  CHECK(FromUtf8("\xC3\xA9") == L"é");
  CHECK(FromUtf8("\xC3") == L"�");
  CHECK(FromUtf8("\xC0\xAF") == L"�");
  CHECK(ToUtf8(std::wstring(1, static_cast<wchar_t>(0xD800))) == "\xEF\xBF\xBD");
}
