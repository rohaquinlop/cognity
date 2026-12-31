#include "../include/cognitive_complexity.h"
#include "../include/compatibility.h"
#include "../include/file_operations.h"
#include "../include/gsg.h"
#include "../include/languages.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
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

bool has_marker_keyword(std::string_view source) {
  for (const std::string_view word :
       {compatibility::kCognityMarker, compatibility::kIgnoreMarker,
        compatibility::kNoqaMarker}) {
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

void collect_comments(TSNode root, std::vector<CommentNode>& out,
                      std::span<const std::string_view> comment_types) {
  std::vector<TSNode> stack{root};
  while (!stack.empty()) {
    TSNode node = stack.back();
    stack.pop_back();
    if (is_comment_type(comment_types, ts_node_grammar_type(node))) {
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

bool marker_word_at(std::string_view source, size_t pos, size_t end) {
  for (const std::string_view word :
       {compatibility::kCognityMarker, compatibility::kIgnoreMarker,
        compatibility::kNoqaMarker}) {
    const size_t word_end = pos + word.size();
    if (word_end > end || !ascii_ieq(source, pos, word)) continue;
    if (word_end < end && marker_ident(source[word_end])) continue;
    return true;
  }
  return false;
}

void sanitize_comment(std::string& out, const std::string& source,
                      const CommentNode& comment) {
  const size_t end = std::min<size_t>(comment.end_byte, source.size());
  for (size_t i = comment.start_byte; i < end; ++i) {
    if (i > comment.start_byte && marker_ident(source[i - 1])) continue;
    if (marker_word_at(source, i, end)) out[i] = 'x';
  }
}

std::string sanitize_marker_comments(const std::string& source,
                                     const std::vector<CommentNode>& comments) {
  std::string out = source;
  for (const auto& comment : comments) sanitize_comment(out, source, comment);
  return out;
}

struct FunctionSpan {
  std::string name;
  unsigned int start_row{0};
  unsigned int end_row{0};
  unsigned int complexity{0};
  uint32_t start_byte{0};
  uint32_t end_byte{0};
  std::vector<std::string> suppressed_rules;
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
  std::vector<IgnoreHit> ignore_hits;
  unsigned int module_complexity{0};
  unsigned int complexity{0};
};

void append_suppressed_rules(FunctionSpan& span,
                             const std::vector<std::string>& rules) {
  for (const auto& rule : rules) {
    if (std::ranges::find(span.suppressed_rules, rule) ==
        span.suppressed_rules.end())
      span.suppressed_rules.push_back(rule);
  }
}

void attach_suppressed_rules(FunctionSpan& span,
                             const std::vector<IgnoreHit>& ignore_hits) {
  for (const auto& hit : ignore_hits) {
    if (hit.whole_function || hit.rules.empty()) continue;
    if (hit.def_start_byte < span.start_byte ||
        hit.def_start_byte > span.end_byte)
      continue;
    append_suppressed_rules(span, hit.rules);
  }
}

unsigned int score_function_children(const GSGNode& fn,
                                     std::vector<LineComplexity>& lines,
                                     bool collect_lines) {
  unsigned int c = 0;
  for (const auto& ch : fn.children) {
    auto [cc, l] = compute_cognitive_complexity_gsg(ch, 0);
    c += cc;
    if (collect_lines) lines.insert(lines.end(), l.begin(), l.end());
  }
  return c;
}

void add_recursive_call_costs(unsigned int& c,
                              std::vector<LineComplexity>& lines,
                              const GSGNode& fn,
                              const std::vector<RecursiveDef>& recursive,
                              bool collect_lines) {
  auto first = std::ranges::lower_bound(recursive, fn.loc.start_byte, {},
                                        &RecursiveDef::def_start_byte);
  auto last = std::ranges::lower_bound(recursive, fn.loc.end_byte, {},
                                       &RecursiveDef::def_start_byte);
  for (const auto& r : std::ranges::subrange(first, last)) {
    c += 1;
    if (collect_lines)
      lines.push_back(build_line_complexity_from_loc(r.call, 1));
  }
}

unsigned int record_function(const GSGNode& fn,
                             const std::vector<RecursiveDef>& recursive,
                             const std::vector<size_t>& starts,
                             const std::vector<IgnoreHit>& ignore_hits,
                             ScoredFile& scored, bool report) {
  std::vector<LineComplexity> lines;
  unsigned int c = score_function_children(fn, lines, report);
  add_recursive_call_costs(c, lines, fn, recursive, report);
  const unsigned int end_row = row_for_byte(starts, fn.loc.end_byte);
  FunctionSpan span{.name = fn.name,
                    .start_row = fn.loc.row,
                    .end_row = end_row,
                    .complexity = c,
                    .start_byte = fn.loc.start_byte,
                    .end_byte = fn.loc.end_byte};
  attach_suppressed_rules(span, ignore_hits);
  scored.spans.push_back(span);
  // Callers sum the return value into the file score; ignored functions keep
  // their span but contribute no cost.
  if (!report) return 0;
  FunctionComplexity fc{.name = fn.name,
                        .complexity = c,
                        .row = fn.loc.row,
                        .start_col = fn.loc.start_col,
                        .end_col = fn.loc.end_col,
                        .lines = std::move(lines),
                        .end_row = end_row};
  fc.suppressed_rule_ids = span.suppressed_rules;
  scored.functions.push_back(std::move(fc));
  return c;
}

ScoredFile score_file_once(TSNode root_node, const LanguageInfo* info,
                           const std::string& source, bool check_script,
                           bool include_module, bool include_ignored) {
  ScoredFile scored;
  auto builder = info->make_builder();
  auto func_nodes =
    builder->build_functions(root_node, source, include_ignored);
  scored.ignore_hits = builder->ignore_hits();
  GSGNode module_node;
  if (include_module)
    module_node = builder->build_module(root_node, source, check_script);
  auto recursive = builder->recursive_defs(root_node, source);
  std::ranges::sort(recursive, {}, &RecursiveDef::def_start_byte);
  const auto starts = line_starts(source);
  unsigned int functions_complexity = 0;
  for (const auto& fn : func_nodes)
    functions_complexity += record_function(
      fn, recursive, starts, scored.ignore_hits, scored, !fn.ignored);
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

TSTree* parse_source_tree(const std::string& source, TSParser* parser) {
  if (source.size() > UINT32_MAX)
    throw std::runtime_error("Failed to parse code: source is too large");
  TSTree* tree = ts_parser_parse_string(parser, nullptr, source.data(),
                                        static_cast<uint32_t>(source.size()));
  if (tree == nullptr) throw std::runtime_error("Failed to parse code");
  return tree;
}

std::vector<CommentNode> inspect_source_comments(
  TSNode root_node, const std::string& source, bool no_ignore,
  bool collect_ignores, std::span<const std::string_view> comment_types) {
  std::vector<CommentNode> comments;
  if ((no_ignore || collect_ignores) && has_marker_keyword(source))
    collect_comments(root_node, comments, comment_types);
  return comments;
}

const FunctionSpan* find_matching_span(const std::vector<FunctionSpan>& spans,
                                       const IgnoreHit& hit) {
  const FunctionSpan* match = nullptr;
  for (const auto& span : spans) {
    if (hit.def_start_byte < span.start_byte ||
        hit.def_start_byte > span.end_byte)
      continue;
    if (match == nullptr || (span.end_byte - span.start_byte) <
                              (match->end_byte - match->start_byte))
      match = &span;
  }
  return match;
}

void record_ignore_locations(const std::vector<IgnoreHit>& hits,
                             const std::vector<FunctionSpan>& spans,
                             unsigned int max_complexity_allowed,
                             FileAnalysis& analysis) {
  for (const auto& hit : hits) {
    if (!hit.whole_function) continue;
    const FunctionSpan* match = find_matching_span(spans, hit);
    if (match == nullptr) continue;
    const unsigned int line = hit.def_row + 1;
    analysis.ignored_locations.push_back(
      IgnoredLocation{.line = line, .comment = hit.comment});
    if (match->complexity <= max_complexity_allowed) {
      analysis.removable_ignores.push_back(
        RemovableIgnore{.line = line,
                        .comment = hit.comment,
                        .function = match->name,
                        .complexity = match->complexity});
    }
  }
}

}  // namespace

FileAnalysis analyze_file_complexity(const std::string& source_code,
                                     TSParser* parser, Language lang,
                                     bool check_script, bool no_ignore,
                                     bool collect_ignores,
                                     unsigned int max_complexity_allowed) {
  return analyze_decoded_complexity(decode_source(source_code, lang), parser,
                                    lang, check_script, no_ignore,
                                    collect_ignores, max_complexity_allowed);
}

FileAnalysis analyze_decoded_complexity(const std::string& source,
                                        TSParser* parser, Language lang,
                                        bool check_script, bool no_ignore,
                                        bool collect_ignores,
                                        unsigned int max_complexity_allowed) {
  FileAnalysis analysis;

  TSTree* tree = parse_source_tree(source, parser);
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

  const std::vector<CommentNode> comments =
    inspect_source_comments(root_node, source, no_ignore, collect_ignores,
                            language_comment_types(lang));

  const std::string sanitized_source =
    comments.empty() ? source : sanitize_marker_comments(source, comments);
  const std::string builder_source = no_ignore ? sanitized_source : source;

  ScoredFile scored =
    score_file_once(root_node, info, builder_source, check_script, true,
                    collect_ignores && !no_ignore);

  if (collect_ignores && !comments.empty()) {
    if (no_ignore) {
      ScoredFile original =
        score_file_once(root_node, info, source, false, false, false);
      record_ignore_locations(original.ignore_hits, scored.spans,
                              max_complexity_allowed, analysis);
    } else {
      record_ignore_locations(scored.ignore_hits, scored.spans,
                              max_complexity_allowed, analysis);
    }
  }

  analysis.functions = std::move(scored.functions);
  analysis.module_complexity = scored.module_complexity;
  analysis.complexity = scored.complexity;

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
