#include "../include/config_internal.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace config_detail {

static bool utf8_sequence_length(uint32_t c, int& remaining, uint32_t& cp) {
  if ((c & 0xE0u) == 0xC0u) {
    remaining = 1;
    cp = c & 0x1Fu;
    return cp >= 2u;
  }
  if ((c & 0xF0u) == 0xE0u) {
    remaining = 2;
    cp = c & 0x0Fu;
    return true;
  }
  if ((c & 0xF8u) == 0xF0u) {
    remaining = 3;
    cp = c & 0x07u;
    return true;
  }
  return false;
}

static bool collect_utf8_continuations(std::string_view s, size_t i,
                                       int remaining, uint32_t& cp) {
  for (int j = 1; j <= remaining; ++j) {
    auto next = static_cast<uint32_t>(
      static_cast<unsigned char>(s[i + static_cast<size_t>(j)]));
    if ((next & 0xC0u) != 0x80u) return false;
    cp = (cp << 6u) | (next & 0x3Fu);
  }
  return true;
}

static bool valid_utf8_range(int remaining, uint32_t cp) {
  if (remaining == 2 && (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)))
    return false;
  if (remaining == 3 && (cp < 0x10000u || cp > 0x10FFFFu)) return false;
  return true;
}

bool valid_utf8(std::string_view s) {
  size_t i = 0;
  while (i < s.size()) {
    auto c = static_cast<uint32_t>(static_cast<unsigned char>(s[i]));
    if (c < 0x80u) {
      ++i;
      continue;
    }
    int remaining = 0;
    uint32_t cp = 0;
    if (!utf8_sequence_length(c, remaining, cp)) return false;
    if (i + static_cast<size_t>(remaining) >= s.size()) return false;
    if (!collect_utf8_continuations(s, i, remaining, cp)) return false;
    if (!valid_utf8_range(remaining, cp)) return false;
    i += static_cast<size_t>(remaining) + 1;
  }
  return true;
}

static bool append_utf8(std::string& out, uint32_t cp) {
  if (cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) return false;
  if (cp <= 0x7Fu) {
    out.push_back(static_cast<char>(cp));
  } else if (cp <= 0x7FFu) {
    out.push_back(static_cast<char>(0xC0u | (cp >> 6u)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  } else if (cp <= 0xFFFFu) {
    out.push_back(static_cast<char>(0xE0u | (cp >> 12u)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  } else {
    out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  }
  return true;
}

class TomlParser {
 public:
  explicit TomlParser(std::string_view text) : text_(text) {}

  bool parse_table_header_line(TomlDocument& doc) {
    return parse_table_header(doc) && expect_line_end();
  }

  bool parse_key_value_line(TomlDocument& doc) {
    SourceLocation key_loc{.line = line_, .column = column_};
    std::vector<std::string> key;
    if (!parse_key_path(key)) return false;
    skip_horizontal_ws();
    if (!consume('=')) return syntax_fail();
    skip_horizontal_ws();
    TomlValue value;
    if (!parse_value(value)) return false;
    std::vector<std::string> full = current_table_;
    full.insert(full.end(), key.begin(), key.end());
    if (!record_key_assignment(full, key_loc, !current_table_is_array_))
      return false;
    doc.entries.push_back(
      TomlEntry{.path = std::move(full), .value = std::move(value)});
    return expect_line_end();
  }

  bool parse(TomlDocument& doc) {
    while (true) {
      skip_ws_comments_newlines();
      if (eof()) return true;
      if (peek() == '[') {
        if (!parse_table_header_line(doc)) return false;
        continue;
      }
      if (!parse_key_value_line(doc)) return false;
    }
  }

  [[nodiscard]] size_t error_line() const { return error_line_; }
  [[nodiscard]] size_t error_column() const { return error_column_; }
  [[nodiscard]] const std::string& error_detail() const {
    return error_detail_;
  }

 private:
  std::string_view text_;
  size_t pos_ = 0;
  size_t line_ = 1;
  size_t column_ = 1;
  size_t error_line_ = 1;
  size_t error_column_ = 1;
  std::string error_detail_;
  std::vector<std::string> current_table_;
  bool current_table_is_array_ = false;
  std::set<std::vector<std::string>> key_paths_;
  std::set<std::vector<std::string>> explicit_tables_;
  std::set<std::vector<std::string>> implicit_tables_;
  std::set<std::vector<std::string>> dotted_tables_;

  [[nodiscard]] bool eof() const { return pos_ >= text_.size(); }

  [[nodiscard]] char peek() const { return eof() ? '\0' : text_[pos_]; }

  [[nodiscard]] char peek_at(size_t offset) const {
    return pos_ + offset < text_.size() ? text_[pos_ + offset] : '\0';
  }

  void advance() {
    if (eof()) return;
    char c = text_[pos_++];
    if (c == '\r') {
      if (pos_ < text_.size() && text_[pos_] == '\n') {
        ++column_;
      } else {
        ++line_;
        column_ = 1;
      }
    } else if (c == '\n') {
      ++line_;
      column_ = 1;
    } else {
      ++column_;
    }
  }

  bool consume(char expected) {
    if (peek() != expected) return false;
    advance();
    return true;
  }

  [[nodiscard]] bool starts_with(std::string_view token) const {
    if (pos_ + token.size() > text_.size()) return false;
    return text_.substr(pos_, token.size()) == token;
  }

  bool syntax_fail() {
    error_line_ = line_;
    error_column_ = column_;
    error_detail_.clear();
    return false;
  }

  bool syntax_fail(SourceLocation loc) {
    error_line_ = loc.line;
    error_column_ = loc.column;
    error_detail_.clear();
    return false;
  }

  bool fail_with(SourceLocation loc, std::string detail) {
    error_line_ = loc.line;
    error_column_ = loc.column;
    error_detail_ = std::move(detail);
    return false;
  }

  static bool is_proper_prefix(const std::vector<std::string>& prefix,
                               const std::vector<std::string>& path) {
    return prefix.size() < path.size() &&
           std::equal(prefix.begin(), prefix.end(), path.begin());
  }

  static std::string display_key_path(const std::vector<std::string>& path) {
    std::string out;
    for (size_t i = 0; i < path.size(); ++i) {
      if (i > 0) out.push_back('.');
      out += path[i];
    }
    return out;
  }

  static std::vector<std::string> prefix_path(
    const std::vector<std::string>& path, size_t len) {
    std::vector<std::string> out;
    out.reserve(len);
    for (size_t i = 0; i < len; ++i) out.push_back(path[i]);
    return out;
  }

  bool fail_duplicate_key(SourceLocation loc, const std::string& display) {
    return fail_with(loc, "duplicate key \"" + display + "\"");
  }

  [[nodiscard]] bool key_path_conflicts(
    const std::vector<std::string>& full) const {
    if (key_paths_.contains(full) || explicit_tables_.contains(full) ||
        implicit_tables_.contains(full) || dotted_tables_.contains(full))
      return true;
    for (const auto& existing : key_paths_) {
      if (is_proper_prefix(full, existing) || is_proper_prefix(existing, full))
        return true;
    }
    for (const auto& existing : explicit_tables_) {
      if (is_proper_prefix(full, existing)) return true;
    }
    for (const auto& existing : dotted_tables_) {
      if (is_proper_prefix(full, existing)) return true;
    }
    return false;
  }

  bool register_key_prefixes(const std::vector<std::string>& full,
                             SourceLocation loc, const std::string& display) {
    const size_t prefix_start = current_table_.size() + 1;
    for (size_t len = prefix_start; len < full.size(); ++len) {
      std::vector<std::string> prefix = prefix_path(full, len);
      if (key_paths_.contains(prefix) || explicit_tables_.contains(prefix))
        return fail_duplicate_key(loc, display);
      if (!implicit_tables_.contains(prefix) &&
          !dotted_tables_.contains(prefix))
        dotted_tables_.insert(prefix);
    }
    return true;
  }

  bool record_key_assignment(const std::vector<std::string>& full,
                             SourceLocation loc, bool track) {
    if (!track) return true;
    const std::string display = display_key_path(full);
    if (key_path_conflicts(full)) return fail_duplicate_key(loc, display);
    if (!register_key_prefixes(full, loc, display)) return false;
    key_paths_.insert(full);
    return true;
  }

  bool record_table_header(const std::vector<std::string>& path,
                           SourceLocation loc, bool array_table) {
    if (array_table) return true;
    const std::string display = display_key_path(path);
    if (explicit_tables_.contains(path) || dotted_tables_.contains(path) ||
        key_paths_.contains(path))
      return fail_with(loc, "duplicate table \"" + display + "\"");
    for (const auto& existing : key_paths_) {
      if (is_proper_prefix(existing, path))
        return fail_with(loc, "duplicate table \"" + display + "\"");
    }
    for (size_t len = 1; len < path.size(); ++len) {
      std::vector<std::string> prefix = prefix_path(path, len);
      if (key_paths_.contains(prefix))
        return fail_with(loc, "duplicate table \"" + display + "\"");
      if (!explicit_tables_.contains(prefix) &&
          !dotted_tables_.contains(prefix) &&
          !implicit_tables_.contains(prefix))
        implicit_tables_.insert(prefix);
    }
    explicit_tables_.insert(path);
    return true;
  }

  void consume_newline() {
    if (peek() == '\r') {
      advance();
      if (peek() == '\n') advance();
    } else if (peek() == '\n') {
      advance();
    }
  }

  void skip_horizontal_ws() {
    while (is_space(peek())) advance();
  }

  void skip_comment() {
    while (!eof() && !is_newline(peek())) advance();
  }

  void skip_ws_comments_newlines() {
    while (!eof()) {
      if (is_space(peek()) || is_newline(peek())) {
        if (is_newline(peek()))
          consume_newline();
        else
          advance();
      } else if (peek() == '#') {
        skip_comment();
      } else {
        break;
      }
    }
  }

  bool expect_line_end() {
    skip_horizontal_ws();
    if (peek() == '#') skip_comment();
    if (eof()) return true;
    if (is_newline(peek())) {
      consume_newline();
      return true;
    }
    return syntax_fail();
  }

  [[nodiscard]] bool is_bare_key_char(char c) const {
    auto uc = static_cast<unsigned char>(c);
    return std::isalnum(uc) != 0 || c == '_' || c == '-';
  }

  bool parse_single_key(std::string& out) {
    if (peek() == '"') return parse_basic_string(out, false);
    if (peek() == '\'') return parse_literal_string(out, false);
    if (!is_bare_key_char(peek())) return syntax_fail();
    out.clear();
    while (!eof() && is_bare_key_char(peek())) {
      out.push_back(peek());
      advance();
    }
    return true;
  }

  bool parse_key_path(std::vector<std::string>& out) {
    while (true) {
      skip_horizontal_ws();
      std::string part;
      if (!parse_single_key(part)) return false;
      out.push_back(std::move(part));
      skip_horizontal_ws();
      if (peek() == '.') {
        advance();
        continue;
      }
      break;
    }
    return true;
  }

  bool parse_table_header(TomlDocument& doc) {
    SourceLocation header_loc{.line = line_, .column = column_};
    advance();  // [
    bool array_table = false;
    if (peek() == '[') {
      array_table = true;
      advance();
    }
    skip_horizontal_ws();
    std::vector<std::string> path;
    if (!parse_key_path(path)) return false;
    skip_horizontal_ws();
    if (!consume(']')) return syntax_fail();
    if (array_table) {
      if (!consume(']')) return syntax_fail();
    }
    if (!record_table_header(path, header_loc, array_table)) return false;
    current_table_is_array_ = array_table;
    current_table_ = path;
    doc.tables.push_back(std::move(path));
    return true;
  }

  bool parse_hex_digits(size_t count, uint32_t& out) {
    out = 0;
    for (size_t i = 0; i < count; ++i) {
      if (eof()) return syntax_fail();
      char c = peek();
      uint32_t digit = 0;
      if (c >= '0' && c <= '9')
        digit = static_cast<uint32_t>(c - '0');
      else if (c >= 'a' && c <= 'f')
        digit = static_cast<uint32_t>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F')
        digit = static_cast<uint32_t>(c - 'A' + 10);
      else
        return syntax_fail();
      out = (out << 4u) | digit;
      advance();
    }
    return true;
  }

  bool parse_escape(std::string& out) {
    if (eof()) return syntax_fail();
    char c = peek();
    advance();
    switch (c) {
      case 'b':
        out.push_back('\b');
        return true;
      case 't':
        out.push_back('\t');
        return true;
      case 'n':
        out.push_back('\n');
        return true;
      case 'f':
        out.push_back('\f');
        return true;
      case 'r':
        out.push_back('\r');
        return true;
      case '"':
        out.push_back('"');
        return true;
      case '\\':
        out.push_back('\\');
        return true;
      case 'u':
      case 'U': {
        uint32_t cp = 0;
        if (!parse_hex_digits(c == 'u' ? 4 : 8, cp)) return false;
        if (!append_utf8(out, cp)) return syntax_fail();
        return true;
      }
      default:
        return syntax_fail();
    }
  }

  bool consume_closing_quotes(char quote, size_t& extra_quotes) {
    if (!starts_with(std::string(3, quote))) return false;
    advance();
    advance();
    advance();
    extra_quotes = 0;
    while (peek() == quote && extra_quotes < 2) {
      ++extra_quotes;
      advance();
    }
    return true;
  }

  static bool is_control_basic_char(char c) {
    return static_cast<unsigned char>(c) < 0x20 && c != '\t';
  }

  bool consume_multiline_closing(std::string& out, char quote) {
    if (!starts_with(std::string(3, quote))) return false;
    size_t extra = 0;
    consume_closing_quotes(quote, extra);
    for (size_t i = 0; i < extra; ++i) out.push_back(quote);
    return true;
  }

  void skip_line_continuation_whitespace() {
    while (!eof() && (is_space(peek()) || is_newline(peek()))) {
      if (is_newline(peek()))
        consume_newline();
      else
        advance();
    }
  }

  bool parse_multiline_backslash(std::string& out) {
    size_t saved_pos = pos_;
    size_t saved_line = line_;
    size_t saved_column = column_;
    advance();
    skip_horizontal_ws();
    if (is_newline(peek())) {
      consume_newline();
      skip_line_continuation_whitespace();
      return true;
    }
    pos_ = saved_pos;
    line_ = saved_line;
    column_ = saved_column;
    advance();
    return parse_escape(out);
  }

  bool parse_multiline_basic_string(std::string& out) {
    advance();
    advance();
    advance();
    if (is_newline(peek())) consume_newline();
    while (!eof()) {
      if (consume_multiline_closing(out, '"')) return true;
      char c = peek();
      if (c == '\\') {
        if (!parse_multiline_backslash(out)) return false;
        continue;
      }
      if (is_newline(c)) {
        consume_newline();
        out.push_back('\n');
        continue;
      }
      if (is_control_basic_char(c)) return syntax_fail();
      out.push_back(c);
      advance();
    }
    return syntax_fail();
  }

  bool parse_single_basic_string(std::string& out) {
    if (peek() != '"') return syntax_fail();
    advance();
    while (!eof()) {
      char c = peek();
      if (c == '"') {
        advance();
        return true;
      }
      if (is_newline(c) || is_control_basic_char(c)) return syntax_fail();
      if (c == '\\') {
        advance();
        if (!parse_escape(out)) return false;
        continue;
      }
      out.push_back(c);
      advance();
    }
    return syntax_fail();
  }

  bool parse_basic_string(std::string& out, bool allow_multiline) {
    if (allow_multiline && starts_with(R"(""")"))
      return parse_multiline_basic_string(out);
    return parse_single_basic_string(out);
  }

  bool parse_multiline_literal_string(std::string& out) {
    advance();
    advance();
    advance();
    if (is_newline(peek())) consume_newline();
    while (!eof()) {
      if (consume_multiline_closing(out, '\'')) return true;
      char c = peek();
      if (is_newline(c)) {
        consume_newline();
        out.push_back('\n');
        continue;
      }
      out.push_back(c);
      advance();
    }
    return syntax_fail();
  }

  bool parse_single_literal_string(std::string& out) {
    if (peek() != '\'') return syntax_fail();
    advance();
    while (!eof()) {
      char c = peek();
      if (c == '\'') {
        advance();
        return true;
      }
      if (is_newline(c)) return syntax_fail();
      out.push_back(c);
      advance();
    }
    return syntax_fail();
  }

  bool parse_literal_string(std::string& out, bool allow_multiline) {
    if (allow_multiline && starts_with("'''"))
      return parse_multiline_literal_string(out);
    return parse_single_literal_string(out);
  }

  bool parse_array(TomlValue& value) {
    advance();  // [
    value.kind = TomlKind::Array;
    while (true) {
      skip_ws_comments_newlines();
      if (peek() == ']') {
        advance();
        return true;
      }
      if (eof()) return syntax_fail();
      TomlValue item;
      if (!parse_value(item)) return false;
      value.array_values.push_back(std::move(item));
      skip_ws_comments_newlines();
      if (peek() == ',') {
        advance();
        continue;
      }
      if (peek() == ']') {
        advance();
        return true;
      }
      return syntax_fail();
    }
  }

  static bool inline_table_key_is_duplicate(
    const std::vector<std::string>& keys,
    const std::set<std::vector<std::string>>& inline_keys,
    const std::set<std::vector<std::string>>& inline_tables) {
    if (inline_keys.contains(keys) || inline_tables.contains(keys)) return true;
    for (const auto& existing : inline_keys) {
      if (is_proper_prefix(keys, existing) || is_proper_prefix(existing, keys))
        return true;
    }
    for (size_t len = 1; len < keys.size(); ++len) {
      if (inline_keys.contains(prefix_path(keys, len))) return true;
    }
    return false;
  }

  bool parse_inline_table_entry(
    TomlValue& value, std::set<std::vector<std::string>>& inline_keys,
    std::set<std::vector<std::string>>& inline_tables) {
    skip_horizontal_ws();
    SourceLocation key_loc{.line = line_, .column = column_};
    std::vector<std::string> keys;
    if (!parse_key_path(keys)) return false;
    const std::string key_display = display_key_path(keys);
    if (inline_table_key_is_duplicate(keys, inline_keys, inline_tables))
      return fail_with(key_loc,
                       "duplicate inline table key \"" + key_display + "\"");
    skip_horizontal_ws();
    if (!consume('=')) return syntax_fail();
    skip_horizontal_ws();
    TomlValue item;
    if (!parse_value(item)) return false;
    for (size_t len = 1; len < keys.size(); ++len)
      inline_tables.insert(prefix_path(keys, len));
    inline_keys.insert(keys);
    value.table_values[key_display] = std::move(item);
    return true;
  }

  bool parse_inline_table(TomlValue& value) {
    advance();  // {
    value.kind = TomlKind::Table;
    std::set<std::vector<std::string>> inline_keys;
    std::set<std::vector<std::string>> inline_tables;
    while (true) {
      skip_horizontal_ws();
      if (peek() == '}') {
        advance();
        return true;
      }
      if (eof()) return syntax_fail();
      if (!parse_inline_table_entry(value, inline_keys, inline_tables))
        return false;
      skip_horizontal_ws();
      if (peek() == ',') {
        advance();
        continue;
      }
      if (peek() == '}') {
        advance();
        return true;
      }
      return syntax_fail();
    }
  }

  bool parse_value(TomlValue& value) {
    value.loc = SourceLocation{.line = line_, .column = column_};
    char c = peek();
    if (c == '"') {
      value.kind = TomlKind::String;
      return parse_basic_string(value.string_value, true);
    }
    if (c == '\'') {
      value.kind = TomlKind::String;
      return parse_literal_string(value.string_value, true);
    }
    if (c == '[') return parse_array(value);
    if (c == '{') return parse_inline_table(value);
    return parse_bare_value(value);
  }

  [[nodiscard]] bool is_value_delimiter(char c) const {
    return eof() || is_space(c) || is_newline(c) || c == ',' || c == ']' ||
           c == '}' || c == '#';
  }

  static bool valid_underscores(const std::string& s, size_t begin,
                                size_t end) {
    if (begin >= end) return false;
    if (s[begin] == '_' || s[end - 1] == '_') return false;
    for (size_t i = begin; i < end; ++i) {
      if (s[i] == '_') {
        if (i == begin || i + 1 >= end) return false;
        if (!std::isxdigit(static_cast<unsigned char>(s[i - 1])) ||
            !std::isxdigit(static_cast<unsigned char>(s[i + 1])))
          return false;
      }
    }
    return true;
  }

  static bool valid_decimal_underscores(const std::string& s, size_t begin,
                                        size_t end) {
    if (begin >= end) return false;
    if (s[begin] == '_' || s[end - 1] == '_') return false;
    for (size_t i = begin; i < end; ++i) {
      if (s[i] == '_') {
        if (i == begin || i + 1 >= end) return false;
        if (!std::isdigit(static_cast<unsigned char>(s[i - 1])) ||
            !std::isdigit(static_cast<unsigned char>(s[i + 1])))
          return false;
      }
    }
    return true;
  }

  static bool parse_integer_sign(const std::string& tok, size_t& i,
                                 bool& negative) {
    negative = false;
    if (i < tok.size() && (tok[i] == '+' || tok[i] == '-')) {
      negative = tok[i] == '-';
      ++i;
    }
    return i < tok.size();
  }

  static bool valid_decimal_digits(const std::string& tok, size_t begin,
                                   size_t& digit_count) {
    digit_count = 0;
    for (size_t j = begin; j < tok.size(); ++j) {
      if (tok[j] == '_') continue;
      if (!std::isdigit(static_cast<unsigned char>(tok[j]))) return false;
      ++digit_count;
    }
    return digit_count > 0;
  }

  static bool accumulate_decimal_magnitude(const std::string& tok, size_t begin,
                                           unsigned long long& magnitude) {
    magnitude = 0;
    for (size_t j = begin; j < tok.size(); ++j) {
      if (tok[j] == '_') continue;
      auto digit = static_cast<unsigned>(tok[j] - '0');
      if (magnitude >
          (std::numeric_limits<unsigned long long>::max() - digit) / 10)
        return false;
      magnitude = magnitude * 10 + digit;
    }
    return true;
  }

  static bool assign_signed_magnitude(bool negative,
                                      unsigned long long magnitude,
                                      long long& out) {
    constexpr auto kMaxPositive =
      static_cast<unsigned long long>(std::numeric_limits<long long>::max());
    if (negative) {
      constexpr auto kMaxNegative = kMaxPositive + 1ULL;
      if (magnitude > kMaxNegative) return false;
      if (magnitude == kMaxNegative)
        out = std::numeric_limits<long long>::min();
      else
        out = -static_cast<long long>(magnitude);
      return true;
    }
    if (magnitude > kMaxPositive) return false;
    out = static_cast<long long>(magnitude);
    return true;
  }

  bool parse_decimal_integer(const std::string& tok, long long& out) const {
    size_t i = 0;
    bool negative = false;
    if (!parse_integer_sign(tok, i, negative)) return false;
    if (!valid_decimal_underscores(tok, i, tok.size())) return false;
    size_t digit_count = 0;
    if (!valid_decimal_digits(tok, i, digit_count)) return false;
    if (tok[i] == '0' && digit_count > 1) return false;
    unsigned long long magnitude = 0;
    if (!accumulate_decimal_magnitude(tok, i, magnitude)) return false;
    return assign_signed_magnitude(negative, magnitude, out);
  }

  static bool radix_base_for_token(const std::string& tok, unsigned& base) {
    if (tok.size() < 3) return false;
    if (tok[0] == '0' && tok[1] == 'x')
      base = 16u;
    else if (tok[0] == '0' && tok[1] == 'o')
      base = 8u;
    else if (tok[0] == '0' && tok[1] == 'b')
      base = 2u;
    else
      return false;
    return true;
  }

  static int radix_digit_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  }

  static bool accumulate_radix_digits(const std::string& tok, size_t prefix,
                                      unsigned base,
                                      unsigned long long& magnitude) {
    magnitude = 0;
    const auto max_positive =
      static_cast<unsigned long long>(std::numeric_limits<long long>::max());
    for (size_t i = prefix; i < tok.size(); ++i) {
      char c = tok[i];
      if (c == '_') continue;
      const int raw_digit = radix_digit_value(c);
      if (raw_digit < 0) return false;
      const auto digit = static_cast<unsigned>(raw_digit);
      if (digit >= base) return false;
      if (magnitude >
          (max_positive - static_cast<unsigned long long>(digit)) / base)
        return false;
      magnitude = magnitude * static_cast<unsigned long long>(base) + digit;
    }
    return true;
  }

  bool parse_radix_integer(const std::string& tok, long long& out) const {
    const size_t prefix = 2;
    unsigned base = 10u;
    if (!radix_base_for_token(tok, base)) return false;
    if (!valid_underscores(tok, prefix, tok.size())) return false;
    unsigned long long magnitude = 0;
    if (!accumulate_radix_digits(tok, prefix, base, magnitude)) return false;
    out = static_cast<long long>(magnitude);
    return true;
  }

  static size_t scan_decimal_digits(const std::string& tok, size_t i) {
    while (i < tok.size() &&
           (std::isdigit(static_cast<unsigned char>(tok[i])) || tok[i] == '_'))
      ++i;
    return i;
  }

  static bool is_sign_char(char c) { return c == '+' || c == '-'; }

  static bool scan_valid_decimal_part(const std::string& tok, size_t& i) {
    const size_t begin = i;
    i = scan_decimal_digits(tok, i);
    return valid_decimal_underscores(tok, begin, i);
  }

  static bool parse_float_fraction(const std::string& tok, size_t& i,
                                   bool& found) {
    found = false;
    if (i >= tok.size() || tok[i] != '.') return true;
    found = true;
    ++i;
    return scan_valid_decimal_part(tok, i);
  }

  static bool parse_float_exponent(const std::string& tok, size_t& i,
                                   bool& found) {
    found = false;
    if (i >= tok.size() || (tok[i] != 'e' && tok[i] != 'E')) return true;
    found = true;
    ++i;
    if (i < tok.size() && is_sign_char(tok[i])) ++i;
    return scan_valid_decimal_part(tok, i);
  }

  [[nodiscard]] bool validate_float(const std::string& tok) const {
    size_t i = 0;
    if (i < tok.size() && is_sign_char(tok[i])) ++i;
    if (!scan_valid_decimal_part(tok, i)) return false;
    bool has_fraction = false;
    if (!parse_float_fraction(tok, i, has_fraction)) return false;
    bool has_exponent = false;
    if (!parse_float_exponent(tok, i, has_exponent)) return false;
    return (has_fraction || has_exponent) && i == tok.size();
  }

  [[nodiscard]] bool looks_like_datetime(const std::string& tok) const {
    if (tok.empty() || !std::isdigit(static_cast<unsigned char>(tok[0])))
      return false;
    if (tok.find(':') != std::string::npos) return true;
    if (tok.size() >= 10 && tok[4] == '-' && tok[7] == '-') return true;
    return false;
  }

  [[nodiscard]] bool validate_datetime(const std::string& tok) const {
    for (char c : tok) {
      auto uc = static_cast<unsigned char>(c);
      if (std::isalnum(uc) == 0 && c != '-' && c != '+' && c != ':' &&
          c != '.' && c != ' ' && c != '_')
        return false;
    }
    return !tok.empty();
  }

  static bool is_special_float_token(const std::string& tok) {
    return tok == "inf" || tok == "+inf" || tok == "-inf" || tok == "nan" ||
           tok == "+nan" || tok == "-nan";
  }

  static bool is_radix_prefix_token(const std::string& tok) {
    return tok.size() >= 2 && tok[0] == '0' &&
           (tok[1] == 'x' || tok[1] == 'o' || tok[1] == 'b');
  }

  static bool looks_like_float_token(const std::string& tok) {
    return tok.find('.') != std::string::npos ||
           tok.find('e') != std::string::npos ||
           tok.find('E') != std::string::npos;
  }

  bool parse_datetime_token(const std::string& tok, TomlValue& value,
                            SourceLocation loc) {
    if (!validate_datetime(tok)) return syntax_fail(loc);
    value.kind = TomlKind::Datetime;
    value.string_value = tok;
    return true;
  }

  bool parse_radix_token(const std::string& tok, TomlValue& value,
                         SourceLocation loc) {
    value.kind = TomlKind::Integer;
    if (!parse_radix_integer(tok, value.integer_value)) return syntax_fail(loc);
    return true;
  }

  bool parse_float_token(const std::string& tok, TomlValue& value,
                         SourceLocation loc) {
    value.kind = TomlKind::Float;
    if (!validate_float(tok)) return syntax_fail(loc);
    return true;
  }

  bool parse_bare_value(TomlValue& value) {
    size_t start = pos_;
    SourceLocation loc{.line = line_, .column = column_};
    while (!is_value_delimiter(peek())) advance();
    string tok(text_.substr(start, pos_ - start));
    if (tok.empty()) return syntax_fail(loc);
    if (tok == "true" || tok == "false") {
      value.kind = TomlKind::Bool;
      value.bool_value = tok == "true";
      return true;
    }
    if (is_special_float_token(tok)) {
      value.kind = TomlKind::Float;
      return true;
    }
    if (looks_like_datetime(tok)) return parse_datetime_token(tok, value, loc);
    if (is_radix_prefix_token(tok)) return parse_radix_token(tok, value, loc);
    if (looks_like_float_token(tok)) return parse_float_token(tok, value, loc);
    value.kind = TomlKind::Integer;
    if (!parse_decimal_integer(tok, value.integer_value))
      return syntax_fail(loc);
    return true;
  }
};

bool parse_toml(std::string_view text, TomlDocument& doc, std::string& error) {
  TomlParser parser(text);
  if (!parser.parse(doc)) {
    error = "TOML syntax error at line " + std::to_string(parser.error_line()) +
            ", column " + std::to_string(parser.error_column());
    if (!parser.error_detail().empty()) error += ": " + parser.error_detail();
    return false;
  }
  return true;
}

}  // namespace config_detail
