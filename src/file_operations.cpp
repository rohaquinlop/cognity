#include "../include/file_operations.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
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

bool find_fstring_field_end(const std::string& s, size_t start,
                            size_t& close_pos);

void skip_string(const std::string& s, size_t& i) {
  const size_t bom = skip_bom(s);
  size_t start = i;
  while (start > bom && i - start < 3) {
    const char p = s[start - 1];
    if (p == 'r' || p == 'R' || p == 'b' || p == 'B' || p == 'u' || p == 'U' ||
        p == 'f' || p == 'F' || p == 't' || p == 'T')
      --start;
    else
      break;
  }
  const bool boundary =
    start == bom || !is_ident_char(static_cast<unsigned char>(s[start - 1]));
  bool is_f = false;
  if (boundary)
    for (size_t k = start; k < i; ++k)
      is_f = is_f || s[k] == 'f' || s[k] == 'F' || s[k] == 't' || s[k] == 'T';
  const char quote = s[i];
  const bool triple =
    i + 2 < s.size() && s[i + 1] == quote && s[i + 2] == quote;
  i += triple ? 3 : 1;
  while (i < s.size()) {
    if (s[i] == '\\') {
      if (i + 1 < s.size()) {
        const char next = s[i + 1];
        if (next == quote || next == '\\' || next == '\n' || next == '\r') {
          if (next == '\r' && i + 2 < s.size() && s[i + 2] == '\n')
            i += 3;
          else
            i += 2;
          continue;
        }
      }
      ++i;
      continue;
    }
    if (is_f && s[i] == '{' && !(i + 1 < s.size() && s[i + 1] == '{')) {
      size_t close = 0;
      if (!find_fstring_field_end(s, i + 1, close)) {
        i = s.size();
        return;
      }
      i = close + 1;
      continue;
    }
    if (s[i] == '{' && i + 1 < s.size() && s[i + 1] == '{') {
      i += 2;
      continue;
    }
    if (s[i] == '}' && i + 1 < s.size() && s[i + 1] == '}') {
      i += 2;
      continue;
    }
    if (!triple && s[i] == quote) {
      ++i;
      return;
    }
    if (triple && s[i] == quote && i + 2 < s.size() && s[i + 1] == quote &&
        s[i + 2] == quote) {
      i += 3;
      return;
    }
    if (!triple && s[i] == '\n') return;
    ++i;
  }
}

bool find_fstring_field_end(const std::string& s, size_t start,
                            size_t& close_pos) {
  struct Field {
    bool in_format{false};
    int paren{0};
    int bracket{0};
    int brace{0};
  };
  std::vector<Field> stack(1);
  size_t j = start;
  while (j < s.size()) {
    Field& f = stack.back();
    const char c = s[j];
    if (!f.in_format && c == '#') {
      while (j < s.size() && s[j] != '\n') ++j;
      continue;
    }
    if (!f.in_format && (c == '\'' || c == '"')) {
      skip_string(s, j);
      continue;
    }
    if (!f.in_format) {
      if (c == '(') {
        ++f.paren;
        ++j;
        continue;
      }
      if (c == ')') {
        if (f.paren > 0) --f.paren;
        ++j;
        continue;
      }
      if (c == '[') {
        ++f.bracket;
        ++j;
        continue;
      }
      if (c == ']') {
        if (f.bracket > 0) --f.bracket;
        ++j;
        continue;
      }
      if (c == '{') {
        ++f.brace;
        ++j;
        continue;
      }
      if (c == '}') {
        if (f.brace > 0) {
          --f.brace;
          ++j;
          continue;
        }
        if (stack.size() == 1) {
          close_pos = j;
          return true;
        }
        stack.pop_back();
        ++j;
        continue;
      }
      if (c == ':' && f.paren == 0 && f.bracket == 0 && f.brace == 0) {
        f.in_format = true;
        ++j;
        continue;
      }
      ++j;
      continue;
    }
    if (c == '{') {
      stack.push_back(Field{});
      ++j;
      continue;
    }
    if (c == '}') {
      if (stack.size() == 1) {
        close_pos = j;
        return true;
      }
      stack.pop_back();
      ++j;
      continue;
    }
    ++j;
  }
  return false;
}

// PEP 798 unpacking in comprehension bodies is valid Python 3.15 syntax that
// the pinned tree-sitter grammar does not parse. Blank only the leading splat
// of a comprehension body, preserving every byte offset and line.
void blank_comprehension_splats(std::string& s) {
  struct Frame {
    char opener{'('};
    bool has_colon{false};
    bool awaiting_body{true};
    bool has_star{false};
    size_t star_pos{0};
    size_t star_len{0};
    bool saw_for{false};
  };
  std::vector<Frame> stack;
  for (size_t i = skip_bom(s); i < s.size();) {
    const char c = s[i];
    if (c == '#') {
      while (i < s.size() && s[i] != '\n') ++i;
      continue;
    }
    if (c == '\'' || c == '"') {
      if (!stack.empty()) stack.back().awaiting_body = false;
      skip_string(s, i);
      continue;
    }
    if (c == '\\') {
      size_t next = i + 1;
      if (next < s.size() && s[next] == '\r') ++next;
      if (next < s.size() && s[next] == '\n') {
        i = next + 1;
        continue;
      }
    }
    if (is_ident_char(static_cast<unsigned char>(c))) {
      const size_t start = i;
      while (i < s.size() && is_ident_char(static_cast<unsigned char>(s[i])))
        ++i;
      if (!stack.empty()) {
        stack.back().awaiting_body = false;
        if (std::string_view(s).substr(start, i - start) == "for")
          stack.back().saw_for = true;
      }
      continue;
    }
    if (c == '[' || c == '{' || c == '(') {
      if (!stack.empty()) stack.back().awaiting_body = false;
      stack.push_back(Frame{.opener = c});
      ++i;
      continue;
    }
    if (c == ':' && !stack.empty()) {
      if (stack.back().opener == '{') stack.back().has_colon = true;
      stack.back().awaiting_body = false;
      ++i;
      continue;
    }
    if (c == ']' || c == '}' || c == ')') {
      if (!stack.empty()) {
        Frame frame = stack.back();
        stack.pop_back();
        const bool valid_splat =
          frame.opener == '{' ? !frame.has_colon : frame.star_len == 1;
        if (frame.has_star && frame.saw_for) {
          if (valid_splat) {
            for (size_t k = 0; k < frame.star_len; ++k)
              s[frame.star_pos + k] = ' ';
          } else if (frame.opener == '{' && frame.has_colon) {
            s[frame.star_pos] = '?';
          }
        }
      }
      ++i;
      continue;
    }
    if (c == '*' && !stack.empty() && stack.back().awaiting_body) {
      Frame& frame = stack.back();
      const size_t len = (i + 1 < s.size() && s[i + 1] == '*') ? 2 : 1;
      if (i + len < s.size() && s[i + len] == '*') {
        frame.awaiting_body = false;
        i += len;
        continue;
      }
      frame.has_star = true;
      frame.star_pos = i;
      frame.star_len = len;
      frame.awaiting_body = false;
      i += len;
      continue;
    }
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f') {
      ++i;
      continue;
    }
    if (!stack.empty()) stack.back().awaiting_body = false;
    ++i;
  }
}

// PEP 810 lazy imports are valid Python 3.15 syntax that the pinned
// tree-sitter grammar does not parse. Rewrite the statement keyword in place
// as `pass;` with the same byte length, so no complexity or line moves.
void rewrite_lazy_imports(std::string& s) {
  bool statement_start = true;
  int bracket_depth = 0;
  for (size_t i = skip_bom(s); i < s.size();) {
    const char c = s[i];
    if (c == '#') {
      while (i < s.size() && s[i] != '\n') ++i;
      continue;
    }
    if (c == '\'' || c == '"') {
      statement_start = false;
      skip_string(s, i);
      continue;
    }
    if (c == '\n') {
      if (bracket_depth == 0) statement_start = true;
      ++i;
      continue;
    }
    if (c == '[' || c == '{' || c == '(') {
      ++bracket_depth;
      statement_start = false;
      ++i;
      continue;
    }
    if (c == ']' || c == '}' || c == ')') {
      if (bracket_depth > 0) --bracket_depth;
      statement_start = false;
      ++i;
      continue;
    }
    if ((c == ';' || c == ':') && bracket_depth == 0) {
      statement_start = true;
      ++i;
      continue;
    }
    if (c == '\\' && bracket_depth == 0) {
      size_t next = i + 1;
      if (next < s.size() && s[next] == '\r') ++next;
      if (next < s.size() && s[next] == '\n') {
        i = next + 1;
        continue;
      }
    }
    if ((c == ' ' || c == '\t' || c == '\r' || c == '\f') && statement_start) {
      ++i;
      continue;
    }
    if (!is_ident_char(static_cast<unsigned char>(c))) {
      statement_start = false;
      ++i;
      continue;
    }
    const size_t start = i;
    while (i < s.size() && is_ident_char(static_cast<unsigned char>(s[i]))) ++i;
    const std::string_view word(s.data() + start, i - start);
    if (statement_start && word == "lazy") {
      auto skip_hspace = [&](size_t p) {
        while (p < s.size() && (s[p] == ' ' || s[p] == '\t')) ++p;
        return p;
      };
      size_t word_start = skip_hspace(i);
      bool separated = word_start != i;
      while (word_start < s.size() && s[word_start] == '\\') {
        size_t p = word_start + 1;
        if (p < s.size() && s[p] == '\r') ++p;
        if (p >= s.size() || s[p] != '\n') break;
        separated = true;
        word_start = skip_hspace(p + 1);
      }
      const size_t word_end = [&] {
        size_t p = word_start;
        while (p < s.size() && is_ident_char(static_cast<unsigned char>(s[p])))
          ++p;
        return p;
      }();
      const std::string_view next(s.data() + word_start, word_end - word_start);
      if (separated && (next == "import" || next == "from")) {
        s[start] = 'p';
        s[start + 1] = 'a';
        s[start + 2] = 's';
        s[start + 3] = 's';
        s[start + 4] = ';';
        i = start + 5;
        statement_start = false;
        continue;
      }
    }
    statement_start = false;
  }
}

// Python 3.14 template strings (t"...") are valid syntax the pinned grammar
// lacks. Rewrite the t prefix to f in place, preserving byte offsets, so the
// interpolation expressions parse and score as f-string expressions.
void rewrite_template_strings(std::string& s) {
  enum class PrevString : std::uint8_t { None, Template, Other };
  PrevString prev = PrevString::None;
  int bracket_depth = 0;
  const size_t bom = skip_bom(s);
  for (size_t i = bom; i < s.size();) {
    const char c = s[i];
    if (c == '#') {
      while (i < s.size() && s[i] != '\n') ++i;
      continue;
    }
    if (c == ' ' || c == '\t' || c == '\r' || c == '\f') {
      ++i;
      continue;
    }
    if (c == '\n') {
      if (bracket_depth == 0) prev = PrevString::None;
      ++i;
      continue;
    }
    if (c == '(' || c == '[' || c == '{') {
      ++bracket_depth;
      prev = PrevString::None;
      ++i;
      continue;
    }
    if (c == ')' || c == ']' || c == '}') {
      if (bracket_depth > 0) --bracket_depth;
      prev = PrevString::None;
      ++i;
      continue;
    }
    if (c == '\\') {
      size_t next = i + 1;
      if (next < s.size() && s[next] == '\r') ++next;
      if (next < s.size() && s[next] == '\n') {
        i = next + 1;
        continue;
      }
      prev = PrevString::None;
      ++i;
      continue;
    }
    if (is_ident_char(static_cast<unsigned char>(c))) {
      const size_t wstart = i;
      while (i < s.size() && is_ident_char(static_cast<unsigned char>(s[i])))
        ++i;
      bool prefix_before_quote = i < s.size() && (s[i] == '\'' || s[i] == '"');
      if (prefix_before_quote) {
        for (size_t k = wstart; k < i; ++k) {
          const char p = s[k];
          if (p != 'r' && p != 'R' && p != 'b' && p != 'B' && p != 'u' &&
              p != 'U' && p != 'f' && p != 'F' && p != 't' && p != 'T') {
            prefix_before_quote = false;
            break;
          }
        }
      }
      if (!prefix_before_quote) prev = PrevString::None;
      continue;
    }
    if (c != '\'' && c != '"') {
      prev = PrevString::None;
      ++i;
      continue;
    }
    size_t start = i;
    while (start > bom) {
      const char p = s[start - 1];
      if (p == 'r' || p == 'R' || p == 'b' || p == 'B' || p == 'u' ||
          p == 'U' || p == 'f' || p == 'F' || p == 't' || p == 'T')
        --start;
      else
        break;
    }
    const bool boundary =
      start == bom || !is_ident_char(static_cast<unsigned char>(s[start - 1]));
    std::string prefix;
    if (boundary)
      for (size_t k = start; k < i; ++k)
        prefix.push_back(static_cast<char>(
          s[k] >= 'A' && s[k] <= 'Z' ? s[k] - 'A' + 'a' : s[k]));
    const bool valid_t = prefix == "t" || prefix == "tr" || prefix == "rt";
    const bool valid_f = prefix == "f" || prefix == "fr" || prefix == "rf";
    const bool valid_plain = prefix.empty() || prefix == "r" || prefix == "u" ||
                             prefix == "b" || prefix == "br" || prefix == "rb";
    if (!boundary || (!valid_t && !valid_f && !valid_plain)) {
      if (boundary && !prefix.empty()) s[start] = '?';
      skip_string(s, i);
      prev = PrevString::None;
      continue;
    }
    const size_t quote_pos = i;
    const size_t corrupt_pos = prefix.empty() ? quote_pos : start;
    if (!valid_t && !valid_f) {
      const bool mixed = prev == PrevString::Template;
      skip_string(s, i);
      if (mixed) s[corrupt_pos] = '?';
      prev = mixed ? PrevString::None : PrevString::Other;
      continue;
    }
    const bool mixed = (prev == PrevString::Template && !valid_t) ||
                       (valid_t && prev == PrevString::Other);
    if (valid_t) {
      for (size_t k = start; k < i; ++k)
        if (s[k] == 't')
          s[k] = 'f';
        else if (s[k] == 'T')
          s[k] = 'F';
    }
    const char quote = c;
    const bool triple =
      i + 2 < s.size() && s[i + 1] == quote && s[i + 2] == quote;
    i += triple ? 3 : 1;
    while (i < s.size()) {
      if (s[i] == '\\') {
        if (i + 1 < s.size()) {
          const char next = s[i + 1];
          if (next == quote || next == '\\' || next == '\n' || next == '\r') {
            if (next == '\r' && i + 2 < s.size() && s[i + 2] == '\n')
              i += 3;
            else
              i += 2;
            continue;
          }
        }
        ++i;
        continue;
      }
      if (s[i] == '{' && !(i + 1 < s.size() && s[i + 1] == '{')) {
        size_t close = 0;
        if (!find_fstring_field_end(s, i + 1, close)) {
          i = s.size();
          break;
        }
        std::string expr = s.substr(i + 1, close - (i + 1));
        rewrite_template_strings(expr);
        s.replace(i + 1, close - (i + 1), expr);
        i = close + 1;
        continue;
      }
      if (s[i] == '{' && i + 1 < s.size() && s[i + 1] == '{') {
        i += 2;
        continue;
      }
      if (s[i] == '}' && i + 1 < s.size() && s[i + 1] == '}') {
        i += 2;
        continue;
      }
      if (!triple && s[i] == quote) {
        ++i;
        break;
      }
      if (triple && s[i] == quote && i + 2 < s.size() && s[i + 1] == quote &&
          s[i + 2] == quote) {
        i += 3;
        break;
      }
      ++i;
    }
    if (mixed) {
      s[corrupt_pos] = '?';
      prev = PrevString::None;
    } else {
      prev = valid_t ? PrevString::Template : PrevString::Other;
    }
  }
}

void blank_fstring_splats(std::string& s) {
  const size_t bom = skip_bom(s);
  for (size_t i = bom; i < s.size();) {
    const char c = s[i];
    if (c == '#') {
      while (i < s.size() && s[i] != '\n') ++i;
      continue;
    }
    if (is_ident_char(static_cast<unsigned char>(c))) {
      while (i < s.size() && is_ident_char(static_cast<unsigned char>(s[i])))
        ++i;
      continue;
    }
    if (c != '\'' && c != '"') {
      ++i;
      continue;
    }
    size_t start = i;
    while (start > bom) {
      const char p = s[start - 1];
      if (p == 'r' || p == 'R' || p == 'b' || p == 'B' || p == 'u' ||
          p == 'U' || p == 'f' || p == 'F' || p == 't' || p == 'T')
        --start;
      else
        break;
    }
    const bool boundary =
      start == bom || !is_ident_char(static_cast<unsigned char>(s[start - 1]));
    std::string prefix;
    if (boundary)
      for (size_t k = start; k < i; ++k)
        prefix.push_back(static_cast<char>(
          s[k] >= 'A' && s[k] <= 'Z' ? s[k] - 'A' + 'a' : s[k]));
    const bool is_f = prefix == "f" || prefix == "fr" || prefix == "rf";
    if (!is_f) {
      skip_string(s, i);
      continue;
    }
    const char quote = c;
    const bool triple =
      i + 2 < s.size() && s[i + 1] == quote && s[i + 2] == quote;
    i += triple ? 3 : 1;
    while (i < s.size()) {
      if (s[i] == '\\') {
        if (i + 1 < s.size()) {
          const char next = s[i + 1];
          if (next == quote || next == '\\' || next == '\n' || next == '\r') {
            if (next == '\r' && i + 2 < s.size() && s[i + 2] == '\n')
              i += 3;
            else
              i += 2;
            continue;
          }
        }
        ++i;
        continue;
      }
      if (s[i] == '{' && !(i + 1 < s.size() && s[i + 1] == '{')) {
        size_t close = 0;
        if (!find_fstring_field_end(s, i + 1, close)) {
          i = s.size();
          break;
        }
        std::string expr = s.substr(i + 1, close - (i + 1));
        blank_fstring_splats(expr);
        blank_comprehension_splats(expr);
        s.replace(i + 1, close - (i + 1), expr);
        i = close + 1;
        continue;
      }
      if (s[i] == '{' && i + 1 < s.size() && s[i + 1] == '{') {
        i += 2;
        continue;
      }
      if (s[i] == '}' && i + 1 < s.size() && s[i + 1] == '}') {
        i += 2;
        continue;
      }
      if (!triple && s[i] == quote) {
        ++i;
        break;
      }
      if (triple && s[i] == quote && i + 2 < s.size() && s[i + 1] == quote &&
          s[i + 2] == quote) {
        i += 3;
        break;
      }
      ++i;
    }
  }
}

// Normalize exception-clause edge cases that tree-sitter accepts or misses:
// blank a top-level trailing comma, reject unparenthesized lists with `as`,
// repeated or invalid aliases, repeated stars, and `except*:` with no
// exception expression.
void reject_invalid_except_as(std::string& s) {
  auto skip_trivia = [&](size_t p) {
    while (p < s.size()) {
      if (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n' ||
          s[p] == '\f') {
        ++p;
        continue;
      }
      if (s[p] == '\\') {
        size_t q = p + 1;
        if (q < s.size() && s[q] == '\r') ++q;
        if (q < s.size() && s[q] == '\n') {
          p = q + 1;
          continue;
        }
      }
      if (s[p] == '#') {
        while (p < s.size() && s[p] != '\n') ++p;
        continue;
      }
      break;
    }
    return p;
  };
  auto ident_start = [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
           static_cast<unsigned char>(c) >= 0x80;
  };
  for (size_t i = skip_bom(s); i < s.size();) {
    const char c = s[i];
    if (c == '#') {
      while (i < s.size() && s[i] != '\n') ++i;
      continue;
    }
    if (c == '\'' || c == '"') {
      skip_string(s, i);
      continue;
    }
    if (!is_ident_char(static_cast<unsigned char>(c))) {
      ++i;
      continue;
    }
    const size_t start = i;
    while (i < s.size() && is_ident_char(static_cast<unsigned char>(s[i]))) ++i;
    if (std::string_view(s).substr(start, i - start) != "except") continue;
    size_t p = skip_trivia(i);
    bool starred = false;
    bool double_star = false;
    size_t star_pos = std::string::npos;
    if (p < s.size() && s[p] == '*') {
      starred = true;
      star_pos = p;
      ++p;
    }
    int depth = 0;
    int as_count = 0;
    bool has_expr = false;
    bool trailing_comma = false;
    size_t first_comma = std::string::npos;
    size_t last_comma = std::string::npos;
    size_t colon = std::string::npos;
    size_t j = p;
    while (j < s.size()) {
      const char ch = s[j];
      if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\f') {
        ++j;
        continue;
      }
      if (ch == '\\') {
        size_t next = j + 1;
        if (next < s.size() && s[next] == '\r') ++next;
        if (next < s.size() && s[next] == '\n') {
          j = next + 1;
          continue;
        }
      }
      if (ch == '#') {
        while (j < s.size() && s[j] != '\n') ++j;
        continue;
      }
      if (ch == '\'' || ch == '"') {
        has_expr = true;
        trailing_comma = false;
        skip_string(s, j);
        continue;
      }
      if (is_ident_char(static_cast<unsigned char>(ch))) {
        const size_t wstart = j;
        while (j < s.size() && is_ident_char(static_cast<unsigned char>(s[j])))
          ++j;
        if (depth == 0 &&
            std::string_view(s).substr(wstart, j - wstart) == "as") {
          ++as_count;
          if (as_count > 1) {
            s[wstart] = '?';
          } else {
            const size_t alias = skip_trivia(j);
            if (alias >= s.size() || !ident_start(s[alias])) s[wstart] = '?';
          }
        }
        has_expr = true;
        trailing_comma = false;
        continue;
      }
      if (ch == '(' || ch == '[' || ch == '{') {
        ++depth;
        has_expr = true;
        trailing_comma = false;
        ++j;
        continue;
      }
      if (ch == ')' || ch == ']' || ch == '}') {
        if (depth > 0) --depth;
        has_expr = true;
        trailing_comma = false;
        ++j;
        continue;
      }
      if (ch == ',' && depth == 0) {
        if (first_comma == std::string::npos) first_comma = j;
        last_comma = j;
        trailing_comma = true;
        ++j;
        continue;
      }
      if (ch == ':' && depth == 0) {
        colon = j;
        break;
      }
      if (ch == '*' && depth == 0 && !has_expr) double_star = true;
      has_expr = true;
      trailing_comma = false;
      ++j;
    }
    if (colon != std::string::npos) {
      if (double_star && star_pos != std::string::npos)
        s[star_pos] = '?';
      else if (starred && !has_expr)
        s[colon] = '?';
      else if (as_count > 0 && first_comma != std::string::npos)
        s[first_comma] = '?';
      else if (trailing_comma && last_comma != std::string::npos)
        s[last_comma] = ' ';
    }
    i = colon != std::string::npos ? colon + 1 : s.size();
  }
}

// PEP 696 type parameter defaults are not in the pinned grammar. Rewrite the
// top-level `=` separator as a bound `:` in place, preserving offsets, lines,
// the default expression, and any syntax error inside it.
void rewrite_type_param_defaults(std::string& s) {
  auto skip_space_continuation = [&](size_t p) {
    while (p < s.size()) {
      if (s[p] == ' ' || s[p] == '\t' || s[p] == '\r') {
        ++p;
        continue;
      }
      if (s[p] == '\\') {
        size_t q = p + 1;
        if (q < s.size() && s[q] == '\r') ++q;
        if (q < s.size() && s[q] == '\n') {
          p = q + 1;
          continue;
        }
      }
      break;
    }
    return p;
  };
  auto reserved_name = [](std::string_view name) {
    static constexpr std::array<std::string_view, 35> kKeywords = {
      "False",  "None",   "True",    "and",      "as",       "assert", "async",
      "await",  "break",  "class",   "continue", "def",      "del",    "elif",
      "else",   "except", "finally", "for",      "from",     "global", "if",
      "import", "in",     "is",      "lambda",   "nonlocal", "not",    "or",
      "pass",   "raise",  "return",  "try",      "while",    "with",   "yield"};
    for (std::string_view kw : kKeywords)
      if (name == kw) return true;
    return false;
  };
  bool statement_start = true;
  int bracket_depth = 0;
  for (size_t i = skip_bom(s); i < s.size();) {
    const char c = s[i];
    if (c == '#') {
      while (i < s.size() && s[i] != '\n') ++i;
      continue;
    }
    if (c == '\'' || c == '"') {
      statement_start = false;
      skip_string(s, i);
      continue;
    }
    if (c == '\n') {
      if (bracket_depth == 0) statement_start = true;
      ++i;
      continue;
    }
    if (c == '(' || c == '[' || c == '{') {
      ++bracket_depth;
      statement_start = false;
      ++i;
      continue;
    }
    if (c == ')' || c == ']' || c == '}') {
      if (bracket_depth > 0) --bracket_depth;
      statement_start = false;
      ++i;
      continue;
    }
    if ((c == ';' || c == ':') && bracket_depth == 0) {
      statement_start = true;
      ++i;
      continue;
    }
    if (c == ' ' || c == '\t' || c == '\r' || c == '\f') {
      ++i;
      continue;
    }
    if (!is_ident_char(static_cast<unsigned char>(c))) {
      statement_start = false;
      ++i;
      continue;
    }
    const size_t start = i;
    while (i < s.size() && is_ident_char(static_cast<unsigned char>(s[i]))) ++i;
    if (!statement_start) continue;
    statement_start = false;
    const std::string word(s.data() + start, i - start);
    if (word == "async") {
      size_t q = skip_space_continuation(i);
      if (q >= s.size() || !is_ident_char(static_cast<unsigned char>(s[q])))
        continue;
      const size_t kw_start = q;
      while (q < s.size() && is_ident_char(static_cast<unsigned char>(s[q])))
        ++q;
      if (std::string_view(s).substr(kw_start, q - kw_start) != "def") continue;
      i = q;
    } else if (word != "def" && word != "class" && word != "type") {
      continue;
    }
    size_t p = skip_space_continuation(i);
    if (p >= s.size() || !is_ident_char(static_cast<unsigned char>(s[p])))
      continue;
    const size_t name_start = p;
    while (p < s.size() && is_ident_char(static_cast<unsigned char>(s[p]))) ++p;
    if (reserved_name(std::string_view(s).substr(name_start, p - name_start)))
      continue;
    p = skip_space_continuation(p);
    if (p >= s.size() || s[p] != '[') continue;
    const size_t open = p;
    int depth = 0;
    size_t j = p;
    size_t close = std::string::npos;
    while (j < s.size()) {
      if (s[j] == '#') {
        while (j < s.size() && s[j] != '\n') ++j;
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
        if (depth == 0) {
          close = j;
          break;
        }
      }
      ++j;
    }
    if (close == std::string::npos) continue;
    auto skip_trivia = [&](size_t p, size_t limit) {
      while (p < limit) {
        if (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n' ||
            s[p] == '\f') {
          ++p;
          continue;
        }
        if (s[p] == '\\') {
          size_t q = p + 1;
          if (q < limit && s[q] == '\r') ++q;
          if (q < limit && s[q] == '\n') {
            p = q + 1;
            continue;
          }
        }
        if (s[p] == '#') {
          while (p < limit && s[p] != '\n') ++p;
          continue;
        }
        break;
      }
      return p;
    };
    int inner = 0;
    bool has_eq = false;
    bool in_lambda_header = false;
    size_t segment_start = open + 1;
    for (size_t k = open + 1; k < close;) {
      if (s[k] == '#') {
        while (k < close && s[k] != '\n') ++k;
        continue;
      }
      if (s[k] == '\'' || s[k] == '"') {
        skip_string(s, k);
        continue;
      }
      const char ch = s[k];
      if (is_ident_char(static_cast<unsigned char>(ch))) {
        const size_t wstart = k;
        while (k < close && is_ident_char(static_cast<unsigned char>(s[k])))
          ++k;
        const std::string_view word(s.data() + wstart, k - wstart);
        if (has_eq && word == "yield") s[wstart] = '?';
        if (inner == 0 && !in_lambda_header && has_eq && word == "lambda")
          in_lambda_header = true;
        continue;
      }
      if (ch == '(' || ch == '[' || ch == '{') {
        ++inner;
        ++k;
        continue;
      }
      if (ch == ')' || ch == ']' || ch == '}') {
        if (inner > 0) --inner;
        ++k;
        continue;
      }
      if (inner > 0) {
        ++k;
        continue;
      }
      if (in_lambda_header) {
        if (ch == ':') in_lambda_header = false;
        ++k;
        continue;
      }
      if (ch == ':' && has_eq && k + 1 < close && s[k + 1] == '=') {
        s[k] = '?';
        ++k;
        continue;
      }
      if (ch == ',') {
        has_eq = false;
        segment_start = k + 1;
        ++k;
        continue;
      }
      if (ch == '=' && !has_eq) {
        const bool part_of_operator =
          (k > open + 1 &&
           (s[k - 1] == '=' || s[k - 1] == '<' || s[k - 1] == '>' ||
            s[k - 1] == '!' || s[k - 1] == ':')) ||
          (k + 1 < close && s[k + 1] == '=');
        if (!part_of_operator) {
          size_t lhs = skip_trivia(segment_start, k);
          int lhs_stars = 0;
          while (lhs < k && s[lhs] == '*' && lhs_stars < 2) {
            ++lhs_stars;
            ++lhs;
            lhs = skip_trivia(lhs, k);
          }
          size_t rhs = skip_trivia(k + 1, close);
          int rhs_stars = 0;
          while (rhs < close && s[rhs] == '*' && rhs_stars < 2) {
            ++rhs_stars;
            ++rhs;
            rhs = skip_trivia(rhs, close);
          }
          const bool invalid =
            rhs_stars == 2 || (rhs_stars == 1 && lhs_stars != 1);
          s[k] = invalid ? '?' : ':';
          has_eq = true;
        }
      }
      ++k;
    }
    i = close + 1;
  }
}

std::string normalize_python_source(std::string source) {
  rewrite_template_strings(source);
  blank_fstring_splats(source);
  blank_comprehension_splats(source);
  reject_invalid_except_as(source);
  rewrite_type_param_defaults(source);
  rewrite_lazy_imports(source);
  return source;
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
    const auto uc = static_cast<unsigned int>(c);
    if ((uc & 0xE0u) == 0xC0u) {
      len = 2;
      cp = uc & 0x1Fu;
    } else if ((uc & 0xF0u) == 0xE0u) {
      len = 3;
      cp = uc & 0x0Fu;
    } else if ((uc & 0xF8u) == 0xF0u) {
      len = 4;
      cp = uc & 0x07u;
    } else {
      return false;
    }
    if (i + len > bytes.size()) return false;
    for (size_t k = 1; k < len; ++k) {
      const auto cc = static_cast<unsigned char>(bytes[i + k]);
      const auto ucc = static_cast<unsigned int>(cc);
      if ((ucc & 0xC0u) != 0x80u) return false;
      cp = (cp << 6u) | (ucc & 0x3Fu);
    }
    if ((len == 2 && cp < 0x80u) || (len == 3 && cp < 0x800u) ||
        (len == 4 && cp < 0x10000u) || cp > 0x10FFFFu ||
        (cp >= 0xD800u && cp <= 0xDFFFu))
      return false;
    i += len;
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

Codec codec_named(const std::string& raw) {
  const std::string name = normalize_codec_name(raw);
  std::string dotted = name;
  for (char& c : dotted)
    if (c == '.') c = '_';
  // Match CPython tokenize._get_normal_name on the raw cookie name before
  // alias normalization collapses punctuation.
  std::string normal = raw.substr(0, 12);
  for (char& c : normal) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    if (c == '_') c = '-';
  }
  if (normal == "utf-8" || normal.starts_with("utf-8-")) return Codec::Utf8;
  if (normal == "latin-1" || normal == "iso-8859-1" ||
      normal == "iso-latin-1" || normal.starts_with("latin-1-") ||
      normal.starts_with("iso-8859-1-") || normal.starts_with("iso-latin-1-"))
    return Codec::Latin1;

  auto in_any = [](std::string_view value, const auto& aliases,
                   const auto& canonical) {
    for (std::string_view n : canonical)
      if (value == n) return true;
    for (std::string_view n : aliases)
      if (value == n) return true;
    return false;
  };
  auto in_any_dotted = [&](const auto& aliases, const auto& canonical) {
    return in_any(name, aliases, canonical) || (dotted != name && [&] {
             for (std::string_view n : aliases)
               if (dotted == n) return true;
             return false;
           }());
  };

  constexpr std::array<std::string_view, 2> kUtf8Canonical = {
    "utf_8",
    "utf_8_sig",
  };
  constexpr std::array<std::string_view, 6> kUtf8Aliases = {
    "cp65001", "u8", "utf", "utf8", "utf8_ucs2", "utf8_ucs4",
  };
  if (in_any_dotted(kUtf8Aliases, kUtf8Canonical)) return Codec::Utf8;

  constexpr std::array<std::string_view, 1> kLatin1Canonical = {
    "latin_1",
  };
  constexpr std::array<std::string_view, 12> kLatin1Aliases = {
    "8859",       "cp819",     "csisolatin1", "ibm819",
    "iso8859",    "iso8859_1", "iso_8859_1",  "iso_8859_1_1987",
    "iso_ir_100", "l1",        "latin",       "latin1",
  };
  if (in_any_dotted(kLatin1Aliases, kLatin1Canonical)) return Codec::Latin1;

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
  if (in_any_dotted(kAsciiAliases, kAsciiCanonical))
    return Codec::AsciiCompatible;

  throw std::runtime_error("declares the '" + raw +
                           "' encoding, which cognity cannot decode");
}

bool find_cookie(std::string_view line, std::string& out) {
  for (char c : line)
    if (static_cast<unsigned char>(c) >= 0x80) return false;
  size_t p = 0;
  while (p < line.size() &&
         (line[p] == ' ' || line[p] == '\t' || line[p] == '\f'))
    ++p;
  if (p >= line.size() || line[p] != '#') return false;
  ++p;
  while (p < line.size()) {
    size_t pos = line.find("coding", p);
    if (pos == std::string_view::npos) return false;
    size_t q = pos + 6;
    if (q < line.size() && (line[q] == ':' || line[q] == '=')) {
      ++q;
      while (q < line.size() && (line[q] == ' ' || line[q] == '\t')) ++q;
      const size_t start = q;
      while (q < line.size() &&
             ((line[q] >= 'a' && line[q] <= 'z') ||
              (line[q] >= 'A' && line[q] <= 'Z') ||
              (line[q] >= '0' && line[q] <= '9') || line[q] == '-' ||
              line[q] == '_' || line[q] == '.'))
        ++q;
      if (q > start) {
        out.assign(line.substr(start, q - start));
        return true;
      }
    }
    p = pos + 6;
  }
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

std::string decode_python_source(const std::string& bytes) {
  const bool has_bom = std::string_view(bytes).starts_with(kUtf8Bom);
  const std::string_view body =
    has_bom ? std::string_view(bytes).substr(kUtf8Bom.size())
            : std::string_view(bytes);
  const Codec codec = declared_codec(body);
  if (has_bom && codec != Codec::Utf8)
    throw std::runtime_error("has a UTF-8 BOM but declares another encoding");
  if (codec == Codec::Utf8) {
    if (!valid_utf8(bytes))
      throw std::runtime_error(
        "is not valid UTF-8 and declares no other encoding");
    return bytes;
  }
  if (codec == Codec::Latin1) {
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
  bool ascii = true;
  for (unsigned char c : body)
    if (c >= 0x80) {
      ascii = false;
      break;
    }
  if (!ascii)
    throw std::runtime_error(
      "declares an encoding cognity decodes only for ASCII text");
  return std::string(body);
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

std::string decode_source(const std::string& bytes, Language lang) {
  if (lang == Language::Python)
    return normalize_python_source(decode_python_source(bytes));
  if (!valid_utf8(bytes)) throw std::runtime_error("is not valid UTF-8");
  const std::string_view view(bytes);
  if (view.starts_with(kUtf8Bom))
    return std::string(view.substr(kUtf8Bom.size()));
  return bytes;
}
