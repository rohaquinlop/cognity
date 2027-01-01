#include "../include/file_operations.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kUtf8Bom = "\xEF\xBB\xBF";

size_t skip_bom(std::string_view s) {
  return s.starts_with(kUtf8Bom) ? kUtf8Bom.size() : 0;
}

bool is_ident_char(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_' || c >= 0x80;
}

void skip_line_comment_until(const std::string& s, size_t& i, size_t limit) {
  while (i < limit && s[i] != '\n') ++i;
}

void skip_line_comment(const std::string& s, size_t& i) {
  skip_line_comment_until(s, i, s.size());
}

bool is_group_open(char c) { return c == '(' || c == '[' || c == '{'; }

bool is_group_close(char c) { return c == ')' || c == ']' || c == '}'; }

bool is_python_space_cr_ff(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\f';
}

bool is_python_blank_char(char c) {
  return is_python_space_cr_ff(c) || c == '\n';
}

bool is_python_hspace(char c) { return c == ' ' || c == '\t'; }

bool skip_line_continuation(const std::string& s, size_t& i, size_t limit) {
  if (i >= limit || s[i] != '\\') return false;
  size_t next = i + 1;
  if (next < limit && s[next] == '\r') ++next;
  if (next >= limit || s[next] != '\n') return false;
  i = next + 1;
  return true;
}

std::string_view consume_identifier_view(const std::string& s, size_t& i) {
  const size_t start = i;
  while (i < s.size() && is_ident_char(static_cast<unsigned char>(s[i]))) ++i;
  return std::string_view(s).substr(start, i - start);
}

bool find_fstring_field_end(const std::string& s, size_t start,
                            size_t& close_pos);

bool is_string_prefix_char(char p) {
  return p == 'r' || p == 'R' || p == 'b' || p == 'B' || p == 'u' || p == 'U' ||
         p == 'f' || p == 'F' || p == 't' || p == 'T';
}

size_t string_prefix_start(const std::string& s, size_t quote_pos,
                           size_t max_len) {
  const size_t bom = skip_bom(s);
  size_t start = quote_pos;
  while (start > bom && (max_len == 0 || quote_pos - start < max_len)) {
    if (is_string_prefix_char(s[start - 1]))
      --start;
    else
      break;
  }
  return start;
}

bool is_prefix_boundary(const std::string& s, size_t start, size_t bom) {
  return start == bom ||
         !is_ident_char(static_cast<unsigned char>(s[start - 1]));
}

bool prefix_has_f_marker(const std::string& s, size_t start, size_t quote_pos) {
  for (size_t k = start; k < quote_pos; ++k)
    if (s[k] == 'f' || s[k] == 'F' || s[k] == 't' || s[k] == 'T') return true;
  return false;
}

bool starts_doubled_char(const std::string& s, size_t i, char c) {
  return s[i] == c && i + 1 < s.size() && s[i + 1] == c;
}

bool is_triple_quote(const std::string& s, size_t i, char quote) {
  return i + 2 < s.size() && s[i + 1] == quote && s[i + 2] == quote;
}

void skip_escape_sequence(const std::string& s, size_t& i, char quote) {
  if (i + 1 >= s.size()) {
    ++i;
    return;
  }
  const char next = s[i + 1];
  if (next != quote && next != '\\' && next != '\n' && next != '\r') {
    ++i;
    return;
  }
  if (next == '\r' && i + 2 < s.size() && s[i + 2] == '\n') {
    i += 3;
    return;
  }
  i += 2;
}

bool try_skip_fstring_field(const std::string& s, size_t& i, bool is_f) {
  if (!is_f || s[i] != '{' || starts_doubled_char(s, i, '{')) return false;
  size_t close = 0;
  if (!find_fstring_field_end(s, i + 1, close)) {
    i = s.size();
    return true;
  }
  i = close + 1;
  return true;
}

bool finish_string_at(const std::string& s, size_t& i, char quote,
                      bool triple) {
  if (!triple) {
    if (s[i] == quote) {
      ++i;
      return true;
    }
    return s[i] == '\n';
  }
  if (s[i] == quote && is_triple_quote(s, i, quote)) {
    i += 3;
    return true;
  }
  return false;
}

void skip_string(const std::string& s, size_t& i) {
  const size_t bom = skip_bom(s);
  const size_t start = string_prefix_start(s, i, 3);
  const bool boundary = is_prefix_boundary(s, start, bom);
  const bool is_f = boundary && prefix_has_f_marker(s, start, i);
  const char quote = s[i];
  const bool triple = is_triple_quote(s, i, quote);
  i += triple ? 3 : 1;
  while (i < s.size()) {
    if (s[i] == '\\') {
      skip_escape_sequence(s, i, quote);
      continue;
    }
    if (try_skip_fstring_field(s, i, is_f)) continue;
    if (starts_doubled_char(s, i, '{')) {
      i += 2;
      continue;
    }
    if (starts_doubled_char(s, i, '}')) {
      i += 2;
      continue;
    }
    if (finish_string_at(s, i, quote, triple)) return;
    ++i;
  }
}

struct FStringField {
  bool in_format{false};
  int paren{0};
  int bracket{0};
  int brace{0};
};

bool update_field_group_count(FStringField& field, char c) {
  if (c == '(') {
    ++field.paren;
    return true;
  }
  if (c == ')') {
    if (field.paren > 0) --field.paren;
    return true;
  }
  if (c == '[') {
    ++field.bracket;
    return true;
  }
  if (c == ']') {
    if (field.bracket > 0) --field.bracket;
    return true;
  }
  if (c == '{') {
    ++field.brace;
    return true;
  }
  return false;
}

bool handle_field_expression_char(const std::string& s, size_t& j,
                                  std::vector<FStringField>& stack,
                                  size_t& close_pos) {
  const char c = s[j];
  if (c == '#') {
    skip_line_comment(s, j);
    return false;
  }
  if (c == '\'' || c == '"') {
    skip_string(s, j);
    return false;
  }
  FStringField& field = stack.back();
  if (update_field_group_count(field, c)) {
    ++j;
    return false;
  }
  if (c == '}') {
    if (field.brace > 0) {
      --field.brace;
      ++j;
      return false;
    }
    if (stack.size() == 1) {
      close_pos = j;
      return true;
    }
    stack.pop_back();
    ++j;
    return false;
  }
  if (c == ':' && field.paren == 0 && field.bracket == 0 && field.brace == 0)
    field.in_format = true;
  ++j;
  return false;
}

bool handle_field_format_char(const std::string& s, size_t& j,
                              std::vector<FStringField>& stack,
                              size_t& close_pos) {
  const char c = s[j];
  if (c == '{') {
    stack.push_back(FStringField{});
    ++j;
    return false;
  }
  if (c == '}') {
    if (stack.size() == 1) {
      close_pos = j;
      return true;
    }
    stack.pop_back();
  }
  ++j;
  return false;
}

bool find_fstring_field_end(const std::string& s, size_t start,
                            size_t& close_pos) {
  std::vector<FStringField> stack(1);
  size_t j = start;
  while (j < s.size()) {
    const bool closed =
      stack.back().in_format
        ? handle_field_format_char(s, j, stack, close_pos)
        : handle_field_expression_char(s, j, stack, close_pos);
    if (closed) return true;
  }
  return false;
}

struct ComprehensionFrame {
  char opener{'('};
  bool has_colon{false};
  bool awaiting_body{true};
  bool has_star{false};
  size_t star_pos{0};
  size_t star_len{0};
  bool saw_for{false};
};

void mark_body_started(std::vector<ComprehensionFrame>& stack) {
  if (!stack.empty()) stack.back().awaiting_body = false;
}

void handle_comprehension_ident(const std::string& s, size_t& i,
                                std::vector<ComprehensionFrame>& stack) {
  const std::string_view word = consume_identifier_view(s, i);
  if (stack.empty()) return;
  stack.back().awaiting_body = false;
  if (word == "for") stack.back().saw_for = true;
}

void close_comprehension_frame(std::string& s,
                               std::vector<ComprehensionFrame>& stack) {
  ComprehensionFrame frame = stack.back();
  stack.pop_back();
  const bool valid_splat =
    frame.opener == '{' ? !frame.has_colon : frame.star_len == 1;
  if (!frame.has_star || !frame.saw_for || !valid_splat) return;
  for (size_t k = 0; k < frame.star_len; ++k) s[frame.star_pos + k] = ' ';
}

void handle_comprehension_star(const std::string& s, size_t& i,
                               ComprehensionFrame& frame) {
  const size_t len = (i + 1 < s.size() && s[i + 1] == '*') ? 2 : 1;
  if (i + len < s.size() && s[i + len] == '*') {
    frame.awaiting_body = false;
    i += len;
    return;
  }
  frame.has_star = true;
  frame.star_pos = i;
  frame.star_len = len;
  frame.awaiting_body = false;
  i += len;
}

bool handle_comprehension_atom(std::string& s, size_t& i, char c,
                               std::vector<ComprehensionFrame>& stack) {
  if (c == '#') {
    skip_line_comment(s, i);
    return true;
  }
  if (c == '\'' || c == '"') {
    mark_body_started(stack);
    skip_string(s, i);
    return true;
  }
  if (c == '\\' && skip_line_continuation(s, i, s.size())) return true;
  if (is_ident_char(static_cast<unsigned char>(c))) {
    handle_comprehension_ident(s, i, stack);
    return true;
  }
  if (is_group_open(c)) {
    mark_body_started(stack);
    stack.push_back(ComprehensionFrame{.opener = c});
    ++i;
    return true;
  }
  if (c == ':' && !stack.empty()) {
    if (stack.back().opener == '{') stack.back().has_colon = true;
    stack.back().awaiting_body = false;
    ++i;
    return true;
  }
  if (is_group_close(c) && !stack.empty()) {
    close_comprehension_frame(s, stack);
    ++i;
    return true;
  }
  if (c == '*' && !stack.empty() && stack.back().awaiting_body) {
    handle_comprehension_star(s, i, stack.back());
    return true;
  }
  return false;
}

void advance_comprehension_char(std::string& s, size_t& i,
                                std::vector<ComprehensionFrame>& stack) {
  const char c = s[i];
  if (handle_comprehension_atom(s, i, c, stack)) return;
  if (is_python_blank_char(c)) {
    ++i;
    return;
  }
  mark_body_started(stack);
  ++i;
}

// PEP 798 unpacking in comprehension bodies is not in the pinned grammar.
// Blank only the leading splat of a valid comprehension body in place.
void blank_comprehension_splats(std::string& s) {
  std::vector<ComprehensionFrame> stack;
  for (size_t i = skip_bom(s); i < s.size();)
    advance_comprehension_char(s, i, stack);
}

void blank_fstring_splats(std::string& s);

bool is_fstring_prefix(const std::string& s, size_t start, size_t quote_pos,
                       bool boundary) {
  if (!boundary) return false;
  std::string prefix;
  for (size_t k = start; k < quote_pos; ++k) {
    const char ch = s[k];
    prefix.push_back(
      static_cast<char>(ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch));
  }
  return prefix == "f" || prefix == "fr" || prefix == "rf" || prefix == "t" ||
         prefix == "tr" || prefix == "rt";
}

bool consume_fstring_field(std::string& s, size_t& i) {
  if (s[i] != '{' || starts_doubled_char(s, i, '{')) return false;
  size_t close = 0;
  if (!find_fstring_field_end(s, i + 1, close)) {
    i = s.size();
    return true;
  }
  std::string expr = s.substr(i + 1, close - (i + 1));
  blank_fstring_splats(expr);
  blank_comprehension_splats(expr);
  s.replace(i + 1, close - (i + 1), expr);
  i = close + 1;
  return true;
}

bool match_fstring_quote(const std::string& s, size_t& i, char quote,
                         bool triple) {
  if (!triple) {
    if (s[i] != quote) return false;
    ++i;
    return true;
  }
  if (s[i] != quote || !is_triple_quote(s, i, quote)) return false;
  i += 3;
  return true;
}

void scan_fstring_literal(std::string& s, size_t& i) {
  const char quote = s[i];
  const bool triple = is_triple_quote(s, i, quote);
  i += triple ? 3 : 1;
  while (i < s.size()) {
    if (s[i] == '\\') {
      skip_escape_sequence(s, i, quote);
      continue;
    }
    if (consume_fstring_field(s, i)) continue;
    if (starts_doubled_char(s, i, '{')) {
      i += 2;
      continue;
    }
    if (starts_doubled_char(s, i, '}')) {
      i += 2;
      continue;
    }
    if (match_fstring_quote(s, i, quote, triple)) return;
    ++i;
  }
}

void advance_fstring_source(std::string& s, size_t& i) {
  const char c = s[i];
  if (c == '#') {
    skip_line_comment(s, i);
    return;
  }
  if (is_ident_char(static_cast<unsigned char>(c))) {
    consume_identifier_view(s, i);
    return;
  }
  if (c != '\'' && c != '"') {
    ++i;
    return;
  }
  const size_t bom = skip_bom(s);
  const size_t start = string_prefix_start(s, i, 0);
  const bool boundary = is_prefix_boundary(s, start, bom);
  if (!is_fstring_prefix(s, start, i, boundary)) {
    skip_string(s, i);
    return;
  }
  scan_fstring_literal(s, i);
}

void blank_fstring_splats(std::string& s) {
  for (size_t i = skip_bom(s); i < s.size();) advance_fstring_source(s, i);
}

size_t skip_space_continuation(const std::string& s, size_t p) {
  while (p < s.size()) {
    if (is_python_hspace(s[p]) || s[p] == '\r') {
      ++p;
      continue;
    }
    if (skip_line_continuation(s, p, s.size())) continue;
    break;
  }
  return p;
}

size_t skip_trivia(const std::string& s, size_t p, size_t limit) {
  while (p < limit) {
    if (is_python_blank_char(s[p])) {
      ++p;
      continue;
    }
    if (skip_line_continuation(s, p, limit)) continue;
    if (s[p] == '#') {
      skip_line_comment_until(s, p, limit);
      continue;
    }
    break;
  }
  return p;
}

bool python_reserved_name(std::string_view name) {
  static constexpr std::array<std::string_view, 35> kKeywords = {
    "False",  "None",   "True",    "and",      "as",       "assert", "async",
    "await",  "break",  "class",   "continue", "def",      "del",    "elif",
    "else",   "except", "finally", "for",      "from",     "global", "if",
    "import", "in",     "is",      "lambda",   "nonlocal", "not",    "or",
    "pass",   "raise",  "return",  "try",      "while",    "with",   "yield"};
  for (std::string_view kw : kKeywords)
    if (name == kw) return true;
  return false;
}

size_t find_bracket_close(const std::string& s, size_t open) {
  int depth = 0;
  size_t j = open;
  while (j < s.size()) {
    if (s[j] == '#') {
      skip_line_comment(s, j);
      continue;
    }
    if (s[j] == '\'' || s[j] == '"') {
      skip_string(s, j);
      continue;
    }
    if (s[j] == '[') {
      ++depth;
    } else if (s[j] == ']') {
      --depth;
      if (depth == 0) return j;
    }
    ++j;
  }
  return std::string::npos;
}

void rewrite_type_param_ident(std::string& s, size_t& k, size_t close,
                              int inner, bool has_eq, bool& in_lambda_header) {
  const size_t wstart = k;
  while (k < close && is_ident_char(static_cast<unsigned char>(s[k]))) ++k;
  const std::string_view word(s.data() + wstart, k - wstart);
  if (has_eq && word == "yield") s[wstart] = '?';
  if (inner == 0 && !in_lambda_header && has_eq && word == "lambda")
    in_lambda_header = true;
}

bool handle_type_param_group(char ch, size_t& k, int& inner) {
  if (is_group_open(ch)) {
    ++inner;
    ++k;
    return true;
  }
  if (is_group_close(ch)) {
    if (inner > 0) --inner;
    ++k;
    return true;
  }
  if (inner > 0) {
    ++k;
    return true;
  }
  return false;
}

bool handle_type_param_lambda(char ch, size_t& k, bool& in_lambda_header) {
  if (!in_lambda_header) return false;
  if (ch == ':') in_lambda_header = false;
  ++k;
  return true;
}

bool handle_type_param_walrus(std::string& s, size_t& k, size_t close, char ch,
                              bool has_eq) {
  if (ch != ':' || !has_eq || k + 1 >= close || s[k + 1] != '=') return false;
  s[k] = '?';
  ++k;
  return true;
}

bool handle_type_param_comma(size_t& k, char ch, bool& has_eq,
                             size_t& segment_start) {
  if (ch != ',') return false;
  has_eq = false;
  segment_start = k + 1;
  ++k;
  return true;
}

bool is_type_param_operator_char(char c) {
  return c == '=' || c == '<' || c == '>' || c == '!' || c == ':';
}

bool is_part_of_type_param_operator(const std::string& s, size_t k, size_t open,
                                    size_t close) {
  const bool previous = k > open + 1 && is_type_param_operator_char(s[k - 1]);
  const bool next = k + 1 < close && s[k + 1] == '=';
  return previous || next;
}

int count_leading_stars(const std::string& s, size_t start, size_t limit) {
  size_t p = skip_trivia(s, start, limit);
  int stars = 0;
  while (p < limit && s[p] == '*' && stars < 2) {
    ++stars;
    ++p;
    p = skip_trivia(s, p, limit);
  }
  return stars;
}

void handle_type_param_equals(std::string& s, size_t k, size_t open,
                              size_t close, char ch, size_t segment_start,
                              bool& has_eq) {
  if (ch != '=' || has_eq) return;
  if (is_part_of_type_param_operator(s, k, open, close)) return;
  const int lhs_stars = count_leading_stars(s, segment_start, k);
  const int rhs_stars = count_leading_stars(s, k + 1, close);
  const bool invalid = rhs_stars == 2 || (rhs_stars == 1 && lhs_stars != 1);
  s[k] = invalid ? '?' : ':';
  has_eq = true;
}

void advance_type_param_list(std::string& s, size_t& k, size_t open,
                             size_t close, int& inner, bool& has_eq,
                             bool& in_lambda_header, size_t& segment_start) {
  if (s[k] == '#') {
    skip_line_comment_until(s, k, close);
    return;
  }
  if (s[k] == '\'' || s[k] == '"') {
    skip_string(s, k);
    return;
  }
  const char ch = s[k];
  if (is_ident_char(static_cast<unsigned char>(ch))) {
    rewrite_type_param_ident(s, k, close, inner, has_eq, in_lambda_header);
    return;
  }
  if (handle_type_param_group(ch, k, inner)) return;
  if (handle_type_param_lambda(ch, k, in_lambda_header)) return;
  if (handle_type_param_walrus(s, k, close, ch, has_eq)) return;
  if (handle_type_param_comma(k, ch, has_eq, segment_start)) return;
  handle_type_param_equals(s, k, open, close, ch, segment_start, has_eq);
  ++k;
}

void rewrite_type_param_list(std::string& s, size_t open, size_t close) {
  int inner = 0;
  bool has_eq = false;
  bool in_lambda_header = false;
  size_t segment_start = open + 1;
  for (size_t k = open + 1; k < close;)
    advance_type_param_list(s, k, open, close, inner, has_eq, in_lambda_header,
                            segment_start);
}

bool consume_async_def(const std::string& s, size_t& i) {
  size_t q = skip_space_continuation(s, i);
  if (q >= s.size() || !is_ident_char(static_cast<unsigned char>(s[q])))
    return false;
  const std::string_view keyword = consume_identifier_view(s, q);
  if (keyword != "def") return false;
  i = q;
  return true;
}

bool try_rewrite_type_params_after_keyword(std::string& s, size_t& i) {
  size_t p = skip_space_continuation(s, i);
  if (p >= s.size() || !is_ident_char(static_cast<unsigned char>(s[p])))
    return false;
  const size_t name_start = p;
  while (p < s.size() && is_ident_char(static_cast<unsigned char>(s[p]))) ++p;
  if (python_reserved_name(
        std::string_view(s).substr(name_start, p - name_start)))
    return false;
  p = skip_space_continuation(s, p);
  if (p >= s.size() || s[p] != '[') return false;
  const size_t close = find_bracket_close(s, p);
  if (close == std::string::npos) return false;
  rewrite_type_param_list(s, p, close);
  i = close + 1;
  return true;
}

void process_type_param_statement_ident(std::string& s, size_t& i,
                                        bool& statement_start) {
  const std::string_view word = consume_identifier_view(s, i);
  if (!statement_start) return;
  statement_start = false;
  if (word == "async") {
    if (consume_async_def(s, i)) try_rewrite_type_params_after_keyword(s, i);
    return;
  }
  if (word != "def" && word != "class" && word != "type") return;
  try_rewrite_type_params_after_keyword(s, i);
}

bool handle_type_param_comment_or_string(std::string& s, size_t& i, char c,
                                         bool& statement_start) {
  if (c == '#') {
    skip_line_comment(s, i);
    return true;
  }
  if (c == '\'' || c == '"') {
    statement_start = false;
    skip_string(s, i);
    return true;
  }
  return false;
}

bool handle_type_param_newline(size_t& i, char c, bool& statement_start,
                               int bracket_depth) {
  if (c != '\n') return false;
  if (bracket_depth == 0) statement_start = true;
  ++i;
  return true;
}

bool handle_type_param_bracket(size_t& i, char c, bool& statement_start,
                               int& bracket_depth) {
  if (is_group_open(c)) {
    ++bracket_depth;
    statement_start = false;
    ++i;
    return true;
  }
  if (!is_group_close(c)) return false;
  if (bracket_depth > 0) --bracket_depth;
  statement_start = false;
  ++i;
  return true;
}

bool handle_type_param_delim_or_space(size_t& i, char c, bool& statement_start,
                                      int bracket_depth) {
  if ((c == ';' || c == ':') && bracket_depth == 0) {
    statement_start = true;
    ++i;
    return true;
  }
  if (is_python_space_cr_ff(c)) {
    ++i;
    return true;
  }
  return false;
}

void advance_type_param_scan(std::string& s, size_t& i, bool& statement_start,
                             int& bracket_depth) {
  const char c = s[i];
  if (handle_type_param_comment_or_string(s, i, c, statement_start)) return;
  if (handle_type_param_newline(i, c, statement_start, bracket_depth)) return;
  if (handle_type_param_bracket(i, c, statement_start, bracket_depth)) return;
  if (handle_type_param_delim_or_space(i, c, statement_start, bracket_depth))
    return;
  if (!is_ident_char(static_cast<unsigned char>(c))) {
    statement_start = false;
    ++i;
    return;
  }
  process_type_param_statement_ident(s, i, statement_start);
}

// PEP 696 type parameter defaults are not in the pinned grammar. Rewrite the
// top-level `=` separator as a bound `:` in place, preserving offsets, lines,
// the default expression, and any syntax error inside it.
void rewrite_type_param_defaults(std::string& s) {
  bool statement_start = true;
  int bracket_depth = 0;
  for (size_t i = skip_bom(s); i < s.size();)
    advance_type_param_scan(s, i, statement_start, bracket_depth);
}

size_t skip_python_hspace(const std::string& s, size_t p) {
  while (p < s.size() && is_python_hspace(s[p])) ++p;
  return p;
}

bool skip_lazy_separator(const std::string& s, size_t from,
                         size_t& word_start) {
  word_start = skip_python_hspace(s, from);
  bool separated = word_start != from;
  while (word_start < s.size() && s[word_start] == '\\') {
    size_t next = word_start;
    if (!skip_line_continuation(s, next, s.size())) break;
    separated = true;
    word_start = skip_python_hspace(s, next);
  }
  return separated;
}

std::string_view next_identifier_word(const std::string& s, size_t pos) {
  size_t end = pos;
  while (end < s.size() && is_ident_char(static_cast<unsigned char>(s[end])))
    ++end;
  return std::string_view(s).substr(pos, end - pos);
}

void handle_lazy_identifier(std::string& s, size_t& i, bool statement_start) {
  const size_t start = i;
  const std::string_view word = consume_identifier_view(s, i);
  if (!statement_start || word != "lazy") return;
  size_t word_start = 0;
  const bool separated = skip_lazy_separator(s, i, word_start);
  const std::string_view next = next_identifier_word(s, word_start);
  if (!separated || (next != "import" && next != "from")) return;
  s[start] = 'p';
  s[start + 1] = 'a';
  s[start + 2] = 's';
  s[start + 3] = 's';
  s[start + 4] = ';';
  i = start + 5;
}

bool handle_lazy_delim_or_space(std::string& s, size_t& i, char c,
                                bool& statement_start, int bracket_depth) {
  if ((c == ';' || c == ':') && bracket_depth == 0) {
    statement_start = true;
    ++i;
    return true;
  }
  if (c == '\\' && bracket_depth == 0 && skip_line_continuation(s, i, s.size()))
    return true;
  if (is_python_space_cr_ff(c) && statement_start) {
    ++i;
    return true;
  }
  return false;
}

void advance_lazy_import_char(std::string& s, size_t& i, bool& statement_start,
                              int& bracket_depth) {
  const char c = s[i];
  if (handle_type_param_comment_or_string(s, i, c, statement_start)) return;
  if (handle_type_param_newline(i, c, statement_start, bracket_depth)) return;
  if (handle_type_param_bracket(i, c, statement_start, bracket_depth)) return;
  if (handle_lazy_delim_or_space(s, i, c, statement_start, bracket_depth))
    return;
  if (!is_ident_char(static_cast<unsigned char>(c))) {
    statement_start = false;
    ++i;
    return;
  }
  handle_lazy_identifier(s, i, statement_start);
  statement_start = false;
}

// The pinned tree-sitter-python release does not parse PEP 810 lazy imports.
// Replace the lazy keyword in place to preserve byte offsets and lines.
void rewrite_lazy_imports(std::string& s) {
  bool statement_start = true;
  int bracket_depth = 0;
  for (size_t i = skip_bom(s); i < s.size();)
    advance_lazy_import_char(s, i, statement_start, bracket_depth);
}

std::string normalize_python_source(std::string source) {
  blank_fstring_splats(source);
  blank_comprehension_splats(source);
  rewrite_type_param_defaults(source);
  rewrite_lazy_imports(source);
  return source;
}

bool decode_utf8_lead(unsigned char c, size_t& len, uint32_t& cp) {
  const auto uc = static_cast<unsigned int>(c);
  if ((uc & 0xE0u) == 0xC0u) {
    len = 2;
    cp = uc & 0x1Fu;
    return true;
  }
  if ((uc & 0xF0u) == 0xE0u) {
    len = 3;
    cp = uc & 0x0Fu;
    return true;
  }
  if ((uc & 0xF8u) == 0xF0u) {
    len = 4;
    cp = uc & 0x07u;
    return true;
  }
  return false;
}

bool valid_utf8_codepoint(uint32_t cp, size_t len) {
  if ((len == 2 && cp < 0x80u) || (len == 3 && cp < 0x800u) ||
      (len == 4 && cp < 0x10000u) || cp > 0x10FFFFu ||
      (cp >= 0xD800u && cp <= 0xDFFFu))
    return false;
  return true;
}

bool consume_utf8_sequence(std::string_view bytes, size_t& i, size_t len,
                           uint32_t cp) {
  if (i + len > bytes.size()) return false;
  for (size_t k = 1; k < len; ++k) {
    const auto cc = static_cast<unsigned char>(bytes[i + k]);
    const auto ucc = static_cast<unsigned int>(cc);
    if ((ucc & 0xC0u) != 0x80u) return false;
    cp = (cp << 6u) | (ucc & 0x3Fu);
  }
  if (!valid_utf8_codepoint(cp, len)) return false;
  i += len;
  return true;
}

bool valid_utf8(std::string_view bytes) {
  size_t i = 0;
  while (i < bytes.size()) {
    const auto c = static_cast<unsigned char>(bytes[i]);
    if (c < 0x80) {
      ++i;
      continue;
    }
    size_t len = 0;
    uint32_t cp = 0u;
    if (!decode_utf8_lead(c, len, cp)) return false;
    if (!consume_utf8_sequence(bytes, i, len, cp)) return false;
  }
  return true;
}

enum class Codec : std::uint8_t { Utf8, Latin1, AsciiCompatible };

std::string normalize_codec_name(const std::string& raw) {
  std::string out;
  bool punct = false;
  for (char ch : raw) {
    char c = ch;
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    const bool alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    if (alnum || c == '.') {
      if (punct && !out.empty()) out.push_back('_');
      out.push_back(c);
      punct = false;
    } else {
      punct = true;
    }
  }
  return out;
}

template <size_t N>
bool codec_name_matches_any(std::string_view value,
                            const std::array<std::string_view, N>& names) {
  for (std::string_view n : names)
    if (value == n) return true;
  return false;
}

template <size_t A, size_t C>
bool matches_codec_alias(std::string_view name, std::string_view dotted,
                         const std::array<std::string_view, A>& aliases,
                         const std::array<std::string_view, C>& canonical) {
  if (codec_name_matches_any(name, canonical)) return true;
  if (codec_name_matches_any(name, aliases)) return true;
  if (dotted == name) return false;
  return codec_name_matches_any(dotted, aliases);
}

std::string codec_dotted_name(const std::string& name) {
  std::string dotted = name;
  for (char& c : dotted)
    if (c == '.') c = '_';
  return dotted;
}

std::string codec_normal_cookie_name(const std::string& raw) {
  std::string normal = raw.substr(0, 12);
  for (char& c : normal) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    if (c == '_') c = '-';
  }
  return normal;
}

bool is_direct_utf8_cookie(const std::string& normal) {
  return normal == "utf-8" || normal.starts_with("utf-8-");
}

bool is_direct_latin1_cookie(const std::string& normal) {
  if (normal == "latin-1" || normal == "iso-8859-1" || normal == "iso-latin-1")
    return true;
  return normal.starts_with("latin-1-") || normal.starts_with("iso-8859-1-") ||
         normal.starts_with("iso-latin-1-");
}

Codec codec_named(const std::string& raw) {
  const std::string name = normalize_codec_name(raw);
  const std::string dotted = codec_dotted_name(name);
  // Match CPython tokenize._get_normal_name on the raw cookie name before
  // alias normalization collapses punctuation.
  const std::string normal = codec_normal_cookie_name(raw);
  if (is_direct_utf8_cookie(normal)) return Codec::Utf8;
  if (is_direct_latin1_cookie(normal)) return Codec::Latin1;

  constexpr std::array<std::string_view, 2> kUtf8Canonical = {
    "utf_8",
    "utf_8_sig",
  };
  constexpr std::array<std::string_view, 6> kUtf8Aliases = {
    "cp65001", "u8", "utf", "utf8", "utf8_ucs2", "utf8_ucs4",
  };
  if (matches_codec_alias(name, dotted, kUtf8Aliases, kUtf8Canonical))
    return Codec::Utf8;

  constexpr std::array<std::string_view, 1> kLatin1Canonical = {
    "latin_1",
  };
  constexpr std::array<std::string_view, 12> kLatin1Aliases = {
    "8859",       "cp819",     "csisolatin1", "ibm819",
    "iso8859",    "iso8859_1", "iso_8859_1",  "iso_8859_1_1987",
    "iso_ir_100", "l1",        "latin",       "latin1",
  };
  if (matches_codec_alias(name, dotted, kLatin1Aliases, kLatin1Canonical))
    return Codec::Latin1;

  constexpr std::array<std::string_view, 78> kAsciiCanonical = {
    "ascii",          "big5",       "big5hkscs",    "cp1006",
    "cp1125",         "cp1250",     "cp1251",       "cp1252",
    "cp1253",         "cp1254",     "cp1255",       "cp1256",
    "cp1257",         "cp1258",     "cp437",        "cp720",
    "cp737",          "cp775",      "cp850",        "cp852",
    "cp855",          "cp856",      "cp857",        "cp858",
    "cp860",          "cp861",      "cp862",        "cp863",
    "cp865",          "cp866",      "cp869",        "cp874",
    "cp932",          "cp949",      "cp950",        "euc_jis_2004",
    "euc_jisx0213",   "euc_jp",     "euc_kr",       "gb18030",
    "gb2312",         "gbk",        "hp_roman8",    "iso8859_10",
    "iso8859_11",     "iso8859_13", "iso8859_14",   "iso8859_15",
    "iso8859_16",     "iso8859_2",  "iso8859_3",    "iso8859_4",
    "iso8859_5",      "iso8859_6",  "iso8859_7",    "iso8859_8",
    "iso8859_9",      "johab",      "koi8_r",       "koi8_t",
    "koi8_u",         "kz1048",     "mac_arabic",   "mac_croatian",
    "mac_cyrillic",   "mac_farsi",  "mac_greek",    "mac_iceland",
    "mac_latin2",     "mac_roman",  "mac_romanian", "mac_turkish",
    "palmos",         "ptcp154",    "shift_jis",    "shift_jis_2004",
    "shift_jisx0213", "tis_620",
  };
  constexpr std::array<std::string_view, 242> kAsciiAliases = {
    "1125",
    "1250",
    "1251",
    "1252",
    "1253",
    "1254",
    "1255",
    "1256",
    "1257",
    "1258",
    "437",
    "646",
    "775",
    "850",
    "852",
    "855",
    "857",
    "858",
    "860",
    "861",
    "862",
    "863",
    "865",
    "866",
    "869",
    "874",
    "932",
    "936",
    "949",
    "950",
    "ansi_x3.4_1968",
    "ansi_x3.4_1986",
    "ansi_x3_4_1968",
    "arabic",
    "asmo_708",
    "big5_hkscs",
    "big5_tw",
    "chinese",
    "cp1051",
    "cp1361",
    "cp154",
    "cp367",
    "cp866u",
    "cp936",
    "cp_gr",
    "cp_is",
    "csascii",
    "csbig5",
    "cseuckr",
    "cshproman8",
    "csibm855",
    "csibm857",
    "csibm858",
    "csibm860",
    "csibm861",
    "csibm863",
    "csibm865",
    "csibm866",
    "csibm869",
    "csiso58gb231280",
    "csisolatin2",
    "csisolatin3",
    "csisolatin4",
    "csisolatin5",
    "csisolatin6",
    "csisolatinarabic",
    "csisolatincyrillic",
    "csisolatingreek",
    "csisolatinhebrew",
    "cskoi8r",
    "cspc775baltic",
    "cspc850multilingual",
    "cspc862latinhebrew",
    "cspc8codepage437",
    "cspcp852",
    "csptcp154",
    "csshiftjis",
    "cyrillic",
    "cyrillic_asian",
    "ecma_114",
    "ecma_118",
    "elot_928",
    "euc_cn",
    "euc_jis2004",
    "euccn",
    "eucgb2312_cn",
    "eucjis2004",
    "eucjisx0213",
    "eucjp",
    "euckr",
    "gb18030_2000",
    "gb2312_1980",
    "gb2312_80",
    "greek",
    "greek8",
    "hebrew",
    "hkscs",
    "ibm1051",
    "ibm1125",
    "ibm367",
    "ibm437",
    "ibm775",
    "ibm850",
    "ibm852",
    "ibm855",
    "ibm857",
    "ibm858",
    "ibm860",
    "ibm861",
    "ibm862",
    "ibm863",
    "ibm865",
    "ibm866",
    "ibm869",
    "iso646_us",
    "iso_646.irv_1991",
    "iso_8859_10",
    "iso_8859_10_1992",
    "iso_8859_11",
    "iso_8859_11_2001",
    "iso_8859_13",
    "iso_8859_14",
    "iso_8859_14_1998",
    "iso_8859_15",
    "iso_8859_16",
    "iso_8859_16_2001",
    "iso_8859_2",
    "iso_8859_2_1987",
    "iso_8859_3",
    "iso_8859_3_1988",
    "iso_8859_4",
    "iso_8859_4_1988",
    "iso_8859_5",
    "iso_8859_5_1988",
    "iso_8859_6",
    "iso_8859_6_1987",
    "iso_8859_7",
    "iso_8859_7_1987",
    "iso_8859_8",
    "iso_8859_8_1988",
    "iso_8859_8_e",
    "iso_8859_8_i",
    "iso_8859_9",
    "iso_8859_9_1989",
    "iso_celtic",
    "iso_ir_101",
    "iso_ir_109",
    "iso_ir_110",
    "iso_ir_126",
    "iso_ir_127",
    "iso_ir_138",
    "iso_ir_144",
    "iso_ir_148",
    "iso_ir_157",
    "iso_ir_166",
    "iso_ir_199",
    "iso_ir_226",
    "iso_ir_58",
    "iso_ir_6",
    "jisx0213",
    "korean",
    "ks_c_5601",
    "ks_c_5601_1987",
    "ks_x_1001",
    "ksc5601",
    "ksx1001",
    "kz_1048",
    "l10",
    "l2",
    "l3",
    "l4",
    "l5",
    "l6",
    "l7",
    "l8",
    "l9",
    "latin10",
    "latin2",
    "latin3",
    "latin4",
    "latin5",
    "latin6",
    "latin7",
    "latin8",
    "latin9",
    "mac_centeuro",
    "maccentraleurope",
    "maccyrillic",
    "macgreek",
    "maciceland",
    "macintosh",
    "maclatin2",
    "macroman",
    "macturkish",
    "ms1361",
    "ms874",
    "ms932",
    "ms936",
    "ms949",
    "ms950",
    "ms_kanji",
    "mskanji",
    "pt154",
    "r8",
    "rk1048",
    "roman8",
    "ruscii",
    "s_jis",
    "s_jis_2004",
    "s_jisx0213",
    "shiftjis",
    "shiftjis2004",
    "shiftjisx0213",
    "sjis",
    "sjis_2004",
    "sjisx0213",
    "strk1048_2002",
    "thai",
    "tis620",
    "tis_620_0",
    "tis_620_2529_0",
    "tis_620_2529_1",
    "u_jis",
    "uhc",
    "ujis",
    "us",
    "us_ascii",
    "windows_1250",
    "windows_1251",
    "windows_1252",
    "windows_1253",
    "windows_1254",
    "windows_1255",
    "windows_1256",
    "windows_1257",
    "windows_1258",
    "windows_31j",
    "windows_874",
    "x_mac_japanese",
    "x_mac_korean",
    "x_mac_simp_chinese",
    "x_mac_trad_chinese",
  };
  if (matches_codec_alias(name, dotted, kAsciiAliases, kAsciiCanonical))
    return Codec::AsciiCompatible;

  throw std::runtime_error("declares the '" + raw +
                           "' encoding, which cognity cannot decode");
}

bool is_cookie_ascii(std::string_view line) {
  for (char c : line)
    if (static_cast<unsigned char>(c) >= 0x80) return false;
  return true;
}

bool is_cookie_name_char(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
}

bool read_cookie_name_at(std::string_view line, size_t pos, std::string& out) {
  size_t q = pos;
  while (q < line.size() && (line[q] == ' ' || line[q] == '\t')) ++q;
  const size_t start = q;
  while (q < line.size() && is_cookie_name_char(line[q])) ++q;
  if (q == start) return false;
  out.assign(line.substr(start, q - start));
  return true;
}

bool try_find_cookie(std::string_view line, size_t& p, std::string& out) {
  const size_t pos = line.find("coding", p);
  if (pos == std::string_view::npos) {
    p = line.size();
    return false;
  }
  const size_t q = pos + 6;
  if (q < line.size() && (line[q] == ':' || line[q] == '=') &&
      read_cookie_name_at(line, q + 1, out))
    return true;
  p = pos + 6;
  return false;
}

bool find_cookie(std::string_view line, std::string& out) {
  if (!is_cookie_ascii(line)) return false;
  size_t p = 0;
  while (p < line.size() &&
         (line[p] == ' ' || line[p] == '\t' || line[p] == '\f'))
    ++p;
  if (p >= line.size() || line[p] != '#') return false;
  ++p;
  while (p < line.size())
    if (try_find_cookie(line, p, out)) return true;
  return false;
}

bool blank_or_comment_line(std::string_view line) {
  size_t p = 0;
  while (p < line.size() &&
         (line[p] == ' ' || line[p] == '\t' || line[p] == '\f'))
    ++p;
  return p == line.size() || line[p] == '#' || line[p] == '\r';
}

Codec declared_codec(std::string_view body) {
  const size_t first_end = body.find('\n');
  const std::string_view first =
    first_end == std::string_view::npos ? body : body.substr(0, first_end);
  std::string cookie;
  if (find_cookie(first, cookie)) return codec_named(cookie);
  if (!blank_or_comment_line(first)) return Codec::Utf8;
  if (first_end == std::string_view::npos) return Codec::Utf8;
  const std::string_view rest = body.substr(first_end + 1);
  const size_t second_end = rest.find('\n');
  const std::string_view second =
    second_end == std::string_view::npos ? rest : rest.substr(0, second_end);
  if (find_cookie(second, cookie)) return codec_named(cookie);
  return Codec::Utf8;
}

Codec resolve_python_codec(std::string_view bytes, std::string_view& body) {
  const bool has_bom = bytes.starts_with(kUtf8Bom);
  body = has_bom ? bytes.substr(kUtf8Bom.size()) : bytes;
  const Codec codec = declared_codec(body);
  if (has_bom && codec != Codec::Utf8)
    throw std::runtime_error("has a UTF-8 BOM but declares another encoding");
  return codec;
}

std::string decode_latin1_body(std::string_view body) {
  std::string decoded;
  decoded.reserve(body.size() * 2);
  for (unsigned char c : body) {
    if (c < 0x80) {
      decoded.push_back(static_cast<char>(c));
    } else {
      const auto uc = static_cast<unsigned int>(c);
      decoded.push_back(static_cast<char>(0xC0u | (uc >> 6u)));
      decoded.push_back(static_cast<char>(0x80u | (uc & 0x3Fu)));
    }
  }
  return decoded;
}

std::string decode_ascii_compatible_body(std::string_view body) {
  for (unsigned char c : body) {
    if (c >= 0x80)
      throw std::runtime_error(
        "declares an encoding cognity decodes only for ASCII text");
  }
  return std::string(body);
}

std::string decode_python_source(const std::string& bytes) {
  std::string_view body;
  const Codec codec = resolve_python_codec(bytes, body);
  if (codec == Codec::Utf8) {
    if (!valid_utf8(bytes))
      throw std::runtime_error(
        "is not valid UTF-8 and declares no other encoding");
    return bytes;
  }
  if (codec == Codec::Latin1) return decode_latin1_body(body);
  return decode_ascii_compatible_body(body);
}

}  // namespace

std::string load_file_content(std::string& path) {
  std::ifstream file;
  std::stringstream buffer;

  file.open(path, std::ios::binary);
  if (file.fail()) {
    throw std::runtime_error("Failed to open file: " + path);
  }

  buffer << file.rdbuf();
  file.close();

  return buffer.str();
}

std::string normalize_decoded_source(const std::string& decoded,
                                     Language lang) {
  std::string source = decoded;
  if (source.starts_with(kUtf8Bom)) source.erase(0, kUtf8Bom.size());
  if (lang != Language::Python) return source;
  return normalize_python_source(std::move(source));
}

SourceDecoding decode_source_pair(const std::string& bytes, Language lang) {
  if (lang == Language::Python) {
    std::string decoded = decode_python_source(bytes);
    std::string normalized = normalize_decoded_source(decoded, lang);
    return SourceDecoding{.decoded = std::move(decoded),
                          .normalized = std::move(normalized)};
  }
  if (!valid_utf8(bytes)) throw std::runtime_error("is not valid UTF-8");
  const std::string_view view(bytes);
  std::string decoded = view.starts_with(kUtf8Bom)
                          ? std::string(view.substr(kUtf8Bom.size()))
                          : std::string(bytes);
  return SourceDecoding{.decoded = decoded, .normalized = decoded};
}

std::string decode_source(const std::string& bytes, Language lang) {
  return decode_source_pair(bytes, lang).normalized;
}

void decode_utf8_for_latin1(const std::string& utf8, size_t i, size_t& len,
                            uint32_t& cp) {
  const auto c = static_cast<unsigned char>(utf8[i]);
  if ((c & 0xE0u) == 0xC0u) {
    len = 2;
    cp = c & 0x1Fu;
  } else if ((c & 0xF0u) == 0xE0u) {
    len = 3;
    cp = c & 0x0Fu;
  } else {
    len = 4;
    cp = c & 0x07u;
  }
  for (size_t k = 1; k < len; ++k)
    cp = (cp << 6u) | (static_cast<unsigned char>(utf8[i + k]) & 0x3Fu);
}

std::string encode_latin1_text(const std::string& utf8) {
  std::string out;
  out.reserve(utf8.size());
  size_t i = 0;
  while (i < utf8.size()) {
    const auto c = static_cast<unsigned char>(utf8[i]);
    if (c < 0x80) {
      out.push_back(static_cast<char>(c));
      ++i;
      continue;
    }
    size_t len = 0;
    uint32_t cp = 0u;
    decode_utf8_for_latin1(utf8, i, len, cp);
    if (cp > 0xFFu)
      throw std::runtime_error("replacement text cannot be encoded in latin-1");
    out.push_back(static_cast<char>(cp));
    i += len;
  }
  return out;
}

std::string encode_ascii_text(const std::string& utf8) {
  for (unsigned char c : utf8)
    if (c >= 0x80)
      throw std::runtime_error(
        "replacement text cannot be encoded in the declared ASCII encoding");
  return utf8;
}

std::string encode_source_text(const std::string& utf8,
                               const std::string& raw_reference,
                               Language lang) {
  if (!valid_utf8(utf8))
    throw std::runtime_error("replacement text is not valid UTF-8");
  if (lang != Language::Python) return utf8;
  std::string_view body;
  const Codec codec = resolve_python_codec(raw_reference, body);
  if (codec == Codec::Utf8) return utf8;
  if (codec == Codec::Latin1) return encode_latin1_text(utf8);
  return encode_ascii_text(utf8);
}
