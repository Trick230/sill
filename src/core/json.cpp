#include "core/json.h"

#include <cstdint>
#include <cstdlib>
#include <utility>

namespace sill {
namespace {

constexpr int kMaxDepth = 100;

class Reader {
 public:
  explicit Reader(std::string_view text) : text_(text) {}

  bool Value(Json& out, int depth) {
    Blank();
    if (depth > kMaxDepth || at_ >= text_.size()) return false;
    switch (text_[at_]) {
      case '{':
        return Object(out, depth);
      case '[':
        return Array(out, depth);
      case '"':
        out.type = Json::Type::kString;
        return String(out.string);
      case 't':
        out.type = Json::Type::kBool;
        out.boolean = true;
        return Word("true");
      case 'f':
        out.type = Json::Type::kBool;
        return Word("false");
      case 'n':
        return Word("null");
      default:
        return Number(out);
    }
  }

 private:
  void Blank() {
    while (at_ < text_.size()) {
      const std::string_view rest = text_.substr(at_);
      if (rest[0] == ' ' || rest[0] == '\t' || rest[0] == '\n' || rest[0] == '\r') {
        ++at_;
      } else if (rest.starts_with("//")) {
        at_ = text_.find('\n', at_);
      } else if (rest.starts_with("/*")) {
        const size_t end = text_.find("*/", at_ + 2);
        at_ = end == std::string_view::npos ? end : end + 2;
      } else {
        return;
      }
      if (at_ == std::string_view::npos) at_ = text_.size();
    }
  }

  bool Take(char c) {
    Blank();
    if (at_ >= text_.size() || text_[at_] != c) return false;
    ++at_;
    return true;
  }

  bool Word(std::string_view word) {
    if (!text_.substr(at_).starts_with(word)) return false;
    at_ += word.size();
    return true;
  }

  bool Number(Json& out) {
    const size_t end = std::min(text_.find_first_not_of("+-.eE0123456789", at_), text_.size());
    const std::string digits(text_.substr(at_, end - at_));
    char* rest = nullptr;
    out.type = Json::Type::kNumber;
    out.number = std::strtod(digits.c_str(), &rest);
    at_ = end;
    return !digits.empty() && *rest == '\0';
  }

  static void Append(std::string& out, uint32_t c) {
    if (c < 0x80) {
      out += static_cast<char>(c);
    } else if (c < 0x800) {
      out += static_cast<char>(0xC0 | (c >> 6));
      out += static_cast<char>(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
      out += static_cast<char>(0xE0 | (c >> 12));
      out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (c & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (c >> 18));
      out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (c & 0x3F));
    }
  }

  std::optional<uint32_t> Hex() {
    if (at_ + 4 > text_.size()) return std::nullopt;
    const std::string digits(text_.substr(at_, 4));
    if (digits.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
      return std::nullopt;
    }
    at_ += 4;
    return static_cast<uint32_t>(std::strtoul(digits.c_str(), nullptr, 16));
  }

  bool String(std::string& out) {
    ++at_;  // the quote
    while (at_ < text_.size()) {
      const char c = text_[at_++];
      if (c == '"') return true;
      if (c != '\\') {
        out += c;
        continue;
      }
      if (at_ >= text_.size()) return false;
      const char escaped = text_[at_++];
      switch (escaped) {
        case 'n':
          out += '\n';
          break;
        case 't':
          out += '\t';
          break;
        case 'r':
          out += '\r';
          break;
        case 'b':
          out += '\b';
          break;
        case 'f':
          out += '\f';
          break;
        case 'u': {
          const auto first = Hex();
          if (!first) return false;
          uint32_t code = *first;
          if (code >= 0xD800 && code < 0xDC00 && text_.substr(at_).starts_with("\\u")) {
            at_ += 2;
            const auto second = Hex();
            if (!second) return false;
            code = 0x10000 + ((code - 0xD800) << 10) + ((*second - 0xDC00) & 0x3FF);
          }
          Append(out, code >= 0xD800 && code < 0xE000 ? 0xFFFD : code);
          break;
        }
        default:
          out += escaped;
      }
    }
    return false;
  }

  bool Array(Json& out, int depth) {
    out.type = Json::Type::kArray;
    ++at_;
    if (Take(']')) return true;
    do {
      Blank();
      if (at_ < text_.size() && text_[at_] == ']') break;  // a comma to spare
      if (!Value(out.array.emplace_back(), depth + 1)) return false;
    } while (Take(','));
    return Take(']');
  }

  bool Object(Json& out, int depth) {
    out.type = Json::Type::kObject;
    ++at_;
    if (Take('}')) return true;
    do {
      Blank();
      if (at_ < text_.size() && text_[at_] == '}') break;
      if (at_ >= text_.size() || text_[at_] != '"') return false;
      std::string name;
      Json value;
      if (!String(name) || !Take(':') || !Value(value, depth + 1)) return false;
      out.object[std::move(name)] = std::move(value);
    } while (Take(','));
    return Take('}');
  }

  std::string_view text_;
  size_t at_ = 0;
};

}  // namespace

std::optional<Json> Json::Parse(std::string_view text) {
  if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
  Json out;
  if (!Reader(text).Value(out, 0)) return std::nullopt;
  return out;
}

const Json& Json::operator[](std::string_view name) const {
  static const Json none;
  const auto it = object.find(std::string(name));
  return it == object.end() ? none : it->second;
}

bool Json::Has(std::string_view name) const { return object.contains(std::string(name)); }

}  // namespace sill
