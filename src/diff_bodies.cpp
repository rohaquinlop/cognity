#include "../include/diff_internal.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../include/cognitive_complexity.h"
#include "../include/file_operations.h"
#include "../include/function_identity.h"
#include "../include/markers.h"
#include "../include/ts_handles.h"

namespace diff_detail {

struct ContentAnalysis {
  bool parsed{false};
  std::vector<FunctionComplexity> functions;
};

ContentAnalysis analyze_normalized_content(const std::string& source,
                                           Language lang,
                                           const std::string& path,
                                           bool no_ignore) {
  ContentAnalysis result;
  const LanguageInfo* info = language_info(lang);
  if (info == nullptr) return result;
  TsParser parser(ts_parser_new());
  if (!parser) return result;
  if (!ts_parser_set_language(parser.get(), info->grammar(path))) return result;
  try {
    auto analysis = analyze_normalized_complexity(source, parser.get(), lang,
                                                  false, no_ignore, false, 15);
    result.functions = std::move(analysis.functions);
    result.parsed = true;
  } catch (const std::runtime_error&) {
    result.parsed = false;
  }
  return result;
}

ContentAnalysis analyze_content(const std::string& content, Language lang,
                                const std::string& path, bool no_ignore) {
  if (language_info(lang) == nullptr) return ContentAnalysis{};
  std::string source;
  try {
    source = decode_source(content, lang);
  } catch (const std::runtime_error&) {
    return ContentAnalysis{};
  }
  return analyze_normalized_content(source, lang, path, no_ignore);
}

std::map<std::string, unsigned int> keyed_complexities(
  const std::vector<FunctionComplexity>& functions) {
  std::map<std::string, unsigned int> map;
  const auto keys = identity::function_keys(functions);
  for (std::size_t i = 0; i < functions.size(); ++i)
    map[keys[i]] = functions[i].complexity;
  return map;
}

void drop_marked(
  std::map<std::string, unsigned int>& old_map,
  const std::map<std::string, unsigned int>& current_map,
  const std::function<std::optional<std::map<std::string, unsigned int>>()>&
    unmarked) {
  bool all_present = true;
  for (const auto& [key, value] : old_map) {
    (void)value;
    if (!current_map.contains(key)) {
      all_present = false;
      break;
    }
  }
  if (all_present) return;
  const auto unmarked_map = unmarked();
  if (!unmarked_map.has_value()) return;
  for (auto it = old_map.begin(); it != old_map.end();) {
    if (!current_map.contains(it->first) && unmarked_map->contains(it->first)) {
      it = old_map.erase(it);
    } else {
      ++it;
    }
  }
}

bool is_function_node(const std::string& type) {
  return type.find("function") != std::string::npos ||
         type == "method_definition" || type == "arrow_function" ||
         type == "lambda_expression" || type == "method_signature";
}

void tokenize_node(TSNode node, const std::string& source, std::string& out,
                   std::span<const std::string_view> comment_types) {
  const std::string type = ts_node_grammar_type(node);
  if (is_comment_type(comment_types, type)) return;
  const uint32_t child_count = ts_node_child_count(node);
  if (child_count == 0) {
    const uint32_t start = ts_node_start_byte(node);
    const uint32_t end = ts_node_end_byte(node);
    if (start <= source.size() && end <= source.size() && start <= end) {
      out.append(source, start, end - start);
      out.push_back('\x1f');
    }
    return;
  }
  for (uint32_t i = 0; i < child_count; ++i)
    tokenize_node(ts_node_child(node, i), source, out, comment_types);
}

struct BodyCandidate {
  unsigned int start_row{0};
  unsigned int end_row{0};
  std::string token;
};

void collect_body_candidates(TSNode node, const std::string& source,
                             std::vector<BodyCandidate>& out,
                             std::span<const std::string_view> comment_types) {
  const std::string type = ts_node_grammar_type(node);
  if (type != "class_definition" && type != "class_declaration" &&
      type != "class" && type != "struct_specifier" &&
      type != "class_specifier" && is_function_node(type)) {
    const TSNode body = ts_node_child_by_field_name(node, "body", 4);
    if (!ts_node_is_null(body)) {
      BodyCandidate candidate;
      candidate.start_row = ts_node_start_point(node).row;
      candidate.end_row = ts_node_end_point(node).row;
      tokenize_node(body, source, candidate.token, comment_types);
      out.push_back(std::move(candidate));
    }
  }
  const uint32_t count = ts_node_named_child_count(node);
  for (uint32_t i = 0; i < count; ++i)
    collect_body_candidates(ts_node_named_child(node, i), source, out,
                            comment_types);
}

using BodyMap = std::map<std::pair<std::string, unsigned int>, std::string>;

bool body_candidate_within(const BodyCandidate& candidate, unsigned int start,
                           unsigned int end) {
  return candidate.start_row >= start && candidate.end_row <= end;
}

const BodyCandidate* best_body_candidate(
  const std::vector<BodyCandidate>& candidates, unsigned int start,
  unsigned int end) {
  const BodyCandidate* best = nullptr;
  for (const auto& candidate : candidates) {
    if (!body_candidate_within(candidate, start, end)) continue;
    if (candidate.end_row != end) {
      if (best == nullptr) best = &candidate;
      continue;
    }
    if (best == nullptr || candidate.start_row < best->start_row)
      best = &candidate;
  }
  return best;
}

BodyMap extract_body_tokens(const std::string& source, Language lang,
                            const std::string& path,
                            const std::vector<FunctionComplexity>& functions) {
  BodyMap result;
  const LanguageInfo* info = language_info(lang);
  if (info == nullptr || !source_fits_parser(source.size())) return result;
  TsParser parser(ts_parser_new());
  if (!parser) return result;
  if (!ts_parser_set_language(parser.get(), info->grammar(path))) return result;
  TsTree tree(ts_parser_parse_string(parser.get(), nullptr, source.data(),
                                     static_cast<uint32_t>(source.size())));
  if (!tree) return result;
  const TSNode root = ts_tree_root_node(tree.get());
  if (ts_node_is_error(root) || ts_node_has_error(root)) return result;
  std::vector<BodyCandidate> candidates;
  collect_body_candidates(root, source, candidates,
                          language_comment_types(lang));
  for (const auto& fn : functions) {
    const BodyCandidate* best =
      best_body_candidate(candidates, fn.row, fn.end_row);
    if (best != nullptr) result[{fn.name, fn.row}] = best->token;
  }
  return result;
}

void append_entries_for_file(
  DiffReport& report, ComparedFile& compared,
  const std::map<std::string, unsigned int>& old_map,
  const std::map<std::string, unsigned int>& current_map) {
  compared.entry_start = report.entries.size();
  std::set<std::string> names;
  for (const auto& [name, value] : old_map) names.insert(name);
  for (const auto& [name, value] : current_map) names.insert(name);
  for (const auto& name : names) {
    DiffEntry entry;
    entry.file_path = compared.display_path;
    entry.func_name = name;
    auto old_it = old_map.find(name);
    if (old_it != old_map.end()) entry.old_complexity = old_it->second;
    auto new_it = current_map.find(name);
    if (new_it != current_map.end()) entry.new_complexity = new_it->second;
    report.entries.push_back(std::move(entry));
  }
  compared.entry_end = report.entries.size();
}

std::optional<std::string> read_file_string(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) return std::nullopt;
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

std::string trim_end_whitespace(std::string value) {
  while (!value.empty() && static_cast<unsigned char>(value.back()) <= 0x20u)
    value.pop_back();
  return value;
}

struct CommentRange {
  std::size_t start{0};
  std::size_t end{0};
};

std::vector<CommentRange> collect_comment_ranges(const std::string& content,
                                                 Language lang,
                                                 const std::string& path) {
  const LanguageInfo* info = language_info(lang);
  if (info == nullptr || !source_fits_parser(content.size())) return {};
  TsParser parser(ts_parser_new());
  if (!parser) return {};
  if (!ts_parser_set_language(parser.get(), info->grammar(path))) return {};
  TsTree tree(ts_parser_parse_string(parser.get(), nullptr, content.data(),
                                     static_cast<uint32_t>(content.size())));
  if (!tree) return {};
  std::vector<CommentRange> ranges;
  const auto comment_types = language_comment_types(lang);
  std::vector<TSNode> stack{ts_tree_root_node(tree.get())};
  while (!stack.empty()) {
    const TSNode node = stack.back();
    stack.pop_back();
    if (is_comment_type(comment_types, ts_node_grammar_type(node))) {
      ranges.push_back(CommentRange{.start = ts_node_start_byte(node),
                                    .end = ts_node_end_byte(node)});
      continue;
    }
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < count; ++i)
      stack.push_back(ts_node_named_child(node, i));
  }
  return ranges;
}

void mark_marker_comments(const std::string& content,
                          const std::vector<CommentRange>& ranges,
                          std::vector<bool>& skip) {
  for (const auto& range : ranges) {
    const std::size_t start =
      std::min<std::size_t>(range.start, content.size());
    const std::size_t end = std::min<std::size_t>(range.end, content.size());
    if (start >= end) continue;
    const std::string_view text(content.data() + start, end - start);
    if (!markers::comment_has_marker(text)) continue;
    for (std::size_t i = start; i < end; ++i) skip[i] = true;
  }
}

std::string line_without_skipped(const std::string& content, std::size_t start,
                                 std::size_t end,
                                 const std::vector<bool>& skip) {
  std::string line;
  line.reserve(end - start);
  for (std::size_t i = start; i < end; ++i)
    if (!skip[i]) line.push_back(content[i]);
  return line;
}

std::vector<std::string> strip_language_markers(const std::string& content,
                                                Language lang,
                                                const std::string& path) {
  const auto ranges = collect_comment_ranges(content, lang, path);
  std::vector<bool> skip(content.size(), false);
  mark_marker_comments(content, ranges, skip);
  std::vector<std::string> lines;
  std::size_t start = 0;
  while (start < content.size()) {
    const std::size_t newline = content.find('\n', start);
    const std::size_t end =
      newline == std::string::npos ? content.size() : newline;
    std::size_t content_end = end;
    if (content_end > start && content[content_end - 1] == '\r') --content_end;
    lines.push_back(trim_end_whitespace(
      line_without_skipped(content, start, content_end, skip)));
    if (newline == std::string::npos) break;
    start = newline + 1;
  }
  return lines;
}

std::vector<std::string> split_source_lines(const std::string& content) {
  std::vector<std::string> lines;
  std::size_t start = 0;
  while (start < content.size()) {
    const std::size_t newline = content.find('\n', start);
    const std::size_t end =
      newline == std::string::npos ? content.size() : newline;
    std::string line = content.substr(start, end - start);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    lines.push_back(std::move(line));
    if (newline == std::string::npos) break;
    start = newline + 1;
  }
  return lines;
}

std::string function_text_without_markers(const std::vector<std::string>& lines,
                                          const FunctionComplexity& function) {
  if (lines.empty()) return {};
  const std::size_t first = std::min<std::size_t>(function.row, lines.size());
  std::size_t end = std::min<std::size_t>(
    static_cast<std::size_t>(function.end_row) + 1, lines.size());
  if (end <= first) end = std::min(first + 1, lines.size());
  std::string out;
  for (std::size_t i = first; i < end; ++i) {
    if (i > first) out.push_back('\n');
    out += lines[i];
  }
  return out;
}

struct HiddenFunction {
  std::string text;
  FunctionComplexity function;
};

struct MarkedFunctions {
  std::vector<HiddenFunction> hidden;
  std::set<std::pair<std::string, std::string>> visible;
};

MarkedFunctions marked_functions(const std::string& content, Language lang,
                                 const std::string& language_path) {
  MarkedFunctions result;
  if (!markers::has_keyword(content)) return result;
  auto unmarked = analyze_content(content, lang, language_path, true);
  auto marked = analyze_content(content, lang, language_path, false);
  if (!unmarked.parsed || !marked.parsed) return result;
  std::ranges::stable_sort(unmarked.functions, [](const FunctionComplexity& a,
                                                  const FunctionComplexity& b) {
    return a.row < b.row;
  });
  std::set<std::pair<std::string, unsigned int>> shown;
  for (const auto& fn : marked.functions) shown.insert({fn.name, fn.row});
  std::vector<std::string> lines = split_source_lines(content);
  if (lang == Language::Python) {
    for (auto& line : lines) line = markers::strip_from_line(line);
  } else {
    lines = strip_language_markers(content, lang, language_path);
  }
  for (const auto& fn : unmarked.functions) {
    const std::string text = function_text_without_markers(lines, fn);
    if (shown.contains({fn.name, fn.row}))
      result.visible.insert({fn.name, text});
    else
      result.hidden.push_back(HiddenFunction{.text = text, .function = fn});
  }
  return result;
}

std::string trim_copy(std::string value) {
  std::size_t begin = 0;
  while (begin < value.size() &&
         static_cast<unsigned char>(value[begin]) <= 0x20u)
    ++begin;
  std::size_t end = value.size();
  while (end > begin && static_cast<unsigned char>(value[end - 1]) <= 0x20u)
    --end;
  return value.substr(begin, end - begin);
}

std::size_t shared_lines(const std::string& left, const std::string& right) {
  std::map<std::string, std::size_t> counts;
  for (const auto& line : split_source_lines(left)) {
    const std::string trimmed = trim_copy(line);
    if (!trimmed.empty()) ++counts[trimmed];
  }
  std::size_t shared = 0;
  for (const auto& line : split_source_lines(right)) {
    const std::string trimmed = trim_copy(line);
    if (trimmed.empty()) continue;
    auto it = counts.find(trimmed);
    if (it != counts.end() && it->second > 0) {
      --it->second;
      ++shared;
    }
  }
  return shared;
}

struct SharedPair {
  std::size_t shared{0};
  bool visible_candidate{false};
  std::size_t function{0};
  std::size_t candidate{0};
};

std::vector<SharedPair> collect_shared_pairs(
  const std::vector<HiddenFunction>& functions,
  const std::vector<std::string>& candidates, std::size_t hidden_count) {
  std::vector<SharedPair> pairs;
  for (std::size_t function = 0; function < functions.size(); ++function) {
    for (std::size_t candidate = 0; candidate < candidates.size();
         ++candidate) {
      const std::size_t shared =
        shared_lines(functions[function].text, candidates[candidate]);
      if (shared > 0)
        pairs.push_back(
          SharedPair{.shared = shared,
                     .visible_candidate = candidate >= hidden_count,
                     .function = function,
                     .candidate = candidate});
    }
  }
  return pairs;
}

bool shared_pair_before(const SharedPair& left, const SharedPair& right) {
  if (left.shared != right.shared) return left.shared > right.shared;
  if (left.visible_candidate != right.visible_candidate)
    return left.visible_candidate;
  if (left.function != right.function) return left.function < right.function;
  return left.candidate < right.candidate;
}

std::set<std::size_t> pair_by_shared_lines(
  const std::vector<HiddenFunction>& functions,
  const std::vector<std::string>& candidates, std::size_t hidden_count) {
  auto pairs = collect_shared_pairs(functions, candidates, hidden_count);
  std::ranges::sort(pairs, shared_pair_before);
  std::set<std::size_t> paired_functions;
  std::set<std::size_t> paired_candidates;
  for (const auto& pair : pairs) {
    if (!paired_functions.contains(pair.function) &&
        !paired_candidates.contains(pair.candidate)) {
      paired_functions.insert(pair.function);
      paired_candidates.insert(pair.candidate);
    }
  }
  return paired_candidates;
}

std::map<std::string, std::vector<HiddenFunction>> group_hidden_by_name(
  const std::vector<HiddenFunction>& hidden) {
  std::map<std::string, std::vector<HiddenFunction>> by_name;
  for (const auto& item : hidden) by_name[item.function.name].push_back(item);
  return by_name;
}

std::vector<HiddenFunction> take_hidden_for_name(
  std::map<std::string, std::vector<HiddenFunction>>& by_name,
  const std::string& name) {
  auto it = by_name.find(name);
  if (it == by_name.end()) return {};
  auto hidden = std::move(it->second);
  by_name.erase(it);
  return hidden;
}

std::vector<HiddenFunction> remove_matched_hidden(
  const std::vector<HiddenFunction>& hidden_now,
  std::vector<HiddenFunction>& hidden_at_ref) {
  std::vector<HiddenFunction> remaining;
  for (const auto& hidden : hidden_now) {
    auto match = std::ranges::find_if(
      hidden_at_ref,
      [&](const HiddenFunction& other) { return other.text == hidden.text; });
    if (match != hidden_at_ref.end()) {
      hidden_at_ref.erase(match);
    } else {
      remaining.push_back(hidden);
    }
  }
  return remaining;
}

std::vector<std::string> newly_visible_texts(const MarkedFunctions& at_ref,
                                             const MarkedFunctions& marked_now,
                                             const std::string& name) {
  std::vector<std::string> out;
  for (const auto& [visible_name, visible_text] : marked_now.visible) {
    if (visible_name != name) continue;
    if (at_ref.visible.contains({visible_name, visible_text})) continue;
    out.push_back(visible_text);
  }
  std::ranges::sort(out);
  return out;
}

std::vector<std::string> build_body_candidates(
  const std::vector<HiddenFunction>& hidden_now,
  const std::vector<std::string>& unmarked_now) {
  std::vector<std::string> candidates;
  candidates.reserve(hidden_now.size() + unmarked_now.size());
  for (const auto& hidden : hidden_now) candidates.push_back(hidden.text);
  candidates.insert(candidates.end(), unmarked_now.begin(), unmarked_now.end());
  return candidates;
}

void append_unpaired_functions(const std::vector<HiddenFunction>& hidden_now,
                               const std::vector<HiddenFunction>& hidden_at_ref,
                               const std::vector<std::string>& unmarked_now,
                               std::vector<FunctionComplexity>& listed) {
  const auto candidates = build_body_candidates(hidden_now, unmarked_now);
  const auto paired =
    pair_by_shared_lines(hidden_at_ref, candidates, hidden_now.size());
  for (std::size_t i = 0; i < hidden_now.size(); ++i)
    if (!paired.contains(i)) listed.push_back(hidden_now[i].function);
}

std::vector<IgnoredByChange> compute_ignored_by_change(
  const std::string& display_path,
  const std::optional<std::string>& old_content,
  const std::optional<std::string>& new_content, Language lang,
  const std::string& language_path) {
  std::vector<IgnoredByChange> result;
  if (!new_content.has_value()) return result;
  if (!markers::has_keyword(*new_content)) return result;
  MarkedFunctions at_ref;
  if (old_content.has_value())
    at_ref = marked_functions(*old_content, lang, language_path);
  auto at_ref_by_name = group_hidden_by_name(at_ref.hidden);
  const auto marked_now = marked_functions(*new_content, lang, language_path);
  const auto now_by_name = group_hidden_by_name(marked_now.hidden);
  std::vector<FunctionComplexity> listed;
  for (const auto& [name, hidden_now] : now_by_name) {
    auto hidden_at_ref = take_hidden_for_name(at_ref_by_name, name);
    const auto remaining = remove_matched_hidden(hidden_now, hidden_at_ref);
    const auto unmarked_now = newly_visible_texts(at_ref, marked_now, name);
    append_unpaired_functions(remaining, hidden_at_ref, unmarked_now, listed);
  }
  std::ranges::stable_sort(
    listed, [](const FunctionComplexity& a, const FunctionComplexity& b) {
      return a.row < b.row;
    });
  for (const auto& fn : listed) {
    result.push_back(IgnoredByChange{.file_path = display_path,
                                     .func_name = fn.name,
                                     .line_start = fn.row + 1,
                                     .complexity = fn.complexity});
  }
  return result;
}

bool is_ident_char(unsigned char c) {
  return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
         (c >= 'a' && c <= 'z') || c == '_' || c >= 0x80;
}

// Conservative guard for very long logical lines, whose deep parse trees
// must not be walked recursively. Matches the reference's safety fallback:
// such a file does not contribute function bodies to the gate comparison.
constexpr std::size_t kMaxLogicalLineTokens = 1024;

void skip_logical_line_comment(const std::string& content, std::size_t& i) {
  while (i < content.size() && content[i] != '\n') ++i;
}

void scan_triple_quoted(const std::string& content, std::size_t& i,
                        char quote) {
  i += 3;
  while (i + 2 < content.size() &&
         !(content[i] == quote && content[i + 1] == quote &&
           content[i + 2] == quote))
    ++i;
  i = std::min(content.size(), i + 3);
}

void scan_normal_quoted(const std::string& content, std::size_t& i,
                        char quote) {
  ++i;
  bool escaped = false;
  while (i < content.size()) {
    const char ch = content[i++];
    if (ch == '\n') break;
    if (escaped) {
      escaped = false;
      continue;
    }
    if (ch == '\\') {
      escaped = true;
      continue;
    }
    if (ch == quote) break;
  }
}

bool scan_quoted_token(const std::string& content, std::size_t& i,
                       std::size_t& run) {
  const char quote = content[i];
  const bool triple = i + 2 < content.size() && content[i + 1] == quote &&
                      content[i + 2] == quote;
  if (++run > kMaxLogicalLineTokens) return true;
  if (triple)
    scan_triple_quoted(content, i, quote);
  else
    scan_normal_quoted(content, i, quote);
  return false;
}

bool scan_identifier_token(const std::string& content, std::size_t& i,
                           std::size_t& run) {
  if (++run > kMaxLogicalLineTokens) return true;
  while (i < content.size() &&
         is_ident_char(static_cast<unsigned char>(content[i])) &&
         content[i] != '\n')
    ++i;
  return false;
}

bool scan_logical_token(const std::string& content, std::size_t& i,
                        std::size_t& run) {
  const auto c = static_cast<unsigned char>(content[i]);
  if (c == ' ' || c == '\t' || c == '\r') {
    ++i;
    return false;
  }
  if (c == '#') {
    skip_logical_line_comment(content, i);
    return false;
  }
  if (c == '\'' || c == '"') return scan_quoted_token(content, i, run);
  if (is_ident_char(c)) return scan_identifier_token(content, i, run);
  if (++run > kMaxLogicalLineTokens) return true;
  ++i;
  return false;
}

bool has_long_logical_line(const std::string& content) {
  std::size_t i = 0;
  while (i < content.size()) {
    std::size_t run = 0;
    while (i < content.size() && content[i] != '\n') {
      if (scan_logical_token(content, i, run)) return true;
    }
    if (i < content.size() && content[i] == '\n') ++i;
  }
  return false;
}

std::string body_key_with_repo(int repo, const std::string& token) {
  return std::to_string(repo) + "\x1e" + token;
}

void touch_body(BodyData& data, const std::string& key, int side) {
  auto& pair = data.counts[key];
  if (side == 0)
    pair.first++;
  else
    pair.second++;
}

std::set<int> blocked_repositories(
  const std::vector<ComparedFile>& compared_files) {
  std::set<int> blocked;
  for (const auto& cf : compared_files) {
    if (!cf.new_content.has_value()) continue;
    if (cf.old_content.has_value() && *cf.old_content == *cf.new_content)
      continue;
    if (has_long_logical_line(*cf.new_content)) blocked.insert(cf.repo_id);
  }
  return blocked;
}

std::string side_language_path(const std::string& configured,
                               const std::string& display_path) {
  return configured.empty() ? display_path : configured;
}

std::optional<BodyMap> analyzed_side_bodies(const std::string& content,
                                            const std::string& language_path,
                                            ContentAnalysis& analysis) {
  const Language lang = language_from_path(language_path);
  analysis = ContentAnalysis{};
  if (language_info(lang) == nullptr) return std::nullopt;
  std::string source;
  try {
    source = decode_source(content, lang);
  } catch (const std::runtime_error&) {
    return std::nullopt;
  }
  analysis = analyze_normalized_content(source, lang, language_path, true);
  if (!analysis.parsed) return std::nullopt;
  return extract_body_tokens(source, lang, language_path, analysis.functions);
}

void touch_side_bodies(BodyData& data, int repo_id, const BodyMap& bodies,
                       const std::vector<FunctionComplexity>& functions,
                       int side) {
  for (const auto& fn : functions) {
    const auto body = bodies.find({fn.name, fn.row});
    if (body != bodies.end())
      touch_body(data, body_key_with_repo(repo_id, body->second), side);
  }
}

void assign_entry_bodies_for_key(BodyData& data, const ComparedFile& cf,
                                 const std::vector<DiffEntry>& entries,
                                 const std::string& key, DiffStatus status,
                                 const std::string& token) {
  const std::string stored = body_key_with_repo(cf.repo_id, token);
  for (std::size_t index = cf.entry_start; index < cf.entry_end; ++index) {
    if (entries[index].func_name == key && entries[index].status() == status)
      data.entry_bodies[index] = stored;
  }
}

void assign_old_entry_bodies(BodyData& data, const ComparedFile& cf,
                             const BodyMap& bodies,
                             const std::vector<DiffEntry>& entries) {
  if (cf.old_visible.empty()) return;
  const auto keys = identity::function_keys(cf.old_visible);
  for (std::size_t i = 0; i < cf.old_visible.size(); ++i) {
    const auto body =
      bodies.find({cf.old_visible[i].name, cf.old_visible[i].row});
    if (body == bodies.end()) continue;
    assign_entry_bodies_for_key(data, cf, entries, keys[i], DiffStatus::Removed,
                                body->second);
  }
}

void assign_new_entry_bodies(BodyData& data, const ComparedFile& cf,
                             const BodyMap& bodies,
                             const std::vector<DiffEntry>& entries,
                             unsigned int max_complexity_allowed) {
  if (cf.new_visible.empty()) return;
  const auto keys = identity::function_keys(cf.new_visible);
  for (std::size_t i = 0; i < cf.new_visible.size(); ++i) {
    const auto body =
      bodies.find({cf.new_visible[i].name, cf.new_visible[i].row});
    if (body == bodies.end()) continue;
    if (cf.new_visible[i].complexity <= max_complexity_allowed) continue;
    assign_entry_bodies_for_key(data, cf, entries, keys[i], DiffStatus::New,
                                body->second);
  }
}

void process_old_bodies(BodyData& data, const ComparedFile& cf,
                        const std::vector<DiffEntry>& entries) {
  if (!cf.old_content.has_value() || has_long_logical_line(*cf.old_content))
    return;
  const std::string old_path =
    side_language_path(cf.old_path_for_language, cf.display_path);
  ContentAnalysis analysis;
  const auto bodies = analyzed_side_bodies(*cf.old_content, old_path, analysis);
  if (!bodies.has_value()) return;
  touch_side_bodies(data, cf.repo_id, *bodies, analysis.functions, 0);
  assign_old_entry_bodies(data, cf, *bodies, entries);
}

void process_new_bodies(BodyData& data, const ComparedFile& cf,
                        const std::vector<DiffEntry>& entries,
                        unsigned int max_complexity_allowed) {
  if (!cf.new_content.has_value() || has_long_logical_line(*cf.new_content))
    return;
  const std::string new_path =
    side_language_path(cf.new_path_for_language, cf.display_path);
  ContentAnalysis analysis;
  const auto bodies = analyzed_side_bodies(*cf.new_content, new_path, analysis);
  if (!bodies.has_value()) return;
  touch_side_bodies(data, cf.repo_id, *bodies, analysis.functions, 1);
  assign_new_entry_bodies(data, cf, *bodies, entries, max_complexity_allowed);
}

BodyData compute_bodies(const std::vector<ComparedFile>& compared_files,
                        const std::vector<DiffEntry>& entries,
                        unsigned int max_complexity_allowed) {
  BodyData data;
  data.entry_bodies.resize(entries.size());
  const auto blocked = blocked_repositories(compared_files);
  for (const auto& cf : compared_files) {
    if (blocked.contains(cf.repo_id)) continue;
    process_old_bodies(data, cf, entries);
    process_new_bodies(data, cf, entries, max_complexity_allowed);
  }
  return data;
}

std::optional<std::map<std::string, unsigned int>> unmarked_map_for(
  const std::optional<std::string>& new_content, Language lang,
  const std::string& path) {
  if (!new_content.has_value()) return std::nullopt;
  auto unmarked = analyze_content(*new_content, lang, path, true);
  if (!unmarked.parsed) return std::nullopt;
  return keyed_complexities(unmarked.functions);
}

void drop_marked_for_content(
  std::map<std::string, unsigned int>& old_map,
  const std::map<std::string, unsigned int>& current_map,
  const std::optional<std::string>& new_content, Language lang,
  const std::string& path) {
  drop_marked(old_map, current_map,
              [&]() { return unmarked_map_for(new_content, lang, path); });
}

void analyze_old_visible(ComparedFile& compared) {
  if (!compared.old_content.has_value()) return;
  const Language old_lang = language_from_path(compared.old_path_for_language);
  auto old_visible = analyze_content(*compared.old_content, old_lang,
                                     compared.old_path_for_language, false);
  compared.old_visible = std::move(old_visible.functions);
}

void analyze_new_visible(ComparedFile& compared) {
  if (!compared.new_content.has_value()) return;
  const Language new_lang = language_from_path(compared.new_path_for_language);
  auto new_visible = analyze_content(*compared.new_content, new_lang,
                                     compared.new_path_for_language, false);
  compared.new_visible = std::move(new_visible.functions);
}

}  // namespace diff_detail
