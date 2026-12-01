// Sign-ins that the user keeps, and the files of them that other browsers write.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sill {

struct Login {
  std::wstring origin;  // "https://a.example"
  std::wstring user;
  std::wstring password;
  int64_t time = 0;    // of the last change, seconds since 1970, UTC
  bool never = false;  // the user does not want any kept for the origin

  bool operator==(const Login&) const = default;
};

class Passwords {
 public:
  Passwords() = default;
  ~Passwords() { Wipe(); }
  Passwords(const Passwords&) = default;
  Passwords& operator=(const Passwords&) = default;

  const std::vector<Login>& items() const { return items_; }
  std::vector<Login> Of(std::wstring_view origin) const;  // without those of never
  bool IsNever(std::wstring_view origin) const;
  // What is already kept is the same.
  bool Has(const Login& login) const;
  // Takes the place of one with the same origin and user.
  void Put(Login login);
  void SetNever(const std::wstring& origin);
  void Remove(std::wstring_view origin, std::wstring_view user, bool never);

  // To be protected before it is written.
  std::string Encode() const;
  // Nothing when it is not what Encode writes.
  static std::optional<Passwords> Decode(std::string_view data);

 private:
  void Wipe();

  std::vector<Login> items_;
};

// The scheme, host and port of an address, or empty when it has no host.
std::wstring OriginOf(std::wstring_view url);

// The rows of a CSV file, with quotes where they are.
std::vector<std::vector<std::string>> ParseCsv(std::string_view text);
// From the file that Chrome, Edge and Firefox export. Nothing when its columns are not known.
struct CsvLogins {
  std::vector<Login> logins;
  size_t skipped = 0;  // rows that could not be understood
};
std::optional<CsvLogins> LoginsFromCsv(std::string_view text);

// With letters, digits and signs, out of so many random bytes.
std::wstring StrongPassword(std::string_view random);

}  // namespace sill
