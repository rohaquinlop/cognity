#include "../include/fix_engine.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../include/file_operations.h"
#include "../include/output.h"

namespace {

std::vector<std::string> split_lines(const std::string& text) {
  std::vector<std::string> out;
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

std::string normalized_newlines(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '\r') {
      if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
      out.push_back('\n');
    } else {
      out.push_back(text[i]);
    }
  }
  return out;
}

struct LineIndex {
  std::vector<size_t> starts;

  explicit LineIndex(const std::string& code) {
    for (size_t i = 0; i < code.size(); ++i) {
      if (code[i] == '\n') {
        starts.push_back(i + 1);
      } else if (code[i] == '\r') {
        if (i + 1 < code.size() && code[i + 1] == '\n') ++i;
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
};

struct NormalizedSourceLine {
  std::string normalized;
  std::string decoded;
  std::vector<size_t> changed;
};

size_t leading_hspace(const std::string& text) {
  size_t i = 0;
  while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) ++i;
  return i;
}

struct TextCandidate {
  unsigned char byte{0};
  size_t score{0};
  size_t order{0};
  bool set{false};
};

constexpr size_t kExactMatchScore = std::numeric_limits<size_t>::max();
constexpr unsigned int kMinFuzzyMatch = 4;

void record_text_candidate(std::vector<TextCandidate>& candidates,
                           size_t position, unsigned char byte, size_t score,
                           size_t order) {
  if (position >= candidates.size()) return;
  auto& current = candidates[position];
  if (!current.set || score > current.score ||
      (score == current.score && order < current.order)) {
    current =
      TextCandidate{.byte = byte, .score = score, .order = order, .set = true};
  }
}

void apply_exact_line_candidates(const std::string& line,
                                 const NormalizedSourceLine& source,
                                 size_t d_indent, size_t s_indent,
                                 std::vector<TextCandidate>& candidates,
                                 size_t order) {
  for (size_t changed : source.changed) {
    if (changed < d_indent || changed >= source.normalized.size()) continue;
    const size_t target = s_indent + (changed - d_indent);
    if (target < line.size() && line[target] == source.normalized[changed])
      record_text_candidate(candidates, target,
                            static_cast<unsigned char>(source.decoded[changed]),
                            kExactMatchScore, order);
  }
}

bool lcs_table_allowed(size_t rows, size_t cols) {
  return rows <= 4097 && cols <= 4097 && rows * cols <= 4'000'000;
}

void record_fuzzy_segment_candidates(const std::string& line,
                                     const NormalizedSourceLine& source,
                                     size_t i, size_t j, unsigned int length,
                                     std::vector<TextCandidate>& candidates,
                                     size_t order) {
  const auto& dline = source.normalized;
  const auto& uline = source.decoded;
  for (size_t changed : source.changed) {
    if (changed < i - length || changed >= i) continue;
    const size_t target = (j - length) + (changed - (i - length));
    if (target >= line.size() || line[target] != dline[changed]) continue;
    record_text_candidate(candidates, target,
                          static_cast<unsigned char>(uline[changed]), length,
                          order);
  }
}

void apply_fuzzy_line_candidates(const std::string& line,
                                 const NormalizedSourceLine& source,
                                 std::vector<TextCandidate>& candidates,
                                 size_t order) {
  const auto& dline = source.normalized;
  if (dline.empty() || line.empty()) return;
  const size_t rows = dline.size() + 1;
  const size_t cols = line.size() + 1;
  if (!lcs_table_allowed(rows, cols)) return;
  std::vector<unsigned int> table(rows * cols, 0);
  for (size_t i = 1; i < rows; ++i) {
    for (size_t j = 1; j < cols; ++j) {
      if (dline[i - 1] != line[j - 1]) continue;
      const unsigned int length = table[(i - 1) * cols + (j - 1)] + 1;
      table[i * cols + j] = length;
      if (length < kMinFuzzyMatch) continue;
      record_fuzzy_segment_candidates(line, source, i, j, length, candidates,
                                      order);
    }
  }
}

std::string restore_normalized_line(
  const std::string& line,
  const std::vector<NormalizedSourceLine>& source_lines) {
  if (line.empty() || source_lines.empty()) return line;
  std::vector<TextCandidate> candidates(line.size());
  const size_t s_indent = leading_hspace(line);
  for (size_t order = 0; order < source_lines.size(); ++order) {
    const auto& source = source_lines[order];
    if (source.changed.empty() ||
        source.normalized.size() != source.decoded.size())
      continue;
    const auto& dline = source.normalized;
    const size_t d_indent = leading_hspace(dline);
    const bool exact = dline.size() - d_indent == line.size() - s_indent &&
                       line.compare(s_indent, std::string::npos, dline,
                                    d_indent, std::string::npos) == 0;
    if (exact) {
      apply_exact_line_candidates(line, source, d_indent, s_indent, candidates,
                                  order);
      continue;
    }
    apply_fuzzy_line_candidates(line, source, candidates, order);
  }
  std::string out = line;
  for (size_t i = 0; i < candidates.size(); ++i)
    if (candidates[i].set) out[i] = static_cast<char>(candidates[i].byte);
  return out;
}

std::string restore_normalized_text(
  const std::string& text,
  const std::vector<NormalizedSourceLine>& source_lines) {
  const std::string normalized = normalized_newlines(text);
  std::string out;
  out.reserve(normalized.size());
  size_t pos = 0;
  while (pos <= normalized.size()) {
    const size_t end = normalized.find('\n', pos);
    const size_t length =
      end == std::string::npos ? std::string::npos : end - pos;
    out +=
      restore_normalized_line(normalized.substr(pos, length), source_lines);
    if (end == std::string::npos) break;
    out.push_back('\n');
    pos = end + 1;
  }
  return out;
}

std::vector<NormalizedSourceLine> normalized_span_lines(
  const std::vector<std::string>& d_lines,
  const std::vector<std::string>& u_lines, unsigned int line_start,
  unsigned int line_end) {
  std::vector<NormalizedSourceLine> out;
  if (d_lines.size() != u_lines.size() || line_start == 0 ||
      line_end < line_start)
    return out;
  for (unsigned int line = line_start; line <= line_end; ++line) {
    if (line > d_lines.size()) break;
    const auto index = static_cast<size_t>(line - 1);
    const auto& dline = d_lines[index];
    const auto& uline = u_lines[index];
    if (dline.size() != uline.size()) continue;
    std::vector<size_t> changed;
    for (size_t i = 0; i < dline.size(); ++i)
      if (dline[i] != uline[i]) changed.push_back(i);
    if (changed.empty()) continue;
    out.push_back(NormalizedSourceLine{
      .normalized = dline, .decoded = uline, .changed = std::move(changed)});
  }
  return out;
}

std::optional<std::string> raw_safe_text(
  const std::string& text,
  const std::vector<NormalizedSourceLine>& source_lines,
  const std::string& raw_source, Language lang) {
  const std::string restored = restore_normalized_text(text, source_lines);
  try {
    return encode_source_text(restored, raw_source, lang);
  } catch (const std::runtime_error&) {
    return std::nullopt;
  }
}

struct Edit {
  size_t start{0};
  size_t end{0};
  std::string text;
};

std::string render_edits(const std::string& source,
                         const std::vector<Edit>& edits) {
  constexpr std::string_view kUtf8Bom = "\xEF\xBB\xBF";
  std::vector<const Edit*> ordered;
  ordered.reserve(edits.size());
  for (const auto& edit : edits) ordered.push_back(&edit);
  std::ranges::stable_sort(ordered, [](const Edit* a, const Edit* b) {
    if (a->start != b->start) return a->start < b->start;
    return a->end < b->end;
  });
  std::string rendered;
  rendered.reserve(source.size());
  size_t cursor = 0;
  for (const Edit* edit : ordered) {
    if (edit->start < cursor || edit->end > source.size()) return {};
    rendered.append(source, cursor, edit->start - cursor);
    rendered += edit->text;
    cursor = edit->end;
  }
  rendered.append(source, cursor, source.size() - cursor);
  if (source.starts_with(kUtf8Bom) && !rendered.starts_with(kUtf8Bom))
    rendered.insert(0, kUtf8Bom);
  return rendered;
}

std::optional<Edit> span_edit(const RefactorPlan& plan,
                              const CodeSuggestion& suggestion,
                              const std::string& source, const LineIndex& index,
                              const std::string& newline) {
  const auto start = index.byte_of_line(plan.line_start);
  if (!start.has_value()) return std::nullopt;
  const auto end_opt = index.byte_of_line(plan.line_end + 1);
  const size_t end = end_opt.has_value() ? *end_opt : source.size();
  if (*start > end) return std::nullopt;
  std::string text = normalized_newlines(suggestion.replacement);
  while (!text.empty() && text.back() == '\n') text.pop_back();
  std::string replaced;
  replaced.reserve(text.size() + 8);
  for (char c : text) {
    if (c == '\n')
      replaced += newline;
    else
      replaced.push_back(c);
  }
  if (end < source.size() || source.ends_with('\n') || source.ends_with('\r'))
    replaced += newline;
  return Edit{.start = *start, .end = end, .text = std::move(replaced)};
}

std::optional<std::vector<Edit>> plan_edits(const RefactorPlan& plan,
                                            const CodeSuggestion& suggestion,
                                            const std::string& source,
                                            const LineIndex& index,
                                            const std::string& newline) {
  auto span = span_edit(plan, suggestion, source, index, newline);
  if (!span.has_value()) return std::nullopt;
  std::vector<Edit> edits;
  edits.push_back(std::move(*span));
  for (const auto& insertion : suggestion.insertions) {
    const auto at = index.byte_of_line(insertion.before_line);
    if (!at.has_value()) return std::nullopt;
    std::string text = normalized_newlines(insertion.text);
    if (!text.ends_with('\n')) text.push_back('\n');
    std::string converted;
    converted.reserve(text.size() + 8);
    for (char c : text) {
      if (c == '\n')
        converted += newline;
      else
        converted.push_back(c);
    }
    edits.push_back(
      Edit{.start = *at, .end = *at, .text = std::move(converted)});
  }
  return edits;
}

bool overlaps(unsigned int line, std::pair<unsigned int, unsigned int> span) {
  return span.first < line && line <= span.second;
}

const char* skip_reason_text(FixSkipReason reason) {
  switch (reason) {
    case FixSkipReason::NotFixable:
      return "not safe to auto-apply";
    case FixSkipReason::Overlap:
      return "overlaps another fix";
    case FixSkipReason::ParseFailure:
      return "would break the parse";
  }
  return "not safe to auto-apply";
}

struct LineEditInfo {
  unsigned int line_start{0};
  unsigned int removed{0};
  unsigned int added{0};
  const AppliedFix* fix{nullptr};
};

std::vector<LineEditInfo> line_edits(const FixReport& report) {
  std::vector<LineEditInfo> out;
  for (const auto& fix : report.applied) {
    for (const auto& insertion : fix.insertions) {
      const unsigned int added =
        insertion.text.empty() ? 0 : line_count_of(insertion.text);
      out.push_back(LineEditInfo{.line_start = insertion.before_line,
                                 .removed = 0,
                                 .added = added,
                                 .fix = &fix});
    }
    const unsigned int added =
      fix.replacement.empty() ? 0 : line_count_of(fix.replacement);
    out.push_back(LineEditInfo{.line_start = fix.line_start,
                               .removed = fix.line_end - fix.line_start + 1,
                               .added = added,
                               .fix = &fix});
  }
  std::ranges::stable_sort(out,
                           [](const LineEditInfo& a, const LineEditInfo& b) {
                             if (a.line_start != b.line_start)
                               return a.line_start < b.line_start;
                             return a.removed < b.removed;
                           });
  return out;
}

void push_skipped_fix(FixReport& report, const RefactorPlan& plan,
                      FixSkipReason reason) {
  report.skipped.push_back(SkippedFix{
    .rule_id = plan.rule_id,
    .line_start = plan.line_start,
    .line_end = plan.line_end,
    .reason = reason,
  });
}

bool plan_overlaps_applied_span(
  const RefactorPlan& plan, const CodeSuggestion& suggestion,
  const std::pair<unsigned int, unsigned int>& span) {
  if (plan.line_start <= span.second && span.first <= plan.line_end)
    return true;
  for (const auto& insertion : suggestion.insertions)
    if (overlaps(insertion.before_line, span)) return true;
  return false;
}

bool plan_conflicts(
  const RefactorPlan& plan, const CodeSuggestion& suggestion,
  const std::vector<std::pair<unsigned int, unsigned int>>& applied_spans,
  const std::vector<unsigned int>& applied_insertions) {
  for (const auto& span : applied_spans)
    if (plan_overlaps_applied_span(plan, suggestion, span)) return true;
  for (unsigned int line : applied_insertions)
    if (overlaps(line, {plan.line_start, plan.line_end})) return true;
  return false;
}

struct AcceptedCandidate {
  std::vector<Edit> edits;
  std::string text;
};

std::optional<AcceptedCandidate> build_candidate(
  const std::string& source, const RefactorPlan& plan,
  const CodeSuggestion& suggestion, const LineIndex& index,
  const std::string& newline, const std::vector<Edit>& accepted,
  const SourceValidator& validator) {
  auto edits = plan_edits(plan, suggestion, source, index, newline);
  if (!edits.has_value()) return std::nullopt;
  std::vector<Edit> all = accepted;
  all.insert(all.end(), edits->begin(), edits->end());
  std::string text = render_edits(source, all);
  if (text.empty() && !source.empty()) return std::nullopt;
  if (validator && !validator(text)) return std::nullopt;
  return AcceptedCandidate{.edits = std::move(*edits), .text = std::move(text)};
}

bool refactor_plan_precedes(const RefactorPlan* a, const RefactorPlan* b) {
  if (a->line_start != b->line_start) return a->line_start < b->line_start;
  return a->line_end < b->line_end;
}

bool applied_fix_precedes(const AppliedFix& a, const AppliedFix& b) {
  if (a.line_start != b.line_start) return a.line_start < b.line_start;
  return a.line_end < b.line_end;
}

bool skipped_fix_precedes(const SkippedFix& a, const SkippedFix& b) {
  if (a.line_start != b.line_start) return a.line_start < b.line_start;
  return a.line_end < b.line_end;
}

void sort_fix_report(FixReport& report) {
  std::ranges::stable_sort(report.applied, applied_fix_precedes);
  std::ranges::stable_sort(report.skipped, skipped_fix_precedes);
}

}  // namespace

bool plan_is_fixable(const RefactorPlan& plan) {
  return plan.applicability == Applicability::MachineApplicable &&
         plan.suggestion.has_value() && plan.suggestion->spliceable &&
         plan.suggestion->applicability == Applicability::MachineApplicable;
}

FixReport apply_fixes(const std::string& source,
                      const std::vector<RefactorPlan>& plans,
                      const SourceValidator& validator) {
  const LineIndex index(source);
  const std::string newline(line_ending_of(source));
  std::vector<const RefactorPlan*> ordered;
  ordered.reserve(plans.size());
  for (const auto& plan : plans) ordered.push_back(&plan);
  std::ranges::stable_sort(ordered, refactor_plan_precedes);
  std::ranges::reverse(ordered);

  FixReport report;
  report.patched = source;
  std::vector<std::pair<unsigned int, unsigned int>> applied_spans;
  std::vector<unsigned int> applied_insertions;
  std::vector<Edit> accepted;

  for (const RefactorPlan* plan : ordered) {
    if (!plan_is_fixable(*plan) || !plan->suggestion.has_value()) {
      push_skipped_fix(report, *plan, FixSkipReason::NotFixable);
      continue;
    }
    const CodeSuggestion& suggestion = *plan->suggestion;
    if (plan_conflicts(*plan, suggestion, applied_spans, applied_insertions)) {
      push_skipped_fix(report, *plan, FixSkipReason::Overlap);
      continue;
    }
    auto candidate = build_candidate(source, *plan, suggestion, index, newline,
                                     accepted, validator);
    if (!candidate.has_value()) {
      push_skipped_fix(report, *plan, FixSkipReason::ParseFailure);
      continue;
    }
    report.patched = std::move(candidate->text);
    accepted.insert(accepted.end(), candidate->edits.begin(),
                    candidate->edits.end());
    applied_spans.emplace_back(plan->line_start, plan->line_end);
    for (const auto& insertion : suggestion.insertions)
      applied_insertions.push_back(insertion.before_line);
    report.applied.push_back(AppliedFix{
      .rule_id = plan->rule_id,
      .title = plan->title,
      .line_start = plan->line_start,
      .line_end = plan->line_end,
      .replacement = suggestion.replacement,
      .insertions = suggestion.insertions,
      .reduction = plan->estimated_reduction,
      .reduction_is_measured = plan->reduction_is_measured,
    });
  }

  sort_fix_report(report);
  return report;
}

FixReport apply_fixes_to_raw_source(const std::string& raw_source,
                                    const std::string& decoded_source,
                                    const std::string& normalized_source,
                                    Language lang,
                                    const std::vector<RefactorPlan>& plans,
                                    const SourceValidator& validator) {
  std::vector<RefactorPlan> raw_plans = plans;
  const auto d_lines = split_lines(normalized_source);
  const auto u_lines = split_lines(decoded_source);
  for (auto& plan : raw_plans) {
    if (!plan.suggestion.has_value() || !plan_is_fixable(plan)) continue;
    const auto source_lines =
      normalized_span_lines(d_lines, u_lines, plan.line_start, plan.line_end);
    auto& suggestion = *plan.suggestion;
    auto replacement =
      raw_safe_text(suggestion.replacement, source_lines, raw_source, lang);
    if (!replacement.has_value()) {
      suggestion.spliceable = false;
      continue;
    }
    suggestion.replacement = std::move(*replacement);
    for (auto& insertion : suggestion.insertions) {
      auto text = raw_safe_text(insertion.text, source_lines, raw_source, lang);
      if (!text.has_value()) {
        suggestion.spliceable = false;
        break;
      }
      insertion.text = std::move(*text);
    }
  }
  return apply_fixes(raw_source, raw_plans, validator);
}

LineMap::LineMap(unsigned int line_count) {
  if (line_count > 0) {
    segments_.push_back(Segment{.current_start = 1,
                                .current_len = line_count,
                                .original_start = 1,
                                .original_end = line_count,
                                .coarse = false});
  }
}

namespace {

template <typename Segment>
Segment shifted_segment(Segment segment, long long delta) {
  segment.current_start = static_cast<unsigned int>(
    static_cast<long long>(segment.current_start) + delta);
  return segment;
}

template <typename Segment>
bool append_zero_length_segment(const Segment& segment, unsigned int line_start,
                                long long delta,
                                std::vector<Segment>& rebuilt) {
  if (segment.current_len != 0) return false;
  if (segment.current_start < line_start)
    rebuilt.push_back(segment);
  else
    rebuilt.push_back(shifted_segment(segment, delta));
  return true;
}

template <typename Segment>
bool append_unaffected_segment(const Segment& segment, unsigned int line_start,
                               unsigned int line_end, unsigned int end,
                               long long delta, std::vector<Segment>& rebuilt) {
  if (end < line_start) {
    rebuilt.push_back(segment);
    return true;
  }
  if (segment.current_start > line_end) {
    rebuilt.push_back(shifted_segment(segment, delta));
    return true;
  }
  return false;
}

template <typename Segment>
void update_covered_span(
  const Segment& segment, unsigned int line_start, unsigned int line_end,
  unsigned int end,
  std::optional<std::pair<unsigned int, unsigned int>>& covered) {
  const unsigned int from = std::max(line_start, segment.current_start);
  const unsigned int to = std::min(line_end, end);
  const unsigned int mapped_start =
    segment.original_start + (from - segment.current_start);
  const unsigned int mapped_end =
    segment.original_start + (to - segment.current_start);
  if (covered.has_value()) {
    covered->first = std::min(covered->first, mapped_start);
    covered->second = std::max(covered->second, mapped_end);
  } else {
    covered = std::make_pair(mapped_start, mapped_end);
  }
}

template <typename Segment>
void append_split_segments(const Segment& segment, unsigned int line_start,
                           unsigned int line_end, unsigned int end,
                           long long delta, std::vector<Segment>& rebuilt) {
  if (segment.current_start < line_start) {
    Segment left = segment;
    left.current_len = line_start - segment.current_start;
    rebuilt.push_back(left);
  }
  if (end > line_end) {
    const unsigned int offset = line_end + 1 - segment.current_start;
    Segment right = segment;
    right.current_start = line_end + 1;
    right.current_len = end - line_end;
    right.original_start =
      segment.coarse ? segment.original_start : segment.original_start + offset;
    rebuilt.push_back(shifted_segment(right, delta));
  }
}

template <typename Segment>
void insert_rebuilt_segment(std::vector<Segment>& rebuilt, size_t insert_at,
                            const Segment& segment) {
  if (insert_at > rebuilt.size()) insert_at = rebuilt.size();
  rebuilt.insert(rebuilt.begin() + static_cast<long>(insert_at), segment);
}

}  // namespace

void LineMap::register_fix(unsigned int line_start, unsigned int line_end,
                           unsigned int new_line_count) {
  const long long delta = static_cast<long long>(new_line_count) -
                          static_cast<long long>(line_end - line_start + 1);
  std::vector<Segment> rebuilt;
  rebuilt.reserve(segments_.size() + 1);
  std::optional<std::pair<unsigned int, unsigned int>> covered;
  size_t insert_at = 0;

  for (const Segment& segment : segments_) {
    if (append_zero_length_segment(segment, line_start, delta, rebuilt))
      continue;
    const unsigned int end = segment.current_start + segment.current_len - 1;
    if (append_unaffected_segment(segment, line_start, line_end, end, delta,
                                  rebuilt))
      continue;
    if (!covered.has_value()) {
      insert_at =
        rebuilt.size() + (segment.current_start < line_start ? 1u : 0u);
    }
    update_covered_span(segment, line_start, line_end, end, covered);
    append_split_segments(segment, line_start, line_end, end, delta, rebuilt);
  }
  if (covered.has_value()) {
    const Segment merged{.current_start = line_start,
                         .current_len = new_line_count,
                         .original_start = covered->first,
                         .original_end = covered->second,
                         .coarse = true};
    insert_rebuilt_segment(rebuilt, insert_at, merged);
  }
  segments_ = std::move(rebuilt);
}

void LineMap::register_edit(unsigned int line_start, unsigned int removed,
                            unsigned int added) {
  if (removed == 0)
    register_fix(line_start, line_start, added + 1);
  else
    register_fix(line_start, line_start + removed - 1, added);
}

std::pair<unsigned int, unsigned int> LineMap::original_span(
  unsigned int line_start, unsigned int line_end) const {
  std::optional<std::pair<unsigned int, unsigned int>> result;
  for (const Segment& segment : segments_) {
    if (segment.current_len == 0) continue;
    const unsigned int end = segment.current_start + segment.current_len - 1;
    if (end < line_start || segment.current_start > line_end) continue;
    const unsigned int from = std::max(line_start, segment.current_start);
    const unsigned int to = std::min(line_end, end);
    const unsigned int mapped_start =
      segment.coarse ? segment.original_start
                     : segment.original_start + (from - segment.current_start);
    const unsigned int mapped_end =
      segment.coarse ? segment.original_end
                     : segment.original_start + (to - segment.current_start);
    if (result.has_value()) {
      result->first = std::min(result->first, mapped_start);
      result->second = std::max(result->second, mapped_end);
    } else {
      result = std::make_pair(mapped_start, mapped_end);
    }
  }
  return result.value_or(std::make_pair(line_start, line_end));
}

unsigned int line_count_of(const std::string& text) {
  return static_cast<unsigned int>(split_lines(text).size());
}

std::string_view line_ending_of(const std::string& source) {
  size_t crlf = 0;
  size_t lf = 0;
  size_t cr = 0;
  for (size_t i = 0; i < source.size(); ++i) {
    if (source[i] == '\r') {
      if (i + 1 < source.size() && source[i + 1] == '\n') {
        ++crlf;
        ++i;
      } else {
        ++cr;
      }
    } else if (source[i] == '\n') {
      ++lf;
    }
  }
  if (cr > lf && cr > crlf) return "\r";
  if (crlf > lf) return "\r\n";
  return "\n";
}

namespace {

void append_diff_file_headers(std::string& out, const std::string& path,
                              bool colored) {
  const std::string display =
    report::escape_controls(path.starts_with('/') ? path.substr(1) : path);
  out += colored ? "\x1b[31m--- a/" + display + "\x1b[0m\n"
                 : "--- a/" + display + "\n";
  out += colored ? "\x1b[32m+++ b/" + display + "\x1b[0m\n"
                 : "+++ b/" + display + "\n";
}

unsigned int pre_context_start(unsigned int emitted_to,
                               unsigned int old_start) {
  unsigned int pre_start = emitted_to + 1;
  if (old_start > 1) pre_start = std::max(pre_start, old_start - 1);
  return std::min(pre_start, old_start);
}

unsigned int post_context_count(const std::vector<LineEditInfo>& edits,
                                size_t index, unsigned int old_after,
                                unsigned int old_lines) {
  unsigned int post_last = std::min(old_after, old_lines);
  if (index + 1 < edits.size()) {
    const unsigned int next_start = edits[index + 1].line_start;
    if (next_start > 0) post_last = std::min(post_last, next_start - 1);
  }
  return post_last >= old_after ? (post_last + 1 - old_after) : 0;
}

std::string format_hunk_header(unsigned int old_hunk_start,
                               unsigned int old_count, long long new_hunk_start,
                               unsigned int new_count, const std::string& label,
                               bool colored) {
  std::string header = "@@ -" + std::to_string(old_hunk_start) + "," +
                       std::to_string(old_count) + " +" +
                       std::to_string(new_hunk_start) + "," +
                       std::to_string(new_count) + " @@";
  if (!label.empty()) header += " " + report::escape_controls(label);
  if (colored) return "\x1b[36m" + header + "\x1b[0m\n";
  return header + "\n";
}

std::string format_diff_row(std::optional<unsigned int> old_no,
                            std::optional<unsigned int> new_no, char marker,
                            const std::string& code, unsigned int width,
                            bool colored) {
  std::string old_text =
    old_no.has_value() ? std::to_string(*old_no) : std::string();
  std::string new_text =
    new_no.has_value() ? std::to_string(*new_no) : std::string();
  if (old_text.size() < width) old_text.insert(0, width - old_text.size(), ' ');
  if (new_text.size() < width) new_text.insert(0, width - new_text.size(), ' ');
  std::string code_text = report::escape_controls(code);
  if (colored) {
    if (marker == '-') {
      code_text.insert(0, "\x1b[31m");
      code_text += "\x1b[0m";
    }
    if (marker == '+') {
      code_text.insert(0, "\x1b[32m");
      code_text += "\x1b[0m";
    }
  }
  std::string row;
  row += old_text;
  row.push_back(' ');
  row += new_text;
  row.push_back(' ');
  row.push_back(marker);
  row += code_text;
  row.push_back('\n');
  return row;
}

void append_context_rows(std::string& out,
                         const std::vector<std::string>& old_lines_vec,
                         unsigned int from_line, unsigned int to_line,
                         long long delta, unsigned int width, bool colored) {
  for (unsigned int line = from_line; line < to_line; ++line) {
    const long long new_no = static_cast<long long>(line) + delta;
    out += format_diff_row(
      line, static_cast<unsigned int>(new_no), ' ',
      line <= old_lines_vec.size() ? old_lines_vec[line - 1] : "", width,
      colored);
  }
}

void append_removed_rows(std::string& out,
                         const std::vector<std::string>& old_lines_vec,
                         unsigned int old_start, unsigned int old_after,
                         unsigned int width, bool colored) {
  for (unsigned int line = old_start; line < old_after; ++line)
    out += format_diff_row(
      line, std::nullopt, '-',
      line <= old_lines_vec.size() ? old_lines_vec[line - 1] : "", width,
      colored);
}

void append_added_rows(std::string& out,
                       const std::vector<std::string>& new_lines_vec,
                       long long new_start, unsigned int added_count,
                       unsigned int width, bool colored) {
  for (unsigned int offset = 0; offset < added_count; ++offset) {
    const long long line = new_start + offset;
    out += format_diff_row(
      std::nullopt, static_cast<unsigned int>(line), '+',
      line >= 1 && static_cast<size_t>(line) <= new_lines_vec.size()
        ? new_lines_vec[static_cast<size_t>(line - 1)]
        : "",
      width, colored);
  }
}

}  // namespace

std::string format_fix_diff(const std::string& path, const std::string& source,
                            const FixReport& report, bool colored) {
  if (report.applied.empty()) return {};
  const auto old_lines_vec = split_lines(source);
  const auto new_lines_vec = split_lines(report.patched);
  const auto old_lines = static_cast<unsigned int>(old_lines_vec.size());
  const auto new_lines = static_cast<unsigned int>(new_lines_vec.size());
  const auto edits = line_edits(report);
  const unsigned int width = static_cast<unsigned int>(
    std::to_string(std::max(old_lines, new_lines)).size());

  std::string out;
  append_diff_file_headers(out, path, colored);

  long long delta = 0;
  unsigned int emitted_to = 0;
  for (size_t index = 0; index < edits.size(); ++index) {
    const auto& edit = edits[index];
    const unsigned int old_start = edit.line_start;
    const unsigned int removed_count = edit.removed;
    const unsigned int old_after = old_start + removed_count;
    const unsigned int added_count = edit.added;

    const unsigned int pre_start = pre_context_start(emitted_to, old_start);
    const unsigned int pre_count = old_start - pre_start;
    const unsigned int post_count =
      post_context_count(edits, index, old_after, old_lines);

    const unsigned int old_hunk_start = old_start - pre_count;
    const long long new_hunk_start =
      static_cast<long long>(old_hunk_start) + delta;
    const unsigned int old_count = pre_count + removed_count + post_count;
    const unsigned int new_count = pre_count + added_count + post_count;
    const std::string label = edit.fix != nullptr
                                ? edit.fix->rule_id + " " + edit.fix->title
                                : std::string();
    out += format_hunk_header(old_hunk_start, old_count, new_hunk_start,
                              new_count, label, colored);

    append_context_rows(out, old_lines_vec, pre_start, old_start, delta, width,
                        colored);
    append_removed_rows(out, old_lines_vec, old_start, old_after, width,
                        colored);
    const long long new_start = static_cast<long long>(old_start) + delta;
    append_added_rows(out, new_lines_vec, new_start, added_count, width,
                      colored);
    const long long delta_after = delta + static_cast<long long>(added_count) -
                                  static_cast<long long>(removed_count);
    append_context_rows(out, old_lines_vec, old_after, old_after + post_count,
                        delta_after, width, colored);
    delta = delta_after;
    emitted_to = old_after - 1 + post_count;
  }
  if (!out.empty() && out.back() == '\n') out.pop_back();
  return out;
}

std::string format_fix_summary(const std::string& path, const FixReport& report,
                               bool colored, const LineMap& map) {
  std::vector<std::string> lines;
  for (const auto& applied : report.applied) {
    const auto span = map.original_span(applied.line_start, applied.line_end);
    const std::string qualifier = applied.reduction_is_measured ? "" : "~";
    lines.push_back(
      colored
        ? "\x1b[32m\x1b[1mFixed\x1b[0m " + applied.rule_id + " at " +
            report::escape_controls(path) + ":" + std::to_string(span.first) +
            "-" + std::to_string(span.second) + " (-" + qualifier +
            std::to_string(applied.reduction) + " complexity)"
        : "Fixed " + applied.rule_id + " at " + report::escape_controls(path) +
            ":" + std::to_string(span.first) + "-" +
            std::to_string(span.second) + " (-" + qualifier +
            std::to_string(applied.reduction) + " complexity)");
  }
  for (const auto& skipped : report.skipped) {
    const auto span = map.original_span(skipped.line_start, skipped.line_end);
    const std::string reason = skip_reason_text(skipped.reason);
    lines.push_back(
      colored
        ? "\x1b[33m\x1b[1mSkipped\x1b[0m " + skipped.rule_id + " at " +
            report::escape_controls(path) + ":" + std::to_string(span.first) +
            "-" + std::to_string(span.second) + " (" + reason + ")"
        : "Skipped " + skipped.rule_id + " at " +
            report::escape_controls(path) + ":" + std::to_string(span.first) +
            "-" + std::to_string(span.second) + " (" + reason + ")");
  }
  std::string out;
  for (size_t i = 0; i < lines.size(); ++i) {
    if (i > 0) out.push_back('\n');
    out += lines[i];
  }
  return out;
}

std::string fix_pass_label(unsigned int pass, bool colored) {
  const std::string label = "pass " + std::to_string(pass) + ":";
  return colored ? "\x1b[2m" + label + "\x1b[0m" : label;
}

std::string_view no_fixes_output() { return "No fixes to apply."; }

namespace {

namespace fs = std::filesystem;

bool path_within_root(const fs::path& path, const fs::path& root,
                      std::string& error) {
  std::error_code ec;
  const fs::path canonical_root = fs::canonical(root, ec);
  if (ec) {
    error = "cannot resolve the invocation directory";
    return false;
  }
  ec.clear();
  const fs::path canonical_path = fs::canonical(path, ec);
  if (ec) {
    error = "cannot resolve path";
    return false;
  }
  const fs::path relative = canonical_path.lexically_relative(canonical_root);
  if (relative.empty() || relative.is_absolute()) {
    error = "is outside the directory cognity runs from";
    return false;
  }
  const auto first = relative.begin();
  if (first != relative.end() && *first == "..") {
    error = "is outside the directory cognity runs from";
    return false;
  }
  return true;
}

bool is_regular_not_symlink(const fs::path& path, std::string& error) {
  std::error_code ec;
  const fs::file_status status = fs::symlink_status(path, ec);
  if (ec || !fs::exists(status)) {
    error = "cannot be read";
    return false;
  }
  if (!fs::is_regular_file(status)) {
    error =
      "is a symlink or not a regular file, and --fix rewrites only "
      "regular files";
    return false;
  }
  return true;
}

bool read_target(const std::string& path_text, const std::string& root_text,
                 std::string& content, std::string& error) {
  const fs::path path(path_text);
  if (!is_regular_not_symlink(path, error)) return false;
  if (!path_within_root(path, fs::path(root_text), error)) return false;
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) {
    error = "cannot be opened";
    return false;
  }
  std::error_code ec;
  const auto size = fs::file_size(path, ec);
  if (!ec && size <= static_cast<std::uintmax_t>(std::string().max_size()))
    content.reserve(static_cast<size_t>(size));
  content.assign(std::istreambuf_iterator<char>(in),
                 std::istreambuf_iterator<char>());
  if (in.bad()) {
    error = "cannot be read";
    return false;
  }
  return true;
}

void remove_temp_file(const fs::path& temp) {
  std::error_code remove_ec;
  fs::remove(temp, remove_ec);
}

bool write_temp_file(const fs::path& temp, const std::string& patched,
                     std::string& error) {
  std::ofstream out(temp, std::ios::binary | std::ios::trunc);
  if (!out.is_open()) {
    error = "cannot be written";
    return false;
  }
  out.write(patched.data(), static_cast<std::streamsize>(patched.size()));
  out.close();
  if (!out.good()) {
    remove_temp_file(temp);
    error = "cannot be written";
    return false;
  }
  return true;
}

bool set_temp_permissions(const fs::path& temp, bool had_permissions,
                          fs::perms kept, std::string& error) {
  if (!had_permissions) return true;
  std::error_code perm_ec;
  fs::permissions(temp, kept, fs::perm_options::replace, perm_ec);
  if (perm_ec) {
    remove_temp_file(temp);
    error = "cannot preserve file permissions";
    return false;
  }
  return true;
}

std::optional<fs::path> create_temp_file(const fs::path& parent,
                                         const std::string& name,
                                         unsigned long long stamp,
                                         const std::string& patched,
                                         bool had_permissions, fs::perms kept,
                                         std::string& error) {
  for (int attempt = 0; attempt < 16; ++attempt) {
    const std::string temp_name =
      "." + name + "." + std::to_string(stamp + attempt) + ".tmp";
    fs::path temp = parent / temp_name;
    std::error_code exists_ec;
    if (fs::exists(fs::symlink_status(temp, exists_ec))) continue;
    if (!write_temp_file(temp, patched, error)) return std::nullopt;
    if (!set_temp_permissions(temp, had_permissions, kept, error))
      return std::nullopt;
    return temp;
  }
  error = "cannot create a temporary file";
  return std::nullopt;
}

}  // namespace

bool read_fix_target_file(const std::string& path, const std::string& root,
                          std::string& content, std::string& error) {
  error.clear();
  content.clear();
  return read_target(path, root, content, error);
}

bool write_fix_target_file(const std::string& path_text,
                           const std::string& root_text,
                           const std::string& original,
                           const std::string& patched, std::string& error) {
  error.clear();
  std::string current;
  if (!read_target(path_text, root_text, current, error)) return false;
  if (current != original) {
    error = "the file changed on disk since cognity read it";
    return false;
  }
  const fs::path path(path_text);
  fs::path parent = path.parent_path();
  if (parent.empty()) parent = ".";
  const std::string name = path.filename().string();
  std::error_code ec;
  const fs::file_status previous = fs::status(path, ec);
  const bool had_permissions = !ec && fs::is_regular_file(previous);
  const fs::perms permissions = previous.permissions();
  const fs::perms kept =
    permissions &
    (fs::perms::owner_all | fs::perms::group_all | fs::perms::others_all);

  auto stamp = static_cast<unsigned long long>(
    std::chrono::steady_clock::now().time_since_epoch().count());
  const auto temp = create_temp_file(parent, name, stamp, patched,
                                     had_permissions, kept, error);
  if (!temp.has_value()) return false;
  std::error_code rename_ec;
  fs::rename(*temp, path, rename_ec);
  if (rename_ec) {
    remove_temp_file(*temp);
    error = "cannot replace file";
    return false;
  }
  return true;
}
