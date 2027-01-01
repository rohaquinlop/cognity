#ifndef CONFIG_INTERNAL_H
#define CONFIG_INTERNAL_H

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace config_detail {

using std::string;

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

inline bool is_space(char c) { return c == ' ' || c == '\t'; }

inline bool is_newline(char c) { return c == '\n' || c == '\r'; }

inline string to_lower(string s) {
  for (char& c : s)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

inline string normalize_key(const string& key) {
  string out = to_lower(key);
  std::ranges::replace(out, '-', '_');
  return out;
}

inline string trim(string s) {
  size_t begin = 0;
  while (begin < s.size() && std::isspace(static_cast<unsigned char>(s[begin])))
    ++begin;
  size_t end = s.size();
  while (end > begin && std::isspace(static_cast<unsigned char>(s[end - 1])))
    --end;
  return s.substr(begin, end - begin);
}

inline std::vector<string> split_csv(const string& s) {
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

bool valid_utf8(std::string_view s);
bool parse_toml(std::string_view text, TomlDocument& doc, std::string& error);

}  // namespace config_detail

#endif
