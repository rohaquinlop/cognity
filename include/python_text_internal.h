#ifndef PYTHON_TEXT_INTERNAL_H
#define PYTHON_TEXT_INTERNAL_H

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "./builders/ts_node_helpers.h"
#include "./ts_handles.h"

namespace python_text {

using std::string;
using std::string_view;
using ts_node::field;

inline string node_type(TSNode node) {
  return string(ts_node::grammar_type(node));
}

inline string_view node_text(const string& source, TSNode node) {
  return ts_node::slice(source, node);
}

inline bool type_is_any(const string& type,
                        std::initializer_list<string_view> candidates) {
  for (string_view candidate : candidates)
    if (type == candidate) return true;
  return false;
}

inline bool is_ident_char(char c) {
  const auto u = static_cast<unsigned char>(c);
  return std::isalnum(u) != 0 || c == '_' || u >= 0x80;
}

inline bool ascii_ieq(string_view text, size_t pos, string_view word) {
  if (pos + word.size() > text.size()) return false;
  for (size_t i = 0; i < word.size(); ++i) {
    const auto a = static_cast<unsigned char>(text[pos + i]);
    const auto b = static_cast<unsigned char>(word[i]);
    if (std::tolower(a) != std::tolower(b)) return false;
  }
  return true;
}

inline bool starts_word(string_view text, size_t pos, string_view word) {
  if (!ascii_ieq(text, pos, word)) return false;
  if (pos > 0 && is_ident_char(text[pos - 1])) return false;
  const size_t end = pos + word.size();
  return end >= text.size() || !is_ident_char(text[end]);
}

// Matches the reference line splitter: breaks on \r, \n, and \r\n.
inline std::vector<string> split_lines(const string& text) {
  std::vector<string> out;
  size_t pos = 0;
  while (pos < text.size()) {
    size_t end = pos;
    while (end < text.size() && text[end] != '\r' && text[end] != '\n') ++end;
    out.push_back(text.substr(pos, end - pos));
    if (end >= text.size()) break;
    if (text[end] == '\r' && end + 1 < text.size() && text[end + 1] == '\n')
      pos = end + 2;
    else
      pos = end + 1;
  }
  return out;
}

struct LineIndex {
  const string* code{nullptr};
  std::vector<size_t> starts;
  std::vector<string> lines;

  explicit LineIndex(const string& source)
      : code(&source), lines(split_lines(source)) {
    for (size_t i = 0; i < source.size(); ++i) {
      if (source[i] == '\n') {
        starts.push_back(i + 1);
      } else if (source[i] == '\r') {
        if (i + 1 < source.size() && source[i + 1] == '\n') ++i;
        starts.push_back(i + 1);
      }
    }
  }

  [[nodiscard]] std::optional<size_t> byte_of_line(unsigned int line) const {
    if (line == 0) return std::nullopt;
    if (line == 1) return 0;
    const auto index = static_cast<size_t>(line - 2);
    if (index >= starts.size()) return std::nullopt;
    return starts[index];
  }

  [[nodiscard]] unsigned int line_of(size_t byte) const {
    const auto it = std::ranges::upper_bound(starts, byte);
    return static_cast<unsigned int>(it - starts.begin() + 1);
  }

  [[nodiscard]] std::optional<string_view> line_text(unsigned int line) const {
    if (line == 0 || line > lines.size()) return std::nullopt;
    return string_view(lines[line - 1]);
  }

  [[nodiscard]] unsigned int column_of(size_t byte) const {
    size_t line_start = 0;
    if (byte > 0) {
      const auto it = std::ranges::upper_bound(starts, byte);
      if (it != starts.begin()) line_start = *(it - 1);
    }
    unsigned int columns = 1;
    for (size_t i = line_start; i < byte && i < code->size(); ++i) {
      const auto c = static_cast<unsigned char>((*code)[i]);
      if ((c & 0xC0u) != 0x80u) ++columns;
    }
    return columns;
  }
};

inline bool is_private_name(string_view name) {
  return name.starts_with("__") && !name.ends_with("__");
}

inline bool is_identifier_node_type(const string& type) {
  return type == "identifier" || type == "keyword_identifier";
}

struct HeaderParts {
  bool ok{false};
  string condition;
  string rest;
};

string trim_copy(string_view value);
std::pair<TsTree, TSNode> parse_if_condition(TSParser* parser,
                                             const string& text);
inline string trim_copy(const string& value) {
  return trim_copy(string_view(value));
}
int bracket_delta(char c);
string comment_suffix(const string& comment);
string combine_conditions_chain(const std::vector<string>& conditions);
bool contains_multiline_string(const std::vector<string_view>& lines);
bool contains_multiline_string_lines(const LineIndex& index,
                                     unsigned int from_line,
                                     unsigned int to_line_excl);
std::optional<string> extract_condition_from_line(string_view line);
std::optional<string_view> first_code_line(
  const std::vector<string_view>& lines);
std::optional<string> header_comment(string_view line);
unsigned int indentation_count(string_view line);
string indentation_of(string_view line);
bool line_ends_with_statement_colon(string_view line);
string negate_comparison(const string& core, TSNode condition_node);
string negate_not_operator(const string& core, TSParser* parser);
string parenthesized(string_view text);
std::optional<std::vector<string>> reindented(
  const std::vector<string_view>& lines, const string& from, const string& to);
bool skip_plain_quoted_char(string_view text, size_t& i,
                            std::optional<char>& quote);
std::optional<std::vector<string_view>> span_lines(const LineIndex& index,
                                                   unsigned int line_start,
                                                   unsigned int line_end);
HeaderParts split_header(string_view line);
string without_grouping_parens(string_view raw);

}  // namespace python_text

#endif
