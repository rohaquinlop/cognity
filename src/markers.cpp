#include "../include/markers.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../include/compatibility.h"

namespace markers {
namespace {

bool ascii_ieq(std::string_view text, std::size_t pos, std::string_view word) {
  if (pos + word.size() > text.size()) return false;
  for (std::size_t i = 0; i < word.size(); ++i) {
    const auto a = static_cast<unsigned char>(text[pos + i]);
    const auto b = static_cast<unsigned char>(word[i]);
    if (std::tolower(a) != std::tolower(b)) return false;
  }
  return true;
}

std::size_t skip_hspace(std::string_view text, std::size_t pos) {
  while (pos < text.size() &&
         (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\r'))
    ++pos;
  return pos;
}

bool is_word_char(char c) {
  const auto u = static_cast<unsigned char>(c);
  return (u >= '0' && u <= '9') || (u >= 'A' && u <= 'Z') ||
         (u >= 'a' && u <= 'z') || u == '_' || u >= 0x80;
}

void skip_horizontal(const std::string& text, std::size_t& pos) {
  while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t')) ++pos;
}

bool match_word(std::string_view text, std::size_t& pos,
                std::string_view word) {
  if (!ascii_ieq(text, pos, word)) return false;
  const std::size_t end = pos + word.size();
  if (end < text.size() && is_word_char(text[end])) return false;
  if (pos > 0 && is_word_char(text[pos - 1])) return false;
  pos = end;
  return true;
}

bool is_rule_space(char c) { return c == ' ' || c == '\t'; }

std::string_view trim_rule_space(std::string_view tok) {
  while (!tok.empty() && is_rule_space(tok.front())) tok.remove_prefix(1);
  while (!tok.empty() && is_rule_space(tok.back())) tok.remove_suffix(1);
  return tok;
}

bool parse_rule_token(std::string_view tok, std::vector<std::string>& rules) {
  tok = trim_rule_space(tok);
  if (tok.empty()) return false;
  const bool alpha =
    (tok[0] >= 'a' && tok[0] <= 'z') || (tok[0] >= 'A' && tok[0] <= 'Z');
  if (!alpha || tok.size() < 2) return false;
  for (std::size_t i = 1; i < tok.size(); ++i)
    if (tok[i] < '0' || tok[i] > '9') return false;
  std::string upper;
  upper.reserve(tok.size());
  for (char c : tok)
    upper.push_back(
      static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
  rules.push_back(std::move(upper));
  return true;
}

bool parse_rule_entries(std::string_view inside,
                        std::vector<std::string>& rules) {
  std::size_t start = 0;
  while (start <= inside.size()) {
    const std::size_t comma = inside.find(',', start);
    const std::string_view tok = inside.substr(
      start,
      comma == std::string_view::npos ? std::string_view::npos : comma - start);
    if (!parse_rule_token(tok, rules)) return false;
    if (comma == std::string_view::npos) break;
    start = comma + 1;
  }
  return true;
}

bool parse_rule_list(std::string_view text, std::size_t& pos,
                     std::vector<std::string>& rules) {
  const std::size_t j = skip_hspace(text, pos);
  if (j >= text.size() || text[j] != '[') return false;
  const std::size_t close = text.find(']', j + 1);
  if (close == std::string_view::npos) return false;
  const std::string_view inside = text.substr(j + 1, close - j - 1);
  rules.clear();
  if (!inside.empty() && !parse_rule_entries(inside, rules)) return false;
  pos = close + 1;
  return true;
}

bool match_marker_head(std::string_view text, std::size_t i,
                       std::string_view word, std::size_t& pos) {
  std::size_t p = i;
  if (!match_word(text, p, word)) return false;
  p = skip_hspace(text, p);
  if (p >= text.size() || text[p] != ':') return false;
  pos = skip_hspace(text, p + 1);
  return true;
}

unsigned count_newlines(std::string_view text, std::size_t end) {
  unsigned rows = 0;
  for (std::size_t k = 0; k < end; ++k)
    if (text[k] == '\n') ++rows;
  return rows;
}

std::string trim_end_whitespace(std::string value) {
  while (!value.empty() && static_cast<unsigned char>(value.back()) <= 0x20u)
    value.pop_back();
  return value;
}

bool keyword_at(std::string_view text, std::size_t pos, std::size_t end) {
  for (const std::string_view word :
       {compatibility::kCognityMarker, compatibility::kIgnoreMarker,
        compatibility::kNoqaMarker}) {
    const std::size_t word_end = pos + word.size();
    if (word_end > end || !ascii_ieq(text, pos, word)) continue;
    if (word_end < end && is_word_char(text[word_end])) continue;
    return true;
  }
  return false;
}

}  // namespace

bool has_keyword(std::string_view source) {
  for (std::size_t i = 0; i < source.size(); ++i) {
    for (std::string_view word :
         {compatibility::kCognityMarker, compatibility::kIgnoreMarker,
          compatibility::kNoqaMarker})
      if (ascii_ieq(source, i, word)) return true;
  }
  return false;
}

bool parse_at(std::string_view text, std::size_t i, Match& out) {
  for (std::string_view first :
       {compatibility::kNoqaMarker, compatibility::kCognityMarker,
        compatibility::kIgnoreMarker}) {
    std::size_t pos = 0;
    if (!match_marker_head(text, i, first, pos)) continue;
    const std::string_view second =
      first == compatibility::kNoqaMarker
        ? std::string_view(compatibility::kIgnoreMarker)
        : std::string_view("ignore");
    if (!match_word(text, pos, second)) continue;
    std::vector<std::string> parsed_rules;
    std::size_t after = pos;
    const bool list = parse_rule_list(text, after, parsed_rules);
    out.first = first;
    out.has_rule_list = list;
    out.rules = list ? std::move(parsed_rules) : std::vector<std::string>{};
    out.end = pos;
    return true;
  }
  return false;
}

std::optional<unsigned> find_row(std::string_view text,
                                 unsigned comment_start_row, Match& out) {
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (i > 0 && is_word_char(text[i - 1])) continue;
    if (!parse_at(text, i, out)) continue;
    return comment_start_row + count_newlines(text, i);
  }
  return std::nullopt;
}

std::string text_for(std::string_view raw, std::string_view first,
                     const std::vector<std::string>& rules,
                     bool has_rule_list) {
  std::string marker;
  if (first == compatibility::kNoqaMarker)
    marker = std::string(compatibility::kNoqaMarker) + ": " +
             compatibility::kIgnoreMarker;
  else if (first == compatibility::kCognityMarker)
    marker = std::string(compatibility::kCognityMarker) + ": ignore";
  else
    marker = std::string(compatibility::kIgnoreMarker) + ": ignore";
  if (has_rule_list) {
    marker.push_back('[');
    for (std::size_t i = 0; i < rules.size(); ++i) {
      if (i > 0) marker.push_back(',');
      marker += rules[i];
    }
    marker.push_back(']');
  }
  if (raw.starts_with("//")) return "// " + marker;
  if (raw.starts_with("/*")) return "/* " + marker + " */";
  if (raw.starts_with('#')) return "# " + marker;
  return marker;
}

bool comment_has_marker(std::string_view text) {
  Match match;
  return find_row(text, 0, match).has_value();
}

std::string strip_from_line(const std::string& line) {
  std::string out;
  out.reserve(line.size());
  std::size_t i = 0;
  while (i < line.size()) {
    if (line[i] != '#') {
      out.push_back(line[i++]);
      continue;
    }
    std::size_t base = i + 1;
    skip_horizontal(line, base);
    Match match;
    if (!parse_at(line, base, match)) {
      out.push_back(line[i]);
      ++i;
      continue;
    }
    std::size_t end = match.end;
    skip_horizontal(line, end);
    if (end < line.size() && line[end] == '[') {
      const std::size_t close = line.find(']', end + 1);
      if (close != std::string::npos) end = close + 1;
    }
    i = end;
  }
  return trim_end_whitespace(std::move(out));
}

void neutralize_comment(std::string& out, std::string_view source,
                        std::size_t start_byte, std::size_t end_byte) {
  const std::size_t end = std::min(end_byte, source.size());
  for (std::size_t i = start_byte; i < end; ++i) {
    if (i > start_byte && is_word_char(source[i - 1])) continue;
    if (keyword_at(source, i, end)) out[i] = 'x';
  }
}

}  // namespace markers
