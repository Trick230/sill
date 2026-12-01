#include "core/passwords.h"

#include "test.h"

using namespace sill;

TEST(PasswordsComeBack) {
  Passwords all;
  Login login{
      .origin = L"https://a.example", .user = L"me\tyou", .password = L"p\\a\n\"\x00E9", .time = 5};
  all.Put(login);
  all.SetNever(L"https://b.example");
  const Passwords again = *Passwords::Decode(all.Encode());
  CHECK(again.items() == all.items());
  CHECK(again.Has(login));
  CHECK(again.IsNever(L"https://b.example") && !again.IsNever(L"https://a.example"));
  CHECK(again.Of(L"https://b.example").empty());
  CHECK(!Passwords::Decode("something else"));
}

TEST(PasswordsTakeThePlaceOfOthers) {
  Passwords all;
  all.SetNever(L"https://a.example");
  all.Put({.origin = L"https://a.example", .user = L"me", .password = L"one", .time = 1});
  all.Put({.origin = L"https://a.example", .user = L"you", .password = L"two", .time = 2});
  all.Put({.origin = L"https://a.example", .user = L"me", .password = L"three", .time = 3});
  all.Put({.origin = L"https://a.example", .user = L"none", .password = L"", .time = 3});
  const auto own = all.Of(L"https://a.example");
  CHECK(own.size() == 2);
  CHECK(own[0].password == L"three");
  CHECK(!all.IsNever(L"https://a.example"));
  all.Remove(L"https://a.example", L"me", true);
  CHECK(all.Of(L"https://a.example").size() == 2);
  all.Remove(L"https://a.example", L"me", false);
  CHECK(all.Of(L"https://a.example").size() == 1);
}

TEST(OriginsAreOfTheHost) {
  CHECK(OriginOf(L"https://A.example:8080/x?y") == L"https://a.example:8080");
  CHECK(OriginOf(L"https://a.example@evil.example/") == L"https://evil.example");
  CHECK(OriginOf(L"about:blank").empty());
  CHECK(OriginOf(L"https://a.example?x=/").ends_with(L"a.example"));
}

TEST(CsvOfOtherBrowsersIsRead) {
  const auto read = LoginsFromCsv(
      "name,url,username,password,note\r\na,https://a.example/login,me,\"p,\"\"q\",\r\nb,https://"
      "b.example,,x,\r\n"
      "bad,nothing,me,x,\n");
  CHECK(read.has_value());
  const auto& logins = read->logins;
  CHECK(logins.size() == 2 && read->skipped == 1);
  CHECK(LoginsFromCsv("Title,URL,Username,Password\na,https://a.example,b,c")->logins.size() == 1);
  CHECK(logins[0].origin == L"https://a.example");
  CHECK(logins[0].password == L"p,\"q");
  CHECK(logins[1].user.empty());
  CHECK(!LoginsFromCsv("a,b\n1,2"));
}

TEST(StrongPasswordsHaveEveryKind) {
  const std::wstring one = StrongPassword(std::string(36, '\x7'));
  CHECK(one.size() == 18);
  CHECK(one[0] >= L'a' && one[0] <= L'z');
  CHECK(one[1] >= L'A' && one[1] <= L'Z');
  CHECK(one[2] >= L'2' && one[2] <= L'9');
  CHECK(StrongPassword("").empty());
}
