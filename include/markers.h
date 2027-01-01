#ifndef MARKERS_H
#define MARKERS_H

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Shared inline-ignore marker grammar. Use the canonical marker
// `cognity: ignore`. `complexipy: ignore` and `noqa: complexipy` are
// compatibility aliases. A bracketed rule list may follow the marker.
namespace markers {

struct Match {
  std::string_view first;
  std::vector<std::string> rules;
  bool has_rule_list{false};
  // Byte offset just past the marker head; a rule list is not included.
  std::size_t end{0};
};

// True when `text` may contain a marker keyword. A fast pre-filter; it does
// not check word boundaries around the keyword.
bool has_keyword(std::string_view text);

// Match a marker that starts at `pos`. `out.end` is the byte after the
// marker head, before any rule list.
bool parse_at(std::string_view text, std::size_t pos, Match& out);

// Find the first marker in `text` and return its row offset.
std::optional<unsigned> find_row(std::string_view text,
                                 unsigned comment_start_row, Match& out);

std::string text_for(std::string_view raw, std::string_view first,
                     const std::vector<std::string>& rules, bool has_rule_list);

bool comment_has_marker(std::string_view text);

// Remove marker comments from one source line.
std::string strip_from_line(const std::string& line);

// Replace the first byte of each marker keyword in a comment range.
void neutralize_comment(std::string& out, std::string_view source,
                        std::size_t start_byte, std::size_t end_byte);

}  // namespace markers

#endif
