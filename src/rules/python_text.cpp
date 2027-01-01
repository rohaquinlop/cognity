#include "../../include/python_text_internal.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../include/builders/ts_node_helpers.h"
#include "../../include/ts_handles.h"

namespace python_text {

using std::string;
using std::string_view;
using ts_node::field;

namespace {
bool triple_quote_at(string_view text, size_t i, char quote) {
  return i + 2 < text.size() && text[i + 1] == quote && text[i + 2] == quote;
}

size_t advance_inside_python_quote(string_view text, size_t i,
                                   std::optional<char>& quote, bool& triple) {
  if (!quote.has_value()) return i + 1;
  const char c = text[i];
  if (c == '\\') return i + 2;
  if (c != *quote) return i + 1;
  if (!triple) {
    quote.reset();
    return i + 1;
  }
  if (triple_quote_at(text, i, *quote)) {
    quote.reset();
    return i + 3;
  }
  return i + 1;
}

std::optional<size_t> advance_python_quoted(string_view text, size_t i,
                                            std::optional<char>& quote,
                                            bool& triple) {
  const char c = text[i];
  if (!quote.has_value()) {
    if (c != '\'' && c != '"') return std::nullopt;
    const bool is_triple = triple_quote_at(text, i, c);
    quote = c;
    triple = is_triple;
    return i + (is_triple ? 3 : 1);
  }
  return advance_inside_python_quote(text, i, quote, triple);
}
}  // namespace

bool skip_plain_quoted_char(string_view text, size_t& i,
                            std::optional<char>& quote) {
  const char c = text[i];
  if (!quote.has_value()) {
    if (c != '\'' && c != '"') return false;
    quote = c;
    return true;
  }
  if (c == '\\')
    ++i;
  else if (c == *quote)
    quote.reset();
  return true;
}

int bracket_delta(char c) {
  if (c == '(' || c == '[' || c == '{') return 1;
  if (c == ')' || c == ']' || c == '}') return -1;
  return 0;
}

namespace {
bool skip_quoted_text(string_view text, size_t& i, std::optional<char>& quote,
                      bool& triple) {
  const char c = text[i];
  if (!quote.has_value()) {
    if (c != '\'' && c != '"') return false;
    const bool is_triple = triple_quote_at(text, i, c);
    quote = c;
    triple = is_triple;
    if (is_triple) i += 2;
    return true;
  }
  if (c == '\\') {
    ++i;
    return true;
  }
  if (c == *quote) {
    if (!triple) {
      quote.reset();
      return true;
    }
    if (triple_quote_at(text, i, *quote)) {
      quote.reset();
      i += 2;
    }
  }
  return true;
}
}  // namespace

string trim_copy(string_view value) {
  size_t begin = 0;
  while (begin < value.size() &&
         std::isspace(static_cast<unsigned char>(value[begin])))
    ++begin;
  size_t end = value.size();
  while (end > begin &&
         std::isspace(static_cast<unsigned char>(value[end - 1])))
    --end;
  return string(value.substr(begin, end - begin));
}

unsigned int indentation_count(string_view line) {
  unsigned int count = 0;
  for (char c : line) {
    if (c == ' ' || c == '\t')
      ++count;
    else
      break;
  }
  return count;
}

string indentation_of(string_view line) {
  size_t i = 0;
  while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
  return string(line.substr(0, i));
}

namespace {
bool is_code_line(string_view line) {
  const string trimmed = trim_copy(line);
  return !trimmed.empty() && trimmed[0] != '#';
}
}  // namespace

std::optional<string_view> first_code_line(
  const std::vector<string_view>& lines) {
  for (auto line : lines)
    if (is_code_line(line)) return line;
  return std::nullopt;
}

namespace {
std::optional<size_t> find_header_colon(string_view trimmed) {
  size_t i = 0;
  int depth = 0;
  std::optional<char> quote;
  bool triple = false;
  while (i < trimmed.size()) {
    if (auto next = advance_python_quoted(trimmed, i, quote, triple);
        next.has_value()) {
      i = *next;
      continue;
    }
    const char c = trimmed[i];
    if (c == '#') break;
    const int delta = bracket_delta(c);
    if (delta != 0) {
      depth += delta;
      ++i;
      continue;
    }
    if (c == ':' && depth == 0) {
      if (i + 1 < trimmed.size() && trimmed[i + 1] == '=') {
        i += 2;
        continue;
      }
      return i;
    }
    ++i;
  }
  return std::nullopt;
}
}  // namespace

HeaderParts split_header(string_view line) {
  const string trimmed = trim_copy(line);
  size_t keyword_len = 0;
  if (trimmed.starts_with("elif "))
    keyword_len = 5;
  else if (trimmed.starts_with("if "))
    keyword_len = 3;
  else if (trimmed.starts_with("while "))
    keyword_len = 6;
  else
    return {};
  const auto colon_byte = find_header_colon(trimmed);
  if (!colon_byte.has_value()) return {};
  const string condition = trim_copy(
    string_view(trimmed).substr(keyword_len, *colon_byte - keyword_len));
  if (condition.empty()) return {};
  HeaderParts parts;
  parts.ok = true;
  parts.condition = condition;
  parts.rest = trimmed.substr(*colon_byte + 1);
  return parts;
}

namespace {
std::optional<char> last_code_character(string_view line) {
  size_t i = 0;
  std::optional<char> quote;
  bool triple = false;
  std::optional<char> last_code;
  while (i < line.size()) {
    if (auto next = advance_python_quoted(line, i, quote, triple);
        next.has_value()) {
      i = *next;
      continue;
    }
    const char c = line[i];
    if (c == '#') break;
    if (bracket_delta(c) == 0 && !std::isspace(static_cast<unsigned char>(c)))
      last_code = c;
    ++i;
  }
  return last_code;
}
}  // namespace

bool line_ends_with_statement_colon(string_view line) {
  const auto last = last_code_character(line);
  return last.has_value() && *last == ':';
}

std::optional<string> extract_condition_from_line(string_view line) {
  const HeaderParts parts = split_header(line);
  if (!parts.ok) return std::nullopt;
  return parts.condition;
}

std::optional<string> header_comment(string_view line) {
  const HeaderParts parts = split_header(line);
  if (!parts.ok) return std::nullopt;
  string rest = trim_copy(parts.rest);
  if (rest.empty() || rest.starts_with('#')) return rest;
  return std::nullopt;
}

string comment_suffix(const string& comment) {
  return comment.empty() ? string() : "  " + comment;
}

namespace {
size_t advance_triple_state(string_view line, size_t i,
                            std::optional<char>& state) {
  if (!state.has_value()) return i + 1;
  const char c = line[i];
  if (c == '\\') return i + 2;
  if (c == *state && triple_quote_at(line, i, *state)) {
    state.reset();
    return i + 3;
  }
  return i + 1;
}

size_t advance_single_line_string(string_view line, size_t i,
                                  std::optional<char>& single) {
  if (!single.has_value()) return i + 1;
  const char c = line[i];
  if (c == '\\') return i + 2;
  if (c == *single) single.reset();
  return i + 1;
}

size_t open_line_quote(string_view line, size_t i, char c,
                       std::optional<char>& state,
                       std::optional<char>& single) {
  if (triple_quote_at(line, i, c)) {
    state = c;
    return i + 3;
  }
  single = c;
  return i + 1;
}

void scan_multiline_line(string_view line, std::optional<char>& state) {
  size_t i = 0;
  std::optional<char> single;
  while (i < line.size()) {
    if (state.has_value()) {
      i = advance_triple_state(line, i, state);
      continue;
    }
    if (single.has_value()) {
      i = advance_single_line_string(line, i, single);
      continue;
    }
    const char c = line[i];
    if (c == '#') break;
    if (c == '\'' || c == '"') {
      i = open_line_quote(line, i, c, state, single);
      continue;
    }
    ++i;
  }
}
}  // namespace

bool contains_multiline_string(const std::vector<string_view>& lines) {
  std::optional<char> state;
  for (auto line : lines) {
    if (state.has_value()) return true;
    scan_multiline_line(line, state);
  }
  return false;
}

bool contains_multiline_string_lines(const LineIndex& index,
                                     unsigned int from_line,
                                     unsigned int to_line_excl) {
  std::vector<string_view> lines;
  for (unsigned int line = from_line; line < to_line_excl; ++line) {
    const auto text = index.line_text(line);
    if (!text.has_value()) break;
    lines.push_back(*text);
  }
  return contains_multiline_string(lines);
}

std::optional<std::vector<string_view>> span_lines(const LineIndex& index,
                                                   unsigned int line_start,
                                                   unsigned int line_end) {
  if (line_start == 0 || line_end < line_start) return std::nullopt;
  std::vector<string_view> lines;
  for (unsigned int line = line_start; line <= line_end; ++line) {
    const auto text = index.line_text(line);
    if (!text.has_value()) return std::nullopt;
    lines.push_back(*text);
  }
  return lines;
}

std::optional<std::vector<string>> reindented(
  const std::vector<string_view>& lines, const string& from, const string& to) {
  std::vector<string> out;
  out.reserve(lines.size());
  for (auto line : lines) {
    if (trim_copy(line).empty()) {
      out.emplace_back();
      continue;
    }
    if (line.starts_with(from)) {
      out.push_back(to + string(line.substr(from.size())));
      continue;
    }
    if (is_code_line(line)) return std::nullopt;
    out.emplace_back(line);
  }
  return out;
}

namespace {
// Returns true when `text` contains a top-level operator/token word outside
// brackets and string literals.
bool has_top_level_word(string_view text, string_view word) {
  int depth = 0;
  std::optional<char> quote;
  bool triple = false;
  for (size_t i = 0; i < text.size(); ++i) {
    if (skip_quoted_text(text, i, quote, triple)) continue;
    const char c = text[i];
    if (c == '#') break;
    const int delta = bracket_delta(c);
    if (delta != 0) {
      depth += delta;
      continue;
    }
    if (depth == 0 && starts_word(text, i, word)) return true;
  }
  return false;
}

bool has_top_level_operator(string_view text, string_view op) {
  int depth = 0;
  std::optional<char> quote;
  bool triple = false;
  for (size_t i = 0; i < text.size(); ++i) {
    if (skip_quoted_text(text, i, quote, triple)) continue;
    const char c = text[i];
    if (c == '#') break;
    const int delta = bracket_delta(c);
    if (delta != 0) {
      depth += delta;
      continue;
    }
    if (depth == 0 && i + op.size() <= text.size() &&
        text.substr(i, op.size()) == op)
      return true;
  }
  return false;
}

bool has_top_level_comma(string_view text) {
  int depth = 0;
  std::optional<char> quote;
  for (size_t i = 0; i < text.size(); ++i) {
    if (skip_plain_quoted_char(text, i, quote)) continue;
    const char c = text[i];
    const int delta = bracket_delta(c);
    if (delta != 0) {
      depth += delta;
      continue;
    }
    if (c == ',' && depth == 0) return true;
  }
  return false;
}

bool is_whole_parenthesized(string_view text) {
  if (text.size() < 2 || text.front() != '(' || text.back() != ')')
    return false;
  int depth = 0;
  std::optional<char> quote;
  for (size_t i = 0; i < text.size(); ++i) {
    if (skip_plain_quoted_char(text, i, quote)) continue;
    const char c = text[i];
    if (c == '(') {
      ++depth;
      continue;
    }
    if (c == ')') {
      --depth;
      if (depth == 0 && i + 1 < text.size()) return false;
    }
  }
  return depth == 0;
}
}  // namespace

string without_grouping_parens(string_view raw) {
  string text = trim_copy(raw);
  while (is_whole_parenthesized(text)) {
    const string inner =
      trim_copy(string_view(text).substr(1, text.size() - 2));
    if (has_top_level_comma(inner)) break;
    text = inner;
  }
  return text;
}

string parenthesized(string_view text) {
  string trimmed = trim_copy(text);
  if (is_whole_parenthesized(trimmed)) return trimmed;
  return "(" + trimmed + ")";
}

namespace {
bool needs_parens_for_and(const string& condition) {
  const string trimmed = trim_copy(condition);
  if (trimmed.empty()) return true;
  if (is_whole_parenthesized(trimmed)) return false;
  if (has_top_level_word(trimmed, "or")) return true;
  if (has_top_level_word(trimmed, "lambda")) return true;
  if (has_top_level_operator(trimmed, ":=")) return true;
  if (has_top_level_word(trimmed, "if") && has_top_level_word(trimmed, "else"))
    return true;
  return false;
}
}  // namespace

string combine_conditions_chain(const std::vector<string>& conditions) {
  string out;
  for (size_t i = 0; i < conditions.size(); ++i) {
    if (i > 0) out += " and ";
    if (needs_parens_for_and(conditions[i]))
      out += "(" + conditions[i] + ")";
    else
      out += conditions[i];
  }
  return out;
}

// The returned TSNode borrows from the returned TsTree; keep the tree alive
// while the node is used.
std::pair<TsTree, TSNode> parse_if_condition(TSParser* parser,
                                             const string& text) {
  if (parser == nullptr) return {TsTree{}, TSNode{}};
  const string snippet = "if " + text + ":\n    pass\n";
  TsTree tree(ts_parser_parse_string(parser, nullptr, snippet.data(),
                                     static_cast<uint32_t>(snippet.size())));
  if (!tree) return {TsTree{}, TSNode{}};
  TSNode root = ts_tree_root_node(tree.get());
  if (ts_node_has_error(root)) return {TsTree{}, TSNode{}};
  TSNode if_node{};
  const uint32_t count = ts_node_named_child_count(root);
  for (uint32_t i = 0; i < count; ++i) {
    TSNode child = ts_node_named_child(root, i);
    if (node_type(child) == "if_statement") {
      if_node = child;
      break;
    }
  }
  TSNode condition_node =
    ts_node_is_null(if_node) ? TSNode{} : field(if_node, "condition");
  if (ts_node_is_null(condition_node)) return {TsTree{}, TSNode{}};
  return {std::move(tree), condition_node};
}

namespace {
bool low_precedence_not_operand(const string& operand_type) {
  return type_is_any(
    operand_type, {"conditional_expression", "lambda", "named_expression",
                   "yield", "expression_list", "list_splat", "dictionary_splat",
                   "starred_expression", "tuple"});
}
}  // namespace

string negate_not_operator(const string& core, TSParser* parser) {
  string operand =
    without_grouping_parens(trim_copy(string_view(core).substr(3)));
  if (operand.empty()) return "not (" + core + ")";
  if (is_whole_parenthesized(operand)) return operand;
  auto [operand_tree, operand_node] = parse_if_condition(parser, operand);
  if (!operand_tree) return "(" + operand + ")";
  const bool low_precedence =
    low_precedence_not_operand(node_type(operand_node));
  return low_precedence ? parenthesized(operand) : operand;
}

namespace {
std::optional<string> inverse_comparison_operator(const string& op) {
  if (op == "in") return "not in";
  if (op == "notin") return "in";
  if (op == "is") return "is not";
  if (op == "isnot") return "is";
  return std::nullopt;
}

string comparison_operator_text(TSNode left, TSNode right, const string& core) {
  constexpr uint32_t prefix = 3;  // length of "if "
  const size_t left_end =
    ts_node_end_byte(left) >= prefix ? ts_node_end_byte(left) - prefix : 0;
  const size_t right_start = ts_node_start_byte(right) >= prefix
                               ? ts_node_start_byte(right) - prefix
                               : core.size();
  string op;
  if (left_end <= right_start && right_start <= core.size()) {
    for (char c : string_view(core).substr(left_end, right_start - left_end))
      if (c != ' ' && c != '\t') op.push_back(c);
  }
  return op;
}
}  // namespace

string negate_comparison(const string& core, TSNode condition_node) {
  TSNode left = ts_node_named_child(condition_node, 0);
  TSNode right = ts_node_named_child(condition_node, 1);
  const string op = comparison_operator_text(left, right, core);
  const auto inverse = inverse_comparison_operator(op);
  if (!inverse.has_value()) return "not " + parenthesized(core);
  const string snippet = "if " + core + ":\n    pass\n";
  const string left_text = trim_copy(node_text(snippet, left));
  const string right_text = trim_copy(node_text(snippet, right));
  return left_text + " " + *inverse + " " + right_text;
}

}  // namespace python_text
