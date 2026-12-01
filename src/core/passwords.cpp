#include "core/passwords.h"

#include <algorithm>
#include <cstddef>
#include <utility>

#include "core/lower_case.h"
#include "core/records.h"
#include "core/utf.h"

namespace sill {
namespace {

constexpr std::string_view kHeader = "sill-passwords 1";
constexpr size_t kMaxText = 2'000;

// Tabs, line ends and the mark itself as two letters, so that any password comes back as it was.
std::string Escape(std::wstring_view text) {
  std::string out;
  for (const char c : ToUtf8(text)) {
    switch (c) {
      case '\t':
        out += "\\t";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\\':
        out += "\\\\";
        break;
      default:
        out += c;
    }
  }
  return out;
}

std::wstring Unescape(std::string_view text) {
  std::string out;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] != '\\' || i + 1 == text.size()) {
      out += text[i];
      continue;
    }
    const char c = text[++i];
    out += c == 't' ? '\t' : c == 'n' ? '\n' : c == 'r' ? '\r' : c;
  }
  return FromUtf8(out);
}

}  // namespace

void Passwords::Wipe() {
  for (Login& login : items_) {
    // Through a pointer that the compiler may not see through, so that it is not left out.
    volatile wchar_t* text = login.password.data();
    for (size_t i = 0; i < login.password.size(); ++i) text[i] = 0;
  }
}

std::vector<Login> Passwords::Of(std::wstring_view origin) const {
  std::vector<Login> out;
  for (const Login& login : items_) {
    if (!login.never && login.origin == origin) out.push_back(login);
  }
  // The one that changed last is the likely one.
  std::ranges::stable_sort(out, [](const Login& a, const Login& b) { return a.time > b.time; });
  return out;
}

bool Passwords::IsNever(std::wstring_view origin) const {
  return std::ranges::any_of(
      items_, [origin](const Login& login) { return login.never && login.origin == origin; });
}

bool Passwords::Has(const Login& login) const {
  return std::ranges::any_of(items_, [&login](const Login& kept) {
    return !kept.never && kept.origin == login.origin && kept.user == login.user &&
           kept.password == login.password;
  });
}

void Passwords::Put(Login login) {
  if (login.origin.empty() || login.password.empty() || login.user.size() > kMaxText ||
      login.password.size() > kMaxText) {
    return;
  }
  login.never = false;
  std::erase_if(items_, [&login](const Login& kept) {
    return kept.origin == login.origin && (kept.never || kept.user == login.user);
  });
  items_.push_back(std::move(login));
}

void Passwords::SetNever(const std::wstring& origin) {
  if (origin.empty() || IsNever(origin)) return;
  Login login;
  login.origin = origin;
  login.never = true;
  items_.push_back(std::move(login));
}

void Passwords::Remove(std::wstring_view origin, std::wstring_view user, bool never) {
  std::erase_if(items_, [origin, user, never](const Login& kept) {
    return kept.origin == origin && kept.user == user && kept.never == never;
  });
}

std::string Passwords::Encode() const {
  std::string out(kHeader);
  out += '\n';
  for (const Login& login : items_) {
    out += std::to_string(login.time) + '\t' + (login.never ? '1' : '0') + '\t' +
           Escape(login.origin) + '\t' + Escape(login.user) + '\t' + Escape(login.password) + '\n';
  }
  return out;
}

std::optional<Passwords> Passwords::Decode(std::string_view data) {
  Passwords out;
  if (TakeField(data, '\n') != kHeader) return std::nullopt;
  while (!data.empty()) {
    std::string_view line = TakeField(data, '\n');
    Login login;
    login.time = ToNumber(TakeField(line, '\t')).value_or(0);
    login.never = TakeField(line, '\t') == "1";
    login.origin = Unescape(TakeField(line, '\t'));
    login.user = Unescape(TakeField(line, '\t'));
    login.password = Unescape(line);
    if (login.origin.empty() || (!login.never && login.password.empty())) continue;
    out.items_.push_back(std::move(login));
  }
  return out;
}

std::wstring OriginOf(std::wstring_view url) {
  const size_t scheme = url.find(L"://");
  if (scheme == std::wstring_view::npos) return {};
  const size_t end = std::min(url.find_first_of(L"/?#", scheme + 3), url.size());
  std::wstring_view host = url.substr(scheme + 3, end - scheme - 3);
  if (const size_t at = host.rfind(L'@'); at != std::wstring_view::npos) host.remove_prefix(at + 1);
  if (host.empty()) return {};
  return LowerCase(std::wstring(url.substr(0, scheme + 3)) + std::wstring(host));
}

std::vector<std::vector<std::string>> ParseCsv(std::string_view text) {
  if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
  std::vector<std::vector<std::string>> rows;
  std::vector<std::string> row;
  std::string field;
  bool quoted = false;
  bool any = false;
  const auto end_row = [&] {
    if (!any && row.empty()) return;
    row.push_back(std::exchange(field, {}));
    rows.push_back(std::exchange(row, {}));
    any = false;
  };
  for (size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (quoted) {
      if (c != '"') {
        field += c;
      } else if (i + 1 < text.size() && text[i + 1] == '"') {
        field += '"';
        ++i;
      } else {
        quoted = false;
      }
    } else if (c == '"') {
      quoted = any = true;
    } else if (c == ',') {
      row.push_back(std::exchange(field, {}));
      any = true;
    } else if (c == '\n') {
      end_row();
    } else if (c != '\r') {
      field += c;
      any = true;
    }
  }
  end_row();
  return rows;
}

std::optional<CsvLogins> LoginsFromCsv(std::string_view text) {
  CsvLogins out;
  const auto rows = ParseCsv(text);
  if (rows.empty()) return std::nullopt;
  const auto column = [&rows](std::string_view name) {
    const auto it = std::ranges::find_if(rows[0], [name](const std::string& title) {
      return ToUtf8(LowerCase(FromUtf8(title))) == name;
    });
    return static_cast<size_t>(it - rows[0].begin());
  };
  const size_t url = std::min(column("url"), column("login_uri"));
  const size_t user = std::min(column("username"), column("login_username"));
  const size_t password = std::min(column("password"), column("login_password"));
  if (std::max({url, user, password}) >= rows[0].size()) return std::nullopt;
  for (size_t i = 1; i < rows.size(); ++i) {
    const std::vector<std::string>& row = rows[i];
    if (std::max({url, user, password}) >= row.size()) {
      ++out.skipped;
      continue;
    }
    Login login;
    login.origin = OriginOf(FromUtf8(row[url]));
    login.user = FromUtf8(row[user]);
    login.password = FromUtf8(row[password]);
    if (login.origin.empty() || login.password.empty() || login.user.size() > kMaxText ||
        login.password.size() > kMaxText) {
      ++out.skipped;
    } else {
      out.logins.push_back(std::move(login));
    }
  }
  return out;
}

std::wstring StrongPassword(std::string_view random) {
  // Without those that look alike.
  constexpr std::wstring_view kLetters = L"abcdefghijkmnopqrstuvwxyz";
  constexpr std::wstring_view kLarge = L"ABCDEFGHJKLMNPQRSTUVWXYZ";
  constexpr std::wstring_view kDigits = L"23456789";
  constexpr std::wstring_view kSigns = L"-_.!*";
  const std::wstring all =
      std::wstring(kLetters) + std::wstring(kLarge) + std::wstring(kDigits) + std::wstring(kSigns);
  std::wstring out;
  for (size_t i = 0; i + 1 < random.size(); i += 2) {
    const unsigned value =
        static_cast<unsigned char>(random[i]) * 256u + static_cast<unsigned char>(random[i + 1]);
    // One of each kind first, which many sites ask for.
    const std::wstring_view set = out.size() == 0   ? kLetters
                                  : out.size() == 1 ? kLarge
                                  : out.size() == 2 ? kDigits
                                  : out.size() == 3 ? kSigns
                                                    : std::wstring_view(all);
    out += set[value % set.size()];
  }
  return out;
}

}  // namespace sill
