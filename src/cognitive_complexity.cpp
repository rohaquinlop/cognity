#include "../include/cognitive_complexity.h"
#include "../include/file_operations.h"
#include "../include/gsg.h"
#include "../include/languages.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace {

bool marker_ident(char c) {
  const auto u = static_cast<unsigned char>(c);
  return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') ||
         (u >= '0' && u <= '9') || u == '_' || u >= 0x80;
}

bool ascii_ieq(std::string_view text, size_t pos, std::string_view word) {
  if (pos + word.size() > text.size()) return false;
  for (size_t i = 0; i < word.size(); ++i) {
    const auto a = static_cast<unsigned char>(text[pos + i]);
    const auto b = static_cast<unsigned char>(word[i]);
    if (std::tolower(a) != std::tolower(b)) return false;
  }
  return true;
}

size_t skip_hspace(std::string_view text, size_t pos) {
  while (pos < text.size() &&
         (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\r'))
    ++pos;
  return pos;
}

bool match_word(std::string_view text, size_t& pos, std::string_view word) {
  if (!ascii_ieq(text, pos, word)) return false;
  const size_t end = pos + word.size();
  if (end < text.size() && marker_ident(text[end])) return false;
  if (pos > 0 && marker_ident(text[pos - 1])) return false;
  pos = end;
  return true;
}

bool valid_rule_list(std::string_view inside) {
  if (inside.empty()) return true;
  size_t start = 0;
  while (start <= inside.size()) {
    size_t comma = inside.find(',', start);
    std::string_view tok = inside.substr(start, comma == std::string_view::npos
                                                  ? std::string_view::npos
                                                  : comma - start);
    while (!tok.empty() && (tok.front() == ' ' || tok.front() == '\t'))
      tok.remove_prefix(1);
    while (!tok.empty() && (tok.back() == ' ' || tok.back() == '\t'))
      tok.remove_suffix(1);
    if (tok.empty()) return false;
    if (!((tok[0] >= 'a' && tok[0] <= 'z') || (tok[0] >= 'A' && tok[0] <= 'Z')))
      return false;
    if (tok.size() < 2) return false;
    for (size_t i = 1; i < tok.size(); ++i)
      if (tok[i] < '0' || tok[i] > '9') return false;
    if (comma == std::string_view::npos) break;
    start = comma + 1;
  }
  return true;
}

bool is_rule_list(std::string_view text, size_t& pos) {
  const size_t j = skip_hspace(text, pos);
  if (j >= text.size() || text[j] != '[') return false;
  const size_t close = text.find(']', j + 1);
  if (close == std::string_view::npos) return false;
  const bool valid = valid_rule_list(text.substr(j + 1, close - j - 1));
  if (!valid) return false;
  pos = close + 1;
  return true;
}

bool has_marker_keyword(std::string_view source) {
  for (const std::string_view word : {"cognity", "complexipy", "noqa"}) {
    for (size_t i = 0; i + word.size() <= source.size(); ++i)
      if (ascii_ieq(source, i, word)) return true;
  }
  return false;
}

struct CommentNode {
  uint32_t start_byte{0};
  uint32_t end_byte{0};
  unsigned int start_row{0};
  unsigned int end_row{0};
};

void collect_comments(TSNode root, std::vector<CommentNode>& out) {
  std::vector<TSNode> stack{root};
  while (!stack.empty()) {
    TSNode node = stack.back();
    stack.pop_back();
    if (std::string_view(ts_node_grammar_type(node)) == "comment") {
      out.push_back(CommentNode{.start_byte = ts_node_start_byte(node),
                                .end_byte = ts_node_end_byte(node),
                                .start_row = ts_node_start_point(node).row,
                                .end_row = ts_node_end_point(node).row});
      continue;
    }
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < count; ++i)
      stack.push_back(ts_node_named_child(node, i));
  }
  std::ranges::sort(out, {}, &CommentNode::start_byte);
}

struct MarkerInfo {
  size_t comment_index{0};
  unsigned int row{0};
  std::string text;
  bool own_line{false};
  unsigned int comment_end_row{0};
};

std::optional<unsigned int> marker_row_in_text(
  std::string_view text, unsigned int start_row,
  std::string_view& matched_first) {
  for (size_t i = 0; i < text.size(); ++i) {
    if (i > 0 && marker_ident(text[i - 1])) continue;
    for (const std::string_view first : {"noqa", "cognity", "complexipy"}) {
      size_t pos = i;
      if (!match_word(text, pos, first)) continue;
      pos = skip_hspace(text, pos);
      if (pos >= text.size() || text[pos] != ':') continue;
      ++pos;
      pos = skip_hspace(text, pos);
      const std::string_view second = first == "noqa"
                                        ? std::string_view("complexipy")
                                        : std::string_view("ignore");
      if (!match_word(text, pos, second)) continue;
      size_t rule_pos = pos;
      if (is_rule_list(text, rule_pos)) continue;
      unsigned int row = start_row;
      for (size_t k = 0; k < i; ++k)
        if (text[k] == '\n') ++row;
      matched_first = first;
      return row;
    }
  }
  return std::nullopt;
}

std::string normalized_marker_text(std::string_view raw,
                                   std::string_view first) {
  std::string marker;
  if (first == "noqa")
    marker = "noqa: complexipy";
  else if (first == "cognity")
    marker = "cognity: ignore";
  else
    marker = "complexipy: ignore";
  if (raw.starts_with("//")) return "// " + marker;
  if (raw.starts_with("/*")) return "/* " + marker + " */";
  if (raw.starts_with('#')) return "# " + marker;
  return marker;
}

std::vector<size_t> line_starts(const std::string& source) {
  std::vector<size_t> starts{0};
  for (size_t i = 0; i < source.size(); ++i) {
    if (source[i] == '\r') {
      if (i + 1 < source.size() && source[i + 1] == '\n') ++i;
      starts.push_back(i + 1);
    } else if (source[i] == '\n') {
      starts.push_back(i + 1);
    }
  }
  return starts;
}

unsigned int row_for_byte(const std::vector<size_t>& starts, size_t byte) {
  auto it = std::ranges::upper_bound(starts, byte);
  if (it == starts.begin()) return 0;
  return static_cast<unsigned int>(it - starts.begin() - 1);
}

std::string_view line_at(const std::string& source,
                         const std::vector<size_t>& starts, unsigned int row) {
  if (row >= starts.size()) return {};
  const size_t begin = starts[row];
  const size_t end = row + 1 < starts.size() ? starts[row + 1] : source.size();
  std::string_view line(source.data() + begin, end - begin);
  while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
    line.remove_suffix(1);
  return line;
}

std::string_view trimmed(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
    text.remove_prefix(1);
  return text;
}

bool whitespace_only(std::string_view text) {
  for (char c : text)
    if (c != ' ' && c != '\t' && c != '\r' && c != '\n' && c != '\f')
      return false;
  return true;
}

unsigned int definition_row(const std::string& source,
                            const std::vector<size_t>& starts,
                            unsigned int start_row) {
  unsigned int row = start_row;
  const auto count = static_cast<unsigned int>(starts.size());
  while (row < count) {
    std::string_view t = trimmed(line_at(source, starts, row));
    if (t.empty()) {
      ++row;
      continue;
    }
    if (t.starts_with('@')) {
      ++row;
      continue;
    }
    return row;
  }
  return start_row;
}

unsigned int header_end_row(const std::string& source,
                            const std::vector<size_t>& starts,
                            unsigned int start_row, Language lang) {
  const unsigned int def_row = definition_row(source, starts, start_row);
  const auto count = static_cast<unsigned int>(starts.size());
  if (def_row >= count) return start_row;
  if (lang == Language::Python) {
    int depth = 0;
    char quote = 0;
    bool triple = false;
    bool escape = false;
    unsigned int row = def_row;
    const size_t begin = starts[def_row];
    for (size_t i = begin; i < source.size(); ++i) {
      const char c = source[i];
      if (c == '\n' || c == '\r') {
        ++row;
        if (c == '\r' && i + 1 < source.size() && source[i + 1] == '\n') ++i;
        if (quote == 0) escape = false;
        if (row > def_row + 100) break;
        continue;
      }
      if (quote != 0) {
        if (escape) {
          escape = false;
          continue;
        }
        if (c == '\\') {
          escape = true;
          continue;
        }
        if (triple) {
          if (c == quote && i + 2 < source.size() && source[i + 1] == quote &&
              source[i + 2] == quote) {
            i += 2;
            quote = 0;
            triple = false;
          }
        } else if (c == quote) {
          quote = 0;
        }
        continue;
      }
      if (c == '#') {
        while (i < source.size() && source[i] != '\n' && source[i] != '\r') ++i;
        if (i < source.size()) {
          if (source[i] == '\r' && i + 1 < source.size() &&
              source[i + 1] == '\n')
            ++i;
          ++row;
        }
        continue;
      }
      if (c == '\'' || c == '"') {
        quote = c;
        triple =
          i + 2 < source.size() && source[i + 1] == c && source[i + 2] == c;
        if (triple) i += 2;
        continue;
      }
      if (c == '(' || c == '[' || c == '{')
        ++depth;
      else if (c == ')' || c == ']' || c == '}')
        depth = std::max(0, depth - 1);
      else if (c == ':' && depth == 0) {
        return row;
      }
    }
    return std::min(def_row + 20, count > 0 ? count - 1 : 0);
  }
  const unsigned int limit = std::min(def_row + 100, count);
  for (unsigned int row = def_row; row < limit; ++row) {
    std::string_view line = line_at(source, starts, row);
    if (line.find('{') != std::string_view::npos ||
        line.find("=>") != std::string_view::npos ||
        line.find(';') != std::string_view::npos)
      return row;
  }
  return std::min(def_row + 20, count > 0 ? count - 1 : 0);
}

std::string sanitize_marker_comments(const std::string& source,
                                     const std::vector<CommentNode>& comments) {
  std::string out = source;
  for (const auto& comment : comments) {
    const size_t end = std::min<size_t>(comment.end_byte, source.size());
    for (size_t i = comment.start_byte; i < end; ++i) {
      if (i > comment.start_byte && marker_ident(source[i - 1])) continue;
      for (const std::string_view word : {"cognity", "complexipy", "noqa"}) {
        const size_t word_end = i + word.size();
        if (word_end > end || !ascii_ieq(source, i, word)) continue;
        if (word_end < end && marker_ident(source[word_end])) continue;
        out[i] = 'x';
        break;
      }
    }
  }
  return out;
}

struct FunctionSpan {
  std::string name;
  unsigned int start_row{0};
  unsigned int end_row{0};
  unsigned int complexity{0};
};

}  // namespace

static inline LineComplexity build_line_complexity_from_loc(
  const SourceLoc& loc, unsigned int c) {
  return LineComplexity{loc.row, loc.start_col, loc.end_col, c};
}

std::pair<unsigned int, std::vector<LineComplexity>>
compute_cognitive_complexity_gsg(const GSGNode& node, int nesting_level) {
  unsigned int complexity = 0;
  std::vector<LineComplexity> lines;

  auto add = [&](unsigned int c) {
    if (!c) return;
    complexity += c;
    lines.push_back(build_line_complexity_from_loc(node.loc, c));
  };
  auto count_children = [&](int body_nesting) {
    for (const auto& ch : node.children) {
      int next =
        (ch.kind == GSGNodeKind::Header) ? nesting_level : body_nesting;
      auto [c, l] = compute_cognitive_complexity_gsg(ch, next);
      complexity += c;
      if (!l.empty()) lines.insert(lines.end(), l.begin(), l.end());
    }
  };
  const auto level = static_cast<unsigned int>(nesting_level);

  switch (node.kind) {
    case GSGNodeKind::For:
    case GSGNodeKind::While:
    case GSGNodeKind::DoWhile:
    case GSGNodeKind::If:
    case GSGNodeKind::Except:
    case GSGNodeKind::Catch:
      add(1 + level + node.addl_cost);
      count_children(nesting_level + 1);
      break;
    case GSGNodeKind::ElseIf:
    case GSGNodeKind::Else:
      add(1 + node.addl_cost);
      count_children(nesting_level + 1);
      break;
    case GSGNodeKind::Switch:
      add(1 + level + node.addl_cost);
      count_children(nesting_level);
      break;
    case GSGNodeKind::Ternary:
      add(1 + level + node.addl_cost);
      count_children(nesting_level + 1);
      break;
    case GSGNodeKind::Jump:
      add(1 + node.addl_cost);
      break;
    case GSGNodeKind::Function:
    case GSGNodeKind::Case:
      add(node.addl_cost);
      count_children(nesting_level + 1);
      break;
    default:
      add(node.addl_cost);
      count_children(nesting_level);
      break;
  }

  return {complexity, lines};
}

namespace {

struct ScoredFile {
  std::vector<FunctionComplexity> functions;
  std::vector<FunctionSpan> spans;
  unsigned int module_complexity{0};
  unsigned int complexity{0};
};

ScoredFile score_file_once(TSNode root_node, const LanguageInfo* info,
                           const std::string& source, bool check_script,
                           bool include_module) {
  ScoredFile scored;
  auto builder = info->make_builder();
  auto func_nodes = builder->build_functions(root_node, source);
  GSGNode module_node;
  if (include_module)
    module_node = builder->build_module(root_node, source, check_script);
  auto recursive = builder->recursive_defs(root_node, source);
  std::ranges::sort(recursive, {}, &RecursiveDef::def_start_byte);
  const auto starts = line_starts(source);
  unsigned int functions_complexity = 0;
  for (const auto& fn : func_nodes) {
    unsigned int c = 0;
    std::vector<LineComplexity> lines;
    for (const auto& ch : fn.children) {
      auto [cc, l] = compute_cognitive_complexity_gsg(ch, 0);
      c += cc;
      lines.insert(lines.end(), l.begin(), l.end());
    }
    auto first = std::ranges::lower_bound(recursive, fn.loc.start_byte, {},
                                          &RecursiveDef::def_start_byte);
    auto last = std::ranges::lower_bound(recursive, fn.loc.end_byte, {},
                                         &RecursiveDef::def_start_byte);
    for (const auto& r : std::ranges::subrange(first, last)) {
      c += 1;
      lines.push_back(build_line_complexity_from_loc(r.call, 1));
    }
    functions_complexity += c;
    scored.spans.push_back(
      FunctionSpan{.name = fn.name,
                   .start_row = fn.loc.row,
                   .end_row = row_for_byte(starts, fn.loc.end_byte),
                   .complexity = c});
    scored.functions.push_back(
      FunctionComplexity{.name = fn.name,
                         .complexity = c,
                         .row = fn.loc.row,
                         .start_col = fn.loc.start_col,
                         .end_col = fn.loc.end_col,
                         .lines = std::move(lines),
                         .end_row = row_for_byte(starts, fn.loc.end_byte)});
  }
  if (include_module) {
    auto [module_complexity, module_lines] =
      compute_cognitive_complexity_gsg(module_node, 0);
    scored.module_complexity = module_complexity;
    scored.complexity = functions_complexity + module_complexity;
    if (check_script) {
      scored.functions.push_back(
        FunctionComplexity{.name = "<module>",
                           .complexity = module_complexity,
                           .row = 0,
                           .start_col = 0,
                           .end_col = 0,
                           .lines = std::move(module_lines)});
    }
  }
  return scored;
}

}  // namespace

FileAnalysis analyze_file_complexity(const std::string& source_code,
                                     TSParser* parser, Language lang,
                                     bool check_script, bool no_ignore,
                                     bool collect_ignores,
                                     unsigned int max_complexity_allowed) {
  FileAnalysis analysis;

  const std::string source = decode_source(source_code, lang);
  if (source.size() > UINT32_MAX)
    throw std::runtime_error("Failed to parse code: source is too large");
  TSTree* tree = ts_parser_parse_string(parser, nullptr, source.data(),
                                        static_cast<uint32_t>(source.size()));
  if (tree == nullptr) throw std::runtime_error("Failed to parse code");
  TSNode root_node = ts_tree_root_node(tree);
  if (ts_node_is_error(root_node) || ts_node_has_error(root_node)) {
    ts_tree_delete(tree);
    throw std::runtime_error("Failed to parse code");
  }

  const LanguageInfo* info = language_info(lang);
  if (info == nullptr) {
    ts_tree_delete(tree);
    return analysis;
  }

  const bool inspect_comments =
    (no_ignore || collect_ignores) && has_marker_keyword(source);
  std::vector<CommentNode> comments;
  if (inspect_comments) collect_comments(root_node, comments);

  std::vector<MarkerInfo> markers;
  if (!comments.empty()) {
    const auto starts = line_starts(source);
    for (size_t i = 0; i < comments.size(); ++i) {
      const auto& comment = comments[i];
      const size_t end = std::min<size_t>(comment.end_byte, source.size());
      if (comment.start_byte >= end) continue;
      const std::string_view raw(source.data() + comment.start_byte,
                                 end - comment.start_byte);
      std::string_view first;
      auto row = marker_row_in_text(raw, comment.start_row, first);
      if (!row.has_value()) continue;
      bool own_line = comment.start_row == *row;
      if (own_line) {
        const size_t line_begin = starts[*row];
        own_line =
          comment.start_byte >= line_begin &&
          whitespace_only(std::string_view(source.data() + line_begin,
                                           comment.start_byte - line_begin));
      }
      markers.push_back(MarkerInfo{.comment_index = i,
                                   .row = *row,
                                   .text = normalized_marker_text(raw, first),
                                   .own_line = own_line,
                                   .comment_end_row = comment.end_row});
    }
  }

  std::string builder_source = source;
  if (no_ignore && !comments.empty())
    builder_source = sanitize_marker_comments(source, comments);

  ScoredFile scored =
    score_file_once(root_node, info, builder_source, check_script, true);
  analysis.functions = std::move(scored.functions);
  analysis.module_complexity = scored.module_complexity;
  analysis.complexity = scored.complexity;

  if (collect_ignores && !markers.empty()) {
    ScoredFile all_scored = scored;
    if (!no_ignore) {
      const std::string sanitized = sanitize_marker_comments(source, comments);
      all_scored = score_file_once(root_node, info, sanitized, false, false);
    }
    const auto starts = line_starts(source);
    std::vector<bool> used_comment(markers.size(), false);
    for (size_t m = 0; m < markers.size(); ++m) {
      if (used_comment[m]) continue;
      const auto& marker = markers[m];
      const auto& comment = comments[marker.comment_index];
      std::optional<size_t> attached_index;
      unsigned int attached_def_row = 0;
      for (size_t s = 0; s < all_scored.spans.size(); ++s) {
        const auto& span = all_scored.spans[s];
        const unsigned int def_row =
          definition_row(source, starts, span.start_row);
        const unsigned int header_end =
          header_end_row(source, starts, span.start_row, lang);
        const bool on_header =
          marker.row >= span.start_row && marker.row <= header_end;
        const bool above_start =
          marker.own_line && comment.end_row + 1 == span.start_row;
        if (!on_header && !above_start) continue;
        attached_index = s;
        attached_def_row = def_row;
        break;
      }
      if (!attached_index.has_value()) continue;
      used_comment[m] = true;
      const auto& span = all_scored.spans[*attached_index];
      analysis.ignored_locations.push_back(
        IgnoredLocation{.line = attached_def_row + 1, .comment = marker.text});
      if (span.complexity <= max_complexity_allowed) {
        analysis.removable_ignores.push_back(
          RemovableIgnore{.line = attached_def_row + 1,
                          .comment = marker.text,
                          .function = span.name,
                          .complexity = span.complexity});
      }
    }
  }

  ts_tree_delete(tree);
  return analysis;
}

std::vector<FunctionComplexity> functions_complexity_file(
  const std::string& source_code, TSParser* parser, Language lang,
  bool check_script, bool no_ignore) {
  return analyze_file_complexity(source_code, parser, lang, check_script,
                                 no_ignore)
    .functions;
}
