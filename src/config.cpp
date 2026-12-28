#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "../include/cli_helpers.h"
#include "../include/compatibility.h"
#include "../include/config.h"
#include "../include/gsg.h"
#include "../include/languages.h"

using std::string;

namespace {

namespace fs = std::filesystem;

struct SourceLocation {
  size_t line = 1;
  size_t column = 1;
};

enum class TomlKind : std::uint8_t {
  String,
  Integer,
  Float,
  Bool,
  Array,
  Table,
  Datetime,
};

struct TomlValue {
  TomlKind kind = TomlKind::String;
  std::string string_value;
  long long integer_value = 0;
  bool bool_value = false;
  std::vector<TomlValue> array_values;
  std::map<std::string, TomlValue> table_values;
  SourceLocation loc{};
};

struct TomlEntry {
  std::vector<std::string> path;
  TomlValue value;
};

struct TomlDocument {
  std::vector<TomlEntry> entries;
  std::vector<std::vector<std::string>> tables;
};

static inline bool is_space(char c) { return c == ' ' || c == '\t'; }

static inline bool is_newline(char c) { return c == '\n' || c == '\r'; }

static inline string to_lower(string s) {
  for (char& c : s)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

static string normalize_key(const string& key) {
  string out = to_lower(key);
  std::ranges::replace(out, '-', '_');
  return out;
}

static inline string trim(string s) {
  size_t begin = 0;
  while (begin < s.size() && std::isspace(static_cast<unsigned char>(s[begin])))
    ++begin;
  size_t end = s.size();
  while (end > begin && std::isspace(static_cast<unsigned char>(s[end - 1])))
    --end;
  return s.substr(begin, end - begin);
}

static std::vector<string> split_csv(const string& s) {
  std::vector<string> out;
  size_t start = 0;
  while (start <= s.size()) {
    size_t comma = s.find(',', start);
    string tok =
      s.substr(start, comma == string::npos ? string::npos : (comma - start));
    tok = trim(tok);
    if (!tok.empty()) out.push_back(tok);
    if (comma == string::npos) break;
    start = comma + 1;
  }
  return out;
}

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

static bool valid_utf8(std::string_view s) {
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

static bool parse_toml(std::string_view text, TomlDocument& doc,
                       std::string& error) {
  TomlParser parser(text);
  if (!parser.parse(doc)) {
    error = "TOML syntax error at line " + std::to_string(parser.error_line()) +
            ", column " + std::to_string(parser.error_column());
    if (!parser.error_detail().empty()) error += ": " + parser.error_detail();
    return false;
  }
  return true;
}

static bool is_pyproject_path(const std::vector<std::string>& path) {
  return path.size() >= 2 && path[0] == compatibility::kPyprojectTool &&
         path[1] == compatibility::kName;
}

static bool has_pyproject_section(const TomlDocument& doc) {
  for (const auto& table : doc.tables)
    if (is_pyproject_path(table)) return true;
  for (const auto& entry : doc.entries)
    if (is_pyproject_path(entry.path)) return true;
  return false;
}

static bool invalid_value(std::string& error, const std::string& key,
                          SourceLocation loc) {
  error = "invalid value for \"" + key + "\" at line " +
          std::to_string(loc.line) + ", column " + std::to_string(loc.column);
  return false;
}

static bool read_string(const TomlValue& value, std::string& out,
                        std::string& error, const std::string& key) {
  if (value.kind != TomlKind::String)
    return invalid_value(error, key, value.loc);
  out = value.string_value;
  return true;
}

static bool read_bool(const TomlValue& value, bool& out, std::string& error,
                      const std::string& key) {
  if (value.kind != TomlKind::Bool) return invalid_value(error, key, value.loc);
  out = value.bool_value;
  return true;
}

static bool read_nonnegative_int(const TomlValue& value, int& out,
                                 std::string& error, const std::string& key) {
  if (value.kind != TomlKind::Integer || value.integer_value < 0 ||
      value.integer_value > std::numeric_limits<int>::max())
    return invalid_value(error, key, value.loc);
  out = static_cast<int>(value.integer_value);
  return true;
}

static bool read_string_or_list(const TomlValue& value,
                                std::vector<std::string>& out,
                                std::string& error, const std::string& key) {
  if (value.kind == TomlKind::String) {
    out.push_back(value.string_value);
    return true;
  }
  if (value.kind != TomlKind::Array)
    return invalid_value(error, key, value.loc);
  for (const auto& item : value.array_values) {
    if (item.kind != TomlKind::String)
      return invalid_value(error, key, item.loc);
    out.push_back(item.string_value);
  }
  return true;
}

static bool read_string_list_or_csv(const TomlValue& value,
                                    std::vector<std::string>& out,
                                    std::string& error,
                                    const std::string& key) {
  if (value.kind == TomlKind::String) {
    for (auto& token : split_csv(value.string_value))
      out.push_back(std::move(token));
    return true;
  }
  return read_string_or_list(value, out, error, key);
}

static bool read_bool_setting(const TomlValue& value, bool& target,
                              std::string& error, const std::string& label) {
  bool parsed = false;
  if (!read_bool(value, parsed, error, label)) return false;
  target = parsed;
  return true;
}

static bool read_lsp_diagnostic_range(const TomlValue& value, LspSettings& lsp,
                                      std::string& error,
                                      const std::string& label) {
  string text;
  if (!read_string(value, text, error, label)) return false;
  const string lower = to_lower(text);
  if (lower == "name")
    lsp.diagnostic_range = LspDiagnosticRange::Name;
  else if (lower == "function")
    lsp.diagnostic_range = LspDiagnosticRange::Function;
  else
    return invalid_value(error, label, value.loc);
  return true;
}

static bool validate_lsp_choice(const TomlValue& value,
                                const std::string& label, std::string& error,
                                std::initializer_list<const char*> allowed) {
  string text;
  if (!read_string(value, text, error, label)) return false;
  const string lower = to_lower(text);
  for (const char* choice : allowed) {
    if (lower == choice) return true;
  }
  return invalid_value(error, label, value.loc);
}

static bool apply_lsp_entry(const std::string& raw_key, const TomlValue& value,
                            LspSettings& lsp, std::string& error) {
  const string key = normalize_key(raw_key);
  const std::string label = "lsp." + raw_key;
  if (key == "diagnostics")
    return read_bool_setting(value, lsp.diagnostics, error, label);
  if (key == "diagnostic_range")
    return read_lsp_diagnostic_range(value, lsp, error, label);
  if (key == "workspace_diagnostics")
    return read_bool_setting(value, lsp.workspace_diagnostics, error, label);
  if (key == "inlay_hints")
    return validate_lsp_choice(value, label, error,
                               {"always", "threshold", "never"});
  if (key == "per_line_hints") {
    bool ignored = false;
    return read_bool(value, ignored, error, label);
  }
  if (key == "hover")
    return validate_lsp_choice(value, label, error,
                               {"signature", "function", "never"});
  return true;
}

enum class KeyApplyResult : std::uint8_t { NotHandled, Ok, Error };

KeyApplyResult key_result(bool ok) {
  return ok ? KeyApplyResult::Ok : KeyApplyResult::Error;
}

bool assign_bool_key(const TomlValue& value, bool& target, bool& present,
                     std::string& error, const std::string& raw_key) {
  bool parsed = false;
  if (!read_bool(value, parsed, error, raw_key)) return false;
  target = parsed;
  present = true;
  return true;
}

bool assign_nonnegative_int_key(const TomlValue& value, int& target,
                                bool& present, std::string& error,
                                const std::string& raw_key) {
  int parsed = 0;
  if (!read_nonnegative_int(value, parsed, error, raw_key)) return false;
  target = parsed;
  present = true;
  return true;
}

bool assign_csv_list_key(const TomlValue& value, std::vector<string>& target,
                         bool& present, std::string& error,
                         const std::string& raw_key) {
  std::vector<string> values;
  if (!read_string_list_or_csv(value, values, error, raw_key)) return false;
  target = std::move(values);
  present = true;
  return true;
}

KeyApplyResult apply_path_and_width_keys(const string& key,
                                         const std::string& raw_key,
                                         const TomlValue& value,
                                         LoadedConfig& cfg,
                                         std::string& error) {
  if (key == "paths")
    return key_result(assign_csv_list_key(value, cfg.args.paths,
                                          cfg.present.paths, error, raw_key));
  if (key == "exclude" || key == "excludes")
    return key_result(assign_csv_list_key(
      value, cfg.args.excludes, cfg.present.excludes, error, raw_key));
  if (key == "max_fn_width" || key == "max_function_width")
    return key_result(
      assign_nonnegative_int_key(value, cfg.args.max_function_width,
                                 cfg.present.max_fn_width, error, raw_key));
  return KeyApplyResult::NotHandled;
}

KeyApplyResult apply_basic_flag_keys(const string& key,
                                     const std::string& raw_key,
                                     const TomlValue& value, LoadedConfig& cfg,
                                     std::string& error) {
  if (key == "max_complexity" || key == "max_complexity_allowed")
    return key_result(
      assign_nonnegative_int_key(value, cfg.args.max_complexity_allowed,
                                 cfg.present.max_complexity, error, raw_key));
  if (key == "quiet")
    return key_result(assign_bool_key(value, cfg.args.quiet, cfg.present.quiet,
                                      error, raw_key));
  if (key == "ignore_complexity")
    return key_result(assign_bool_key(value, cfg.args.ignore_complexity,
                                      cfg.present.ignore_complexity, error,
                                      raw_key));
  if (key == "check_script")
    return key_result(assign_bool_key(
      value, cfg.args.check_script, cfg.present.check_script, error, raw_key));
  if (key == "output_csv")
    return key_result(assign_bool_key(value, cfg.args.output_csv,
                                      cfg.present.output_csv, error, raw_key));
  if (key == "output_json")
    return key_result(assign_bool_key(value, cfg.args.output_json,
                                      cfg.present.output_json, error, raw_key));
  return KeyApplyResult::NotHandled;
}

KeyApplyResult apply_simple_bool_keys(const string& key,
                                      const std::string& raw_key,
                                      const TomlValue& value, LoadedConfig& cfg,
                                      std::string& error) {
  if (key == "snapshot_create")
    return key_result(assign_bool_key(value, cfg.args.snapshot_create,
                                      cfg.present.snapshot_create, error,
                                      raw_key));
  if (key == "snapshot_ignore")
    return key_result(assign_bool_key(value, cfg.args.snapshot_ignore,
                                      cfg.present.snapshot_ignore, error,
                                      raw_key));
  if (key == "failed")
    return key_result(assign_bool_key(value, cfg.args.failed,
                                      cfg.present.failed, error, raw_key));
  if (key == "no_ignore")
    return key_result(assign_bool_key(value, cfg.args.no_ignore,
                                      cfg.present.no_ignore, error, raw_key));
  if (key == "report_ignored")
    return key_result(assign_bool_key(value, cfg.args.report_ignored,
                                      cfg.present.report_ignored, error,
                                      raw_key));
  if (key == "force_exclude")
    return key_result(assign_bool_key(value, cfg.args.force_exclude,
                                      cfg.present.force_exclude, error,
                                      raw_key));
  if (key == "plain") {
    bool ignored = false;
    return key_result(read_bool(value, ignored, error, raw_key));
  }
  return KeyApplyResult::NotHandled;
}

bool parse_detail_setting(const TomlValue& value, const std::string& raw_key,
                          LoadedConfig& cfg, std::string& error) {
  string text;
  if (!read_string(value, text, error, raw_key)) return false;
  const string lower = to_lower(text);
  if (lower == "low")
    cfg.args.detail = LOW;
  else if (lower == "normal")
    cfg.args.detail = NORMAL;
  else
    return invalid_value(error, raw_key, value.loc);
  cfg.present.detail = true;
  return true;
}

bool parse_sort_setting(const TomlValue& value, const std::string& raw_key,
                        LoadedConfig& cfg, std::string& error) {
  string text;
  if (!read_string(value, text, error, raw_key)) return false;
  const string lower = to_lower(text);
  if (lower == "asc")
    cfg.args.sort = ASC;
  else if (lower == "desc")
    cfg.args.sort = DESC;
  else if (lower == "name" || lower == "file_name")
    cfg.args.sort = NAME;
  else
    return invalid_value(error, raw_key, value.loc);
  cfg.present.sort = true;
  return true;
}

bool parse_color_setting(const TomlValue& value, const std::string& raw_key,
                         LoadedConfig& cfg, std::string& error) {
  string text;
  if (!read_string(value, text, error, raw_key)) return false;
  const string lower = to_lower(text);
  if (lower == "auto")
    cfg.args.color = ColorMode::Auto;
  else if (lower == "yes")
    cfg.args.color = ColorMode::Yes;
  else if (lower == "no")
    cfg.args.color = ColorMode::No;
  else
    return invalid_value(error, raw_key, value.loc);
  cfg.present.color = true;
  return true;
}

KeyApplyResult apply_mode_keys(const string& key, const std::string& raw_key,
                               const TomlValue& value, LoadedConfig& cfg,
                               std::string& error) {
  if (key == "detail")
    return key_result(parse_detail_setting(value, raw_key, cfg, error));
  if (key == "sort")
    return key_result(parse_sort_setting(value, raw_key, cfg, error));
  if (key == "color")
    return key_result(parse_color_setting(value, raw_key, cfg, error));
  return KeyApplyResult::NotHandled;
}

bool apply_language_key(const std::string& raw_key, const TomlValue& value,
                        LoadedConfig& cfg, std::string& error) {
  std::vector<string> tokens;
  if (!read_string_list_or_csv(value, tokens, error, raw_key)) return false;
  std::vector<Language> languages;
  for (const auto& token : tokens) {
    if (token.empty()) return invalid_value(error, raw_key, value.loc);
    Language lang = language_from_token(token);
    if (lang == Language::Unknown)
      return invalid_value(error, raw_key, value.loc);
    if (std::ranges::find(languages, lang) == languages.end())
      languages.push_back(lang);
  }
  cfg.args.languages = std::move(languages);
  cfg.present.languages = !cfg.args.languages.empty();
  return true;
}

bool apply_select_ignore_key(const string& key, const std::string& raw_key,
                             const TomlValue& value, LoadedConfig& cfg,
                             std::string& error) {
  std::vector<string> values;
  if (!read_string_or_list(value, values, error, raw_key)) return false;
  if (key == "select") {
    cfg.args.select = std::move(values);
    cfg.present.select = true;
  } else {
    cfg.args.ignore = std::move(values);
    cfg.present.ignore = true;
  }
  return true;
}

bool parse_output_format_value(const string& raw_format,
                               const std::string& raw_key,
                               const TomlValue& value, std::string& error,
                               bool& csv, bool& json,
                               std::vector<OutputFormat>& parsed_formats) {
  string format = to_lower(raw_format);
  if (format == "csv") {
    csv = true;
    parsed_formats.push_back(OutputFormat::Csv);
    return true;
  }
  if (format == "json") {
    json = true;
    parsed_formats.push_back(OutputFormat::Json);
    return true;
  }
  if (format == "gitlab") {
    parsed_formats.push_back(OutputFormat::Gitlab);
    return true;
  }
  if (format == "sarif") {
    parsed_formats.push_back(OutputFormat::Sarif);
    return true;
  }
  return invalid_value(error, raw_key, value.loc);
}

bool apply_output_format_key(const std::string& raw_key, const TomlValue& value,
                             LoadedConfig& cfg, std::string& error) {
  std::vector<string> formats;
  if (!read_string_or_list(value, formats, error, raw_key)) return false;
  std::vector<OutputFormat> parsed_formats;
  bool csv = false;
  bool json = false;
  for (const auto& raw_format : formats) {
    if (!parse_output_format_value(raw_format, raw_key, value, error, csv, json,
                                   parsed_formats))
      return false;
  }
  cfg.args.output_formats = std::move(parsed_formats);
  cfg.args.output_csv = csv;
  cfg.args.output_json = json;
  cfg.present.output_csv = true;
  cfg.present.output_json = true;
  cfg.present.output_formats = true;
  return true;
}

bool apply_output_key(const std::string& raw_key, const TomlValue& value,
                      LoadedConfig& cfg, std::string& error) {
  string text;
  if (!read_string(value, text, error, raw_key)) return false;
  cfg.output = std::move(text);
  return true;
}

KeyApplyResult apply_cache_dir_key(const string& key, const TomlValue& value,
                                   LoadedConfig& cfg) {
  if (key != "cache_dir") return KeyApplyResult::NotHandled;
  if (value.kind != TomlKind::String) {
    cfg.cache_dir.reset();
    cfg.cache_dir_not_string = true;
    return KeyApplyResult::Ok;
  }
  cfg.cache_dir_not_string = false;
  cfg.cache_dir = value.string_value;
  return KeyApplyResult::Ok;
}

bool apply_lsp_table_key(const std::string& raw_key, const TomlValue& value,
                         LoadedConfig& cfg, std::string& error) {
  if (value.kind != TomlKind::Table)
    return invalid_value(error, raw_key, value.loc);
  for (const auto& [name, item] : value.table_values) {
    if (!apply_lsp_entry(name, item, cfg.lsp, error)) return false;
  }
  return true;
}

bool apply_diff_table_key(const std::string& raw_key, const TomlValue& value,
                          LoadedConfig& cfg, std::string& error) {
  if (value.kind != TomlKind::Table)
    return invalid_value(error, raw_key, value.loc);
  for (const auto& [name, item] : value.table_values) {
    const string nested = normalize_key(name);
    if (nested == "branch") {
      string text;
      if (!read_string(item, text, error, "branch")) return false;
      cfg.diff_branch = std::move(text);
    } else if (nested == "staged") {
      bool parsed = false;
      if (!read_bool(item, parsed, error, "staged")) return false;
      cfg.diff_staged = parsed;
    }
  }
  return true;
}

KeyApplyResult apply_table_keys(const string& key, const std::string& raw_key,
                                const TomlValue& value, LoadedConfig& cfg,
                                std::string& error) {
  if (key == "cache_dir") return apply_cache_dir_key(key, value, cfg);
  if (key == "lsp")
    return key_result(apply_lsp_table_key(raw_key, value, cfg, error));
  if (key == "diff")
    return key_result(apply_diff_table_key(raw_key, value, cfg, error));
  return KeyApplyResult::NotHandled;
}

KeyApplyResult apply_list_and_output_keys(const string& key,
                                          const std::string& raw_key,
                                          const TomlValue& value,
                                          LoadedConfig& cfg,
                                          std::string& error) {
  if (key == "lang" || key == "languages")
    return key_result(apply_language_key(raw_key, value, cfg, error));
  if (key == "select" || key == "ignore")
    return key_result(apply_select_ignore_key(key, raw_key, value, cfg, error));
  if (key == "output_format")
    return key_result(apply_output_format_key(raw_key, value, cfg, error));
  if (key == "output")
    return key_result(apply_output_key(raw_key, value, cfg, error));
  return KeyApplyResult::NotHandled;
}

static bool apply_top_level_key(const std::string& raw_key,
                                const TomlValue& value, LoadedConfig& cfg,
                                std::string& error) {
  const string key = normalize_key(raw_key);
  KeyApplyResult result =
    apply_path_and_width_keys(key, raw_key, value, cfg, error);
  if (result != KeyApplyResult::NotHandled) return result == KeyApplyResult::Ok;
  result = apply_basic_flag_keys(key, raw_key, value, cfg, error);
  if (result != KeyApplyResult::NotHandled) return result == KeyApplyResult::Ok;
  result = apply_simple_bool_keys(key, raw_key, value, cfg, error);
  if (result != KeyApplyResult::NotHandled) return result == KeyApplyResult::Ok;
  result = apply_mode_keys(key, raw_key, value, cfg, error);
  if (result != KeyApplyResult::NotHandled) return result == KeyApplyResult::Ok;
  result = apply_list_and_output_keys(key, raw_key, value, cfg, error);
  if (result != KeyApplyResult::NotHandled) return result == KeyApplyResult::Ok;
  result = apply_table_keys(key, raw_key, value, cfg, error);
  if (result != KeyApplyResult::NotHandled) return result == KeyApplyResult::Ok;
  return true;
}

static bool apply_nested_key(const std::vector<std::string>& effective,
                             const TomlValue& value, LoadedConfig& cfg,
                             std::string& error) {
  if (effective.size() != 2) return true;
  const string section = normalize_key(effective[0]);
  if (section == "lsp")
    return apply_lsp_entry(effective[1], value, cfg.lsp, error);
  if (section != "diff") return true;
  const string key = normalize_key(effective[1]);
  if (key == "branch") {
    string text;
    if (!read_string(value, text, error, effective[0] + "." + effective[1]))
      return false;
    cfg.diff_branch = std::move(text);
  } else if (key == "staged") {
    bool parsed = false;
    if (!read_bool(value, parsed, error, effective[0] + "." + effective[1]))
      return false;
    cfg.diff_staged = parsed;
  }
  return true;
}

static bool apply_pyproject_tool_table(const TomlValue& value,
                                       LoadedConfig& cfg, std::string& error) {
  if (value.kind != TomlKind::Table) {
    error = std::string("invalid value for \"") +
            compatibility::kPyprojectSection + "\" at line " +
            std::to_string(value.loc.line) + ", column " +
            std::to_string(value.loc.column);
    return false;
  }
  for (const auto& [name, item] : value.table_values) {
    if (!apply_top_level_key(name, item, cfg, error)) return false;
  }
  return true;
}

static bool apply_document_entry(const TomlEntry& entry, ConfigFileKind kind,
                                 LoadedConfig& cfg, std::string& error) {
  if (kind == ConfigFileKind::PyprojectToml && !is_pyproject_path(entry.path))
    return true;
  std::vector<std::string> effective = entry.path;
  if (kind == ConfigFileKind::PyprojectToml) {
    effective.assign(entry.path.begin() + 2, entry.path.end());
    if (effective.empty())
      return apply_pyproject_tool_table(entry.value, cfg, error);
  }
  if (effective.empty()) return true;
  if (effective.size() == 1)
    return apply_top_level_key(effective[0], entry.value, cfg, error);
  return apply_nested_key(effective, entry.value, cfg, error);
}

static bool apply_config_document(const TomlDocument& doc, ConfigFileKind kind,
                                  LoadedConfig& cfg, std::string& error) {
  for (const auto& entry : doc.entries) {
    if (!apply_document_entry(entry, kind, cfg, error)) return false;
  }
  return true;
}

static fs::path normalize_path(fs::path path) {
  path = path.lexically_normal();
  while (path.has_parent_path() && path.filename().empty() &&
         path != path.root_path())
    path = path.parent_path();
  return path;
}

static bool is_path_within_components(const fs::path& root,
                                      const fs::path& candidate) {
  auto root_it = root.begin();
  auto cand_it = candidate.begin();
  for (; root_it != root.end(); ++root_it, ++cand_it) {
    if (cand_it == candidate.end() || *root_it != *cand_it) return false;
  }
  return true;
}

static fs::path resolve_joined_candidate(const fs::path& normalized_root,
                                         const fs::path& candidate_input) {
  if (candidate_input.is_absolute()) return normalize_path(candidate_input);
  return normalize_path(normalized_root / candidate_input);
}

static bool find_existing_ancestor(const fs::path& joined, fs::path& existing) {
  existing = joined;
  while (true) {
    std::error_code status_ec;
    fs::file_status status = fs::symlink_status(existing, status_ec);
    if (!status_ec && fs::exists(status)) return true;
    if (status_ec && status_ec != std::errc::no_such_file_or_directory)
      return false;
    fs::path parent = existing.parent_path();
    if (parent.empty() || parent == existing) return true;
    existing = parent;
  }
}

static bool is_within(const fs::path& root, const fs::path& candidate_input) {
  std::error_code ec;
  fs::path absolute_root = fs::absolute(root, ec);
  if (ec) return false;
  fs::path normalized_root = normalize_path(absolute_root);
  fs::path joined = resolve_joined_candidate(normalized_root, candidate_input);
  if (!is_path_within_components(normalized_root, joined)) return false;

  std::error_code root_ec;
  fs::path canonical_root = fs::canonical(normalized_root, root_ec);
  if (root_ec) return false;

  fs::path existing;
  if (!find_existing_ancestor(joined, existing)) return false;
  std::error_code canonical_ec;
  fs::path canonical_prefix = fs::canonical(existing, canonical_ec);
  if (canonical_ec) return false;
  return is_path_within_components(canonical_root, canonical_prefix);
}

static bool path_within_root(const fs::path& path,
                             const std::optional<fs::path>& root,
                             std::string& error, bool& missing) {
  if (!root.has_value()) return true;
  std::error_code ec;
  fs::path canonical_root = fs::canonical(*root, ec);
  if (ec) {
    error = "cannot resolve the project directory";
    return false;
  }
  fs::path canonical_path = fs::canonical(path, ec);
  if (ec) {
    std::error_code exists_ec;
    if (!fs::exists(path, exists_ec) || exists_ec) {
      missing = true;
      return false;
    }
    error = "cannot resolve path";
    return false;
  }
  if (!is_path_within_components(canonical_root, canonical_path)) {
    error = "resolves outside the project directory";
    return false;
  }
  return true;
}

static bool read_file_content(std::ifstream& in, std::uintmax_t size,
                              std::string& text, std::string& error) {
  text.reserve(
    static_cast<size_t>(std::min<std::uintmax_t>(size, kMaxConfigBytes)));
  std::array<char, 8192> buffer{};
  size_t total = 0;
  while (in) {
    in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    std::streamsize count = in.gcount();
    if (count <= 0) break;
    total += static_cast<size_t>(count);
    if (total > kMaxConfigBytes) {
      error = "is larger than 4 MiB";
      return false;
    }
    text.append(buffer.data(), static_cast<size_t>(count));
  }
  if (in.bad()) {
    error = "cannot be read";
    return false;
  }
  return true;
}

static bool read_bounded_file(const fs::path& path,
                              const std::optional<fs::path>& root,
                              std::string& content, std::string& error,
                              bool& missing) {
  missing = false;
  content.clear();
  if (!path_within_root(path, root, error, missing)) return false;

  std::error_code ec;
  fs::file_status status = fs::status(path, ec);
  if (ec || !fs::exists(status)) {
    missing = true;
    return false;
  }
  if (!fs::is_regular_file(status)) {
    error = "is not a regular file";
    return false;
  }

  std::uintmax_t size = fs::file_size(path, ec);
  if (ec) {
    error = "cannot read file size";
    return false;
  }
  if (size > kMaxConfigBytes) {
    error = "is larger than 4 MiB";
    return false;
  }

  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) {
    error = "cannot be opened";
    return false;
  }
  string text;
  if (!read_file_content(in, size, text, error)) return false;
  if (!valid_utf8(text)) {
    error = "is not valid UTF-8";
    return false;
  }
  content = std::move(text);
  return true;
}

enum class CandidateOutcome : std::uint8_t {
  Found,
  NoContent,
  NoSection,
  Error,
};

static CandidateOutcome load_candidate(const fs::path& display_path,
                                       const fs::path& actual_path,
                                       ConfigFileKind kind,
                                       const std::optional<fs::path>& root,
                                       LoadedConfig& out, string& message) {
  string content;
  string read_error;
  bool missing = false;
  if (!read_bounded_file(actual_path, root, content, read_error, missing)) {
    if (missing) return CandidateOutcome::NoContent;
    message = "Skipped " + display_path.string() + ": " + read_error;
    return CandidateOutcome::Error;
  }

  TomlDocument doc;
  string parse_error;
  if (!parse_toml(content, doc, parse_error)) {
    message = "Failed to parse " + display_path.string() + ": " + parse_error;
    return CandidateOutcome::Error;
  }

  if (kind == ConfigFileKind::PyprojectToml && !has_pyproject_section(doc)) {
    return CandidateOutcome::NoSection;
  }

  LoadedConfig parsed_cfg;
  parsed_cfg.loaded = true;
  parsed_cfg.source_path = display_path.string();
  string validation_error;
  if (!apply_config_document(doc, kind, parsed_cfg, validation_error)) {
    message =
      "Invalid config in " + display_path.string() + ": " + validation_error;
    return CandidateOutcome::Error;
  }
  out = std::move(parsed_cfg);
  return CandidateOutcome::Found;
}

static bool candidate_holds_settings(const fs::path& path, ConfigFileKind kind,
                                     const std::optional<fs::path>& root) {
  string content;
  string read_error;
  bool missing = false;
  if (!read_bounded_file(path, root, content, read_error, missing))
    return false;
  TomlDocument doc;
  string parse_error;
  if (!parse_toml(content, doc, parse_error)) return false;
  if (kind == ConfigFileKind::PyprojectToml && !has_pyproject_section(doc))
    return false;
  return true;
}

static std::string join_display_path(const std::string& directory,
                                     const std::string& name) {
  fs::path base = directory.empty() ? fs::path(".") : fs::path(directory);
  fs::path joined = (base / name).lexically_normal();
  return joined.string();
}

static ConfigFileKind kind_for_name(const std::string& name) {
  if (name == compatibility::kConfigToml) return ConfigFileKind::CompatToml;
  if (name == compatibility::kDotConfigToml)
    return ConfigFileKind::DotCompatToml;
  if (name == "pyproject.toml") return ConfigFileKind::PyprojectToml;
  if (name == "cognity.toml") return ConfigFileKind::CognityToml;
  return ConfigFileKind::Named;
}

static ConfigLoadResult load_explicit_config(const std::string& config_path) {
  ConfigLoadResult result;
  fs::path display(config_path.empty() ? std::string(".") : config_path);
  string file_name = display.filename().string();
  ConfigFileKind kind = file_name == "pyproject.toml"
                          ? ConfigFileKind::PyprojectToml
                          : ConfigFileKind::CompatToml;
  LoadedConfig cfg;
  string message;
  CandidateOutcome outcome =
    load_candidate(display, display, kind, std::nullopt, cfg, message);
  if (outcome == CandidateOutcome::NoContent) {
    result.error = "Config file " + display.string() + " does not exist";
    return result;
  }
  if (outcome == CandidateOutcome::NoSection) {
    result.error = display.string() + " has no [" +
                   compatibility::kPyprojectSection + "] section";
    return result;
  }
  if (outcome == CandidateOutcome::Error) {
    result.error = message;
    return result;
  }
  result.config = std::move(cfg);
  return result;
}

static size_t load_config_candidates(const std::string& invocation_directory,
                                     const fs::path& root,
                                     ConfigLoadResult& result,
                                     std::vector<ConfigCandidate>& candidates,
                                     bool compat_complexipy) {
  candidates = config_candidates(invocation_directory, compat_complexipy);
  size_t found_index = candidates.size();
  for (size_t i = 0; i < candidates.size(); ++i) {
    const auto& candidate = candidates[i];
    LoadedConfig cfg;
    string message;
    CandidateOutcome outcome =
      load_candidate(fs::path(candidate.path), fs::path(candidate.path),
                     candidate.kind, root, cfg, message);
    if (outcome == CandidateOutcome::Found) {
      result.config = std::move(cfg);
      found_index = i;
      break;
    }
    if (outcome == CandidateOutcome::Error) result.warnings.push_back(message);
  }
  return found_index;
}

static void append_shadow_warnings(
  const std::vector<ConfigCandidate>& candidates, size_t found_index,
  const fs::path& root, ConfigLoadResult& result) {
  for (size_t i = found_index + 1; i < candidates.size(); ++i) {
    const auto& candidate = candidates[i];
    if (!candidate_holds_settings(fs::path(candidate.path), candidate.kind,
                                  root))
      continue;
    result.warnings.push_back(result.config.source_path +
                              " takes precedence over " + candidate.path +
                              "; config files are not merged, so " +
                              candidate.path + " is not applied");
  }
}

static bool validate_loaded_paths(const LoadedConfig& config,
                                  const CLI_PARSE_RESULT& parsed,
                                  const fs::path& root,
                                  ConfigResolutionResult& result) {
  if (!parsed.has_paths && config.present.paths) {
    for (const auto& path : config.args.paths) {
      if (is_within(root, fs::path(path))) continue;
      result.ok = false;
      result.error =
        "The 'paths' value \"" + path +
        "\" in the config file points outside the project directory; "
        "pass it on the command line to use a path outside the project";
      return false;
    }
  }
  return true;
}

static bool validate_loaded_output(const LoadedConfig& config,
                                   const CLI_PARSE_RESULT& parsed,
                                   const fs::path& root,
                                   ConfigResolutionResult& result) {
  if (config.output.has_value() && !parsed.has_output &&
      !is_within(root, fs::path(*config.output))) {
    result.ok = false;
    result.error =
      "The 'output' value \"" + *config.output +
      "\" in the config file points outside the project directory; "
      "pass it on the command line to use a path outside the project";
    return false;
  }
  return true;
}

static bool validate_loaded_cache_dir(const LoadedConfig& config,
                                      const CLI_PARSE_RESULT& parsed,
                                      const fs::path& root,
                                      ConfigResolutionResult& result) {
  if (parsed.has_cache_dir) return true;
  if (config.cache_dir_not_string) {
    result.ok = false;
    result.error =
      "The 'cache-dir' option must be a string in the TOML config file";
    return false;
  }
  if (!config.cache_dir.has_value()) return true;
  if (trim(*config.cache_dir).empty()) {
    result.ok = false;
    result.error =
      "The 'cache-dir' option cannot be an empty string in the TOML config "
      "file";
    return false;
  }
  if (!is_within(root, fs::path(*config.cache_dir))) {
    result.ok = false;
    result.error =
      "The 'cache-dir' value \"" + *config.cache_dir +
      "\" in the config file points outside the project directory; "
      "pass it on the command line to use a path outside the project";
    return false;
  }
  return true;
}

static bool validate_cli_cache_dir(const CLI_PARSE_RESULT& parsed,
                                   ConfigResolutionResult& result) {
  if (!parsed.has_cache_dir || !trim(parsed.args.cache_dir).empty())
    return true;
  result.ok = false;
  result.error =
    "The 'cache-dir' option cannot be an empty string in the TOML config file";
  return false;
}

static bool reject_option_like_reference(const std::string& reference,
                                         ConfigResolutionResult& result) {
  if (reference.empty() || reference.front() != '-') return true;
  result.ok = false;
  result.error = "The diff reference \"" + reference +
                 "\" starts with '-', so git would read it as an option";
  return false;
}

static void append_config_warnings(const LoadedConfig& config,
                                   const ConfigLoadOptions& options,
                                   const CLI_PARSE_RESULT& parsed,
                                   ConfigResolutionResult& result) {
  std::string source = config.source_path;
  if (!options.config_path.has_value() && fs::path(source).is_relative() &&
      !source.starts_with("./") && !source.starts_with("../"))
    source = "./" + source;
  if (config.present.snapshot_create && config.args.snapshot_create &&
      !parsed.has_snapshot_create) {
    result.warnings.push_back(
      source + " sets snapshot-create = true, so this run rewrites " +
      compatibility::snapshot_file(options.compat_complexipy) +
      " before checking against it, and every current violation passes. "
      "Pass the matching flag, --isolated, or --config <file> to pin the "
      "gate in CI.");
  }
  const bool section_active =
    !(config.diff_branch.has_value() && config.diff_branch->empty());
  if (section_active && config.diff_branch.has_value() &&
      !config.diff_branch->empty() && !parsed.has_diff &&
      !parsed.has_diff_only) {
    const std::string branch = *config.diff_branch;
    result.warnings.push_back(
      source + " sets [diff] branch = \"" + branch +
      "\", so the exit code fails only on functions that regressed or "
      "appeared since that reference, not on every function over the "
      "threshold. Pass the matching flag, --isolated, or --config <file> "
      "to pin the gate in CI.");
  }
  if (section_active && config.diff_staged.has_value() && *config.diff_staged &&
      !parsed.has_staged && !parsed.has_diff_only) {
    result.warnings.push_back(
      source +
      " sets [diff] staged = true, so the exit code checks only the staged "
      "changes, not every function over the threshold. Pass the matching "
      "flag, --isolated, or --config <file> to pin the gate in CI.");
  }
}

}  // namespace

std::vector<ConfigCandidate> config_candidates(
  const std::string& invocation_directory, bool compat_complexipy) {
  static constexpr std::array<const char*, 4> kCognityNames = {
    "cognity.toml", compatibility::kConfigToml, compatibility::kDotConfigToml,
    "pyproject.toml"};
  static constexpr std::array<const char*, 4> kCompatNames = {
    compatibility::kConfigToml, compatibility::kDotConfigToml, "pyproject.toml",
    "cognity.toml"};
  const auto& names = compat_complexipy ? kCompatNames : kCognityNames;
  std::vector<ConfigCandidate> candidates;
  for (const char* name : names) {
    std::string display = join_display_path(invocation_directory, name);
    std::error_code ec;
    if (!fs::exists(fs::path(display), ec) || ec) continue;
    candidates.push_back(
      ConfigCandidate{.path = display, .kind = kind_for_name(name)});
  }
  return candidates;
}

ConfigLoadResult load_config(const std::string& invocation_directory,
                             const ConfigLoadOptions& options) {
  ConfigLoadResult result;
  if (options.isolated) return result;
  if (options.config_path.has_value())
    return load_explicit_config(*options.config_path);
  fs::path root(invocation_directory.empty() ? string(".")
                                             : invocation_directory);
  std::vector<ConfigCandidate> candidates;
  size_t found_index = load_config_candidates(
    invocation_directory, root, result, candidates, options.compat_complexipy);
  if (found_index == candidates.size()) return result;
  append_shadow_warnings(candidates, found_index, root, result);
  return result;
}

ConfigResolutionResult resolve_config(const std::string& invocation_directory,
                                      const ConfigLoadOptions& options,
                                      const CLI_PARSE_RESULT& parsed) {
  ConfigResolutionResult result;
  const bool compat_complexipy =
    options.compat_complexipy || parsed.args.compat_complexipy;
  ConfigLoadOptions load_options = options;
  load_options.compat_complexipy = compat_complexipy;
  ConfigLoadResult loaded = load_config(invocation_directory, load_options);
  result.warnings = std::move(loaded.warnings);
  result.source_path = loaded.config.source_path;
  result.loaded = loaded.config.loaded;
  result.config = loaded.config;
  if (!loaded.error.empty()) {
    result.ok = false;
    result.error = loaded.error;
    return result;
  }

  result.args = cli_helpers::merge_cli_and_config(loaded.config, parsed);
  result.args.compat_complexipy = compat_complexipy;

  if (loaded.config.loaded) {
    fs::path root(invocation_directory.empty() ? string(".")
                                               : invocation_directory);
    if (!validate_loaded_paths(loaded.config, parsed, root, result))
      return result;
    if (!validate_loaded_output(loaded.config, parsed, root, result))
      return result;
    if (!validate_loaded_cache_dir(loaded.config, parsed, root, result))
      return result;
  }
  if (!validate_cli_cache_dir(parsed, result)) return result;
  if (!reject_option_like_reference(result.args.diff, result) ||
      !reject_option_like_reference(result.args.diff_only, result))
    return result;
  if (loaded.config.loaded)
    append_config_warnings(loaded.config, load_options, parsed, result);
  return result;
}

LoadedConfig load_cognity_toml(const std::string& filepath) {
  LoadedConfig cfg;
  fs::path path(filepath);
  string file_name = path.filename().string();
  ConfigFileKind kind = file_name == "pyproject.toml"
                          ? ConfigFileKind::PyprojectToml
                          : ConfigFileKind::CompatToml;
  string message;
  CandidateOutcome outcome =
    load_candidate(path, path, kind, std::nullopt, cfg, message);
  if (outcome == CandidateOutcome::Found) return cfg;
  return LoadedConfig{};
}
