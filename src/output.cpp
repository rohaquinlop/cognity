#include <cstdio>
#include <cstdlib>
#include <ostream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>
#define ISATTY _isatty
#define FILENO _fileno
#else
#include <unistd.h>
#define ISATTY isatty
#define FILENO fileno
#endif

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <ranges>
#include <utility>

#include "../include/output.h"

namespace term {

static inline bool env_no_color() {
  const char* v = std::getenv("NO_COLOR");
  return v != nullptr;  // https://no-color.org/
}

#ifdef _WIN32
bool try_enable_vt_mode(DWORD handle_id) {
  HANDLE h = GetStdHandle(handle_id);
  if (h == INVALID_HANDLE_VALUE || h == NULL) return false;
  DWORD mode = 0;
  if (!GetConsoleMode(h, &mode)) return false;
  if (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) return true;
  DWORD new_mode = mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING;
  return SetConsoleMode(h, new_mode) != 0;
}
#endif

static inline void enable_win_vt_if_possible(ColorConfig& cfg, bool for_stdout,
                                             bool for_stderr) {
#ifdef _WIN32
  if (for_stdout)
    cfg.ansi_enabled_stdout = try_enable_vt_mode(STD_OUTPUT_HANDLE);
  if (for_stderr)
    cfg.ansi_enabled_stderr = try_enable_vt_mode(STD_ERROR_HANDLE);
#else
  (void)cfg;
  (void)for_stdout;
  (void)for_stderr;
#endif
}

static inline bool stream_supports_color(std::ostream& os, bool is_stderr,
                                         const ColorConfig& cfg) {
  (void)os;
  (void)cfg;
  if (env_no_color()) return false;
  FILE* f = is_stderr ? stderr : stdout;
  if (!ISATTY(FILENO(f))) return false;
#ifdef _WIN32
  return is_stderr ? cfg.ansi_enabled_stderr : cfg.ansi_enabled_stdout;
#else
  return true;
#endif
}

const char* code(Style s) {
  switch (s) {
    case Style::reset:
      return "\x1b[0m";
    case Style::bold:
      return "\x1b[1m";
    case Style::dim:
      return "\x1b[2m";
    case Style::red:
      return "\x1b[31m";
    case Style::green:
      return "\x1b[32m";
    case Style::yellow:
      return "\x1b[33m";
    case Style::blue:
      return "\x1b[34m";
    case Style::magenta:
      return "\x1b[35m";
    case Style::cyan:
      return "\x1b[36m";
  }
  return "";
}

void Painter::init(bool json_mode, bool csv_mode, ColorMode color, bool plain) {
  if (json_mode || csv_mode || plain || color == ColorMode::No) {
    out_enabled = false;
    err_enabled = false;
    return;
  }
  enable_win_vt_if_possible(cfg, true, true);
  if (color == ColorMode::Yes) {
    out_enabled = true;
    err_enabled = true;
    return;
  }
  out_enabled = stream_supports_color(std::cout, false, cfg);
  err_enabled = stream_supports_color(std::cerr, true, cfg);
}

}  // namespace term

namespace report {

bool any_exceeds(const std::vector<Row>& rows, int max_complexity_allowed,
                 bool ignore_complexity) {
  if (ignore_complexity) return false;
  for (const auto& r : rows) {
    if (r.passing.has_value()
          ? !*r.passing
          : std::cmp_greater(r.fn.complexity, max_complexity_allowed))
      return true;
  }
  return false;
}

static std::string lower_ascii(std::string value) {
  for (char& c : value)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return value;
}

static void sort_display_rows(std::vector<Row>& rows, SortType sort) {
  auto by_complexity = [](const Row& a, const Row& b) {
    return a.fn.complexity < b.fn.complexity;
  };
  switch (sort) {
    case NAME:
      std::ranges::stable_sort(rows, [](const Row& a, const Row& b) {
        return lower_ascii(a.fn.name) < lower_ascii(b.fn.name);
      });
      break;
    case ASC:
      std::ranges::stable_sort(rows, by_complexity);
      break;
    case DESC:
      std::ranges::stable_sort(rows, by_complexity);
      std::ranges::reverse(rows);
      break;
  }
}

static void sort_csv_rows(std::vector<Row>& rows, SortType sort) {
  auto by_complexity = [](const Row& a, const Row& b) {
    return a.fn.complexity < b.fn.complexity;
  };
  switch (sort) {
    case NAME:
      std::ranges::stable_sort(rows, [](const Row& a, const Row& b) {
        if (a.file != b.file) return a.file < b.file;
        return file_name_for(a.file) < file_name_for(b.file);
      });
      break;
    case ASC:
      std::ranges::stable_sort(rows, by_complexity);
      break;
    case DESC:
      std::ranges::stable_sort(rows, by_complexity);
      std::ranges::reverse(rows);
      break;
  }
}

void sort_functions_stored(std::vector<FunctionComplexity>& functions) {
  std::ranges::stable_sort(
    functions, [](const FunctionComplexity& a, const FunctionComplexity& b) {
      if (a.complexity != b.complexity) return a.complexity < b.complexity;
      return a.name < b.name;
    });
}

static void filter_rows(std::vector<Row>& rows, int max_complexity_allowed,
                        bool ignore_complexity, DetailType detail, bool failed,
                        bool use_passing = false) {
  if (failed) {
    auto tail = std::ranges::remove_if(rows, [&](const Row& r) {
      if (use_passing && r.passing.has_value()) return *r.passing;
      return std::cmp_less_equal(r.fn.complexity, max_complexity_allowed);
    });
    rows.erase(tail.begin(), tail.end());
    return;
  }
  if (detail == LOW && !ignore_complexity) {
    auto tail = std::ranges::remove_if(rows, [&](const Row& r) {
      return std::cmp_less_equal(r.fn.complexity, max_complexity_allowed);
    });
    rows.erase(tail.begin(), tail.end());
  }
}

std::string render_json(std::vector<Row> rows, SortType /*sort*/,
                        int max_complexity_allowed, bool ignore_complexity,
                        DetailType detail, bool failed, bool include_plans) {
  filter_rows(rows, max_complexity_allowed, ignore_complexity, detail, failed);
  return serialize_json(rows, include_plans);
}

std::string render_csv(std::vector<Row> rows, SortType sort,
                       int max_complexity_allowed, bool ignore_complexity,
                       DetailType detail, bool failed) {
  filter_rows(rows, max_complexity_allowed, ignore_complexity, detail, failed);
  sort_csv_rows(rows, sort);
  return serialize_csv(rows);
}

void print_json(std::vector<Row> rows, SortType sort,
                int max_complexity_allowed, bool ignore_complexity,
                DetailType detail) {
  std::cout << render_json(std::move(rows), sort, max_complexity_allowed,
                           ignore_complexity, detail, false);
}

void print_csv(std::vector<Row> rows, SortType sort, int max_complexity_allowed,
               bool ignore_complexity, DetailType detail) {
  std::cout << render_csv(std::move(rows), sort, max_complexity_allowed,
                          ignore_complexity, detail, false);
}

namespace {

std::vector<std::string> read_source_lines(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) return {};
  std::string content((std::istreambuf_iterator<char>(in)),
                      std::istreambuf_iterator<char>());
  std::vector<std::string> lines;
  size_t pos = 0;
  while (pos < content.size()) {
    size_t end = pos;
    while (end < content.size() && content[end] != '\r' && content[end] != '\n')
      ++end;
    lines.push_back(content.substr(pos, end - pos));
    if (end >= content.size()) break;
    if (content[end] == '\r' && end + 1 < content.size() &&
        content[end + 1] == '\n')
      pos = end + 2;
    else
      pos = end + 1;
  }
  return lines;
}

std::string snippet_lines(const std::string& code, unsigned int start_line) {
  std::vector<std::string> lines;
  size_t pos = 0;
  while (pos < code.size()) {
    size_t end = pos;
    while (end < code.size() && code[end] != '\r' && code[end] != '\n') ++end;
    lines.push_back(code.substr(pos, end - pos));
    if (end >= code.size()) break;
    if (code[end] == '\r' && end + 1 < code.size() && code[end + 1] == '\n')
      pos = end + 2;
    else
      pos = end + 1;
  }
  std::string out;
  for (size_t i = 0; i < lines.size(); ++i) {
    if (i > 0) out.push_back('\n');
    out += "          " + std::string(12, ' ');
    const std::string number = std::to_string(start_line + i);
    if (number.size() < 4) out += std::string(4 - number.size(), ' ');
    out += number + " | " + escape_controls(lines[i]);
  }
  return out;
}

static size_t find_plan_byte_index(const std::string& source_line,
                                   unsigned int column_start) {
  size_t column = 1;
  for (size_t j = 0; j < source_line.size(); ++j) {
    const auto c = static_cast<unsigned char>(source_line[j]);
    if ((c & 0xC0u) != 0x80u) {
      if (column == column_start) return j;
      ++column;
    }
  }
  return source_line.size();
}

static std::string trimmed_source_tail(const std::string& source_line,
                                       size_t byte_index) {
  const std::string tail = source_line.substr(byte_index);
  size_t width = 0;
  while (width < tail.size() && (tail[width] == ' ' || tail[width] == '\t'))
    ++width;
  std::string trimmed = tail.substr(width);
  while (!trimmed.empty() &&
         std::isspace(static_cast<unsigned char>(trimmed.back())))
    trimmed.pop_back();
  return trimmed;
}

static void print_plan_source_excerpt(
  const RefactorPlan& plan, const std::vector<std::string>& source_lines) {
  if (plan.column_start == 0 || plan.line_start == 0 ||
      plan.line_start > source_lines.size())
    return;
  const std::string& source_line = source_lines[plan.line_start - 1];
  const size_t byte_index =
    find_plan_byte_index(source_line, plan.column_start);
  const std::string trimmed = trimmed_source_tail(source_line, byte_index);
  std::string gutter = "          ";
  std::string number = std::to_string(plan.line_start);
  if (number.size() < 5) gutter += std::string(5 - number.size(), ' ');
  gutter += number + " | ";
  std::string blank = "          " + std::string(5 + 1, ' ') + "| ";
  std::cout << "          " << blank << '\n';
  std::cout << "          " << gutter << escape_controls(source_line) << '\n';
  std::cout << "          " << blank << std::string(plan.column_start - 1, ' ')
            << std::string(trimmed.size(), '^') << '\n';
  std::cout << "          " << blank << '\n';
}

static void print_plan_details(const RefactorPlan& plan) {
  std::cout << "          Category: " << category_icon(plan.category) << ' '
            << rule_category_name(plan.category)
            << " | Applicability: " << applicability_icon(plan.applicability)
            << ' ' << applicability_name(plan.applicability) << '\n';
  std::cout << "          Lines " << plan.line_start << '-' << plan.line_end
            << " -> "
            << (plan.reduction_is_measured ? "Reduction: -"
                                           : "Estimated reduction: -~")
            << plan.estimated_reduction << " complexity ("
            << plan.current_complexity << " -> "
            << plan.estimated_complexity_after << ")\n";
  if (!plan.description.empty())
    std::cout << "\n          " << escape_controls(plan.description) << '\n';
  if (!plan.explanation.empty())
    std::cout << "\n          > " << escape_controls(plan.explanation) << '\n';
}

static std::string join_source_lines(
  const std::vector<std::string>& source_lines, const RefactorPlan& plan) {
  std::string original;
  for (unsigned int line = plan.line_start; line <= plan.line_end; ++line) {
    if (line > plan.line_start) original.push_back('\n');
    original += source_lines[line - 1];
  }
  return original;
}

static void print_suggestion_body(
  const RefactorPlan& plan, const CodeSuggestion& suggestion,
  const std::vector<std::string>& source_lines) {
  if (!suggestion.description.empty())
    std::cout << "          " << escape_controls(suggestion.description)
              << '\n';
  if (plan.line_start >= 1 && plan.line_end <= source_lines.size() &&
      plan.line_start <= plan.line_end) {
    const std::string original = join_source_lines(source_lines, plan);
    if (!original.empty()) {
      std::cout << "\n          Original:\n"
                << snippet_lines(original, plan.line_start) << '\n';
    }
  }
  for (const auto& insertion : suggestion.insertions) {
    std::cout << "\n          Insert before line " << insertion.before_line
              << ":\n"
              << snippet_lines(insertion.text, insertion.before_line) << '\n';
  }
  if (!suggestion.replacement.empty()) {
    std::cout << "\n          Replacement:\n"
              << snippet_lines(suggestion.replacement, plan.line_start) << '\n';
  }
}

static void print_plan_suggestion(
  const RefactorPlan& plan, const std::vector<std::string>& source_lines) {
  if (plan.suggestion.has_value()) {
    const auto& suggestion = *plan.suggestion;
    std::cout << "\n          Suggestion: "
              << applicability_icon(suggestion.applicability) << ' '
              << applicability_name(suggestion.applicability) << '\n';
    print_suggestion_body(plan, suggestion, source_lines);
  } else if (plan.help.has_value()) {
    std::cout << "\n          Help:\n          " << escape_controls(*plan.help)
              << '\n';
  }
}

static void print_plan_references(const RefactorPlan& plan) {
  if (plan.doc_url.empty() && plan.references.empty()) return;
  std::cout << "\n          References:\n";
  if (!plan.doc_url.empty())
    std::cout << "            " << escape_controls(plan.doc_url) << '\n';
  for (const auto& ref : plan.references)
    std::cout << "            " << escape_controls(ref) << '\n';
}

static void print_plan(const Row& row, const RefactorPlan& plan, size_t index,
                       const std::vector<std::string>& source_lines) {
  std::cout << "\n      [" << (index + 1) << "] "
            << escape_controls(plan.rule_id) << ' '
            << escape_controls(plan.title) << '\n';
  std::cout << "          --> " << escape_controls(row.file) << ':'
            << plan.line_start << ':' << plan.column_start << '\n';
  print_plan_source_excerpt(plan, source_lines);
  print_plan_details(plan);
  print_plan_suggestion(plan, source_lines);
  print_plan_references(plan);
}

void print_plan_block(const Row& row,
                      const std::vector<std::string>& source_lines) {
  const auto& plans = row.fn.refactor_plans;
  if (plans.empty()) return;
  std::cout << "\n      Refactor Suggestions:\n";
  if (plans.size() > 1) {
    std::cout << "      Each estimate is independent and assumes applying that "
                 "suggestion alone -- they don't sum.\n";
  }
  for (size_t i = 0; i < plans.size(); ++i)
    print_plan(row, plans[i], i, source_lines);
  if (row.fn.additional_refactor_plans > 0) {
    std::cout << "\n      ... and " << row.fn.additional_refactor_plans
              << (row.fn.additional_refactor_plans == 1 ? " more suggestion"
                                                        : " more suggestions")
              << '\n';
  }
}

static void regroup_by_file(std::vector<Row>& rows) {
  std::vector<std::string> order;
  std::map<std::string, std::vector<Row>> buckets;
  for (auto& row : rows) {
    auto [it, inserted] = buckets.try_emplace(row.file);
    if (inserted) order.push_back(row.file);
    it->second.push_back(std::move(row));
  }
  const std::size_t count = rows.size();
  rows.clear();
  rows.reserve(count);
  for (const auto& file : order) {
    auto& bucket = buckets.at(file);
    for (auto& row : bucket) rows.push_back(std::move(row));
  }
}

static void group_and_sort_rows(std::vector<Row>& rows, SortType sort,
                                int top) {
  const SortType display_sort = top > 0 ? DESC : sort;
  std::vector<std::vector<Row>> groups;
  for (auto& row : rows) {
    if (groups.empty() || groups.back().front().file != row.file)
      groups.emplace_back();
    groups.back().push_back(std::move(row));
  }
  rows.clear();
  for (auto& group : groups) {
    sort_display_rows(group, display_sort);
    for (auto& row : group) rows.push_back(std::move(row));
  }
  if (top > 0) {
    std::ranges::stable_sort(rows, [](const Row& a, const Row& b) {
      return a.fn.complexity > b.fn.complexity;
    });
    if (static_cast<size_t>(top) < rows.size())
      rows.resize(static_cast<size_t>(top));
  }
}

static void print_plain_plans(const Row& row) {
  for (const auto& plan : row.fn.refactor_plans) {
    const char* qualifier = plan.reduction_is_measured ? "" : "~";
    std::cout << "  " << escape_controls(plan.rule_id) << ' '
              << escape_controls(plan.title) << " (-" << qualifier
              << plan.estimated_reduction << ")\n";
  }
  if (row.fn.additional_refactor_plans > 0) {
    std::cout << "  ... and " << row.fn.additional_refactor_plans
              << (row.fn.additional_refactor_plans == 1
                    ? " more suggestion\n"
                    : " more suggestions\n");
  }
}

static void print_plain_rows(const std::vector<Row>& rows,
                             bool suggest_refactors) {
  for (const auto& r : rows) {
    std::cout << escape_controls(r.file) << ':' << row_line_start(r) << ' '
              << escape_controls(r.fn.name) << ' ' << r.fn.complexity << '\n';
    if (suggest_refactors) print_plain_plans(r);
  }
}

static constexpr int kRuleWidth = 79;

static void print_rule(const std::string& title) {
  const std::string glyph =
    console_glyph(console_uses_unicode(), kRuleDashUnicode, kRuleDashAscii);
  const int remaining =
    std::max(0, kRuleWidth - static_cast<int>(title.size()));
  const int left = remaining / 2;
  const int right = remaining - left;
  for (int i = 0; i < left; ++i) std::cout << glyph;
  std::cout << title;
  for (int i = 0; i < right; ++i) std::cout << glyph;
  std::cout << '\n';
}

static bool row_passes(const Row& r, int max_complexity_allowed) {
  if (r.passing.has_value()) return *r.passing;
  return !std::cmp_greater(r.fn.complexity, max_complexity_allowed);
}

static size_t utf8_truncate_at(const std::string& text, size_t limit) {
  size_t cut = std::min(limit, text.size());
  while (cut > 0 && cut < text.size() &&
         (static_cast<unsigned char>(text[cut]) & 0xC0u) == 0x80u)
    --cut;
  const size_t escape = text.rfind("\\u{", cut);
  if (escape != std::string::npos && text.find('}', escape) >= cut)
    cut = escape;
  return cut;
}

static std::string display_function_name(const Row& r, int max_fn_width) {
  std::string name = escape_controls(r.fn.name);
  if (max_fn_width <= 0 || !std::cmp_greater(name.size(), max_fn_width))
    return name;
  const size_t budget = max_fn_width > 3 ? static_cast<size_t>(max_fn_width - 3)
                                         : static_cast<size_t>(max_fn_width);
  std::string out = name.substr(0, utf8_truncate_at(name, budget));
  if (max_fn_width > 3) out += "...";
  return out;
}

static int score_width(const std::vector<Row>& rows) {
  int width = 1;
  for (const auto& r : rows)
    width =
      std::max(width, static_cast<int>(std::to_string(r.fn.complexity).size()));
  return width;
}

static void print_function_row(const Row& r, int max_fn_width, int score_w,
                               int max_complexity_allowed,
                               const term::Painter& painter) {
  const bool passed = row_passes(r, max_complexity_allowed);
  const bool allowed_over =
    std::cmp_greater(r.fn.complexity, max_complexity_allowed) &&
    r.passing.has_value() && *r.passing;
  const std::string score = std::to_string(r.fn.complexity);
  std::cout << "    " << display_function_name(r, max_fn_width) << ':'
            << row_line_start(r) << "  "
            << std::string(score_w - static_cast<int>(score.size()), ' ')
            << score << "  ";
  if (painter.out_enabled)
    std::cout << term::code(passed ? term::Style::green : term::Style::red);
  std::cout << (passed ? "PASSED" : "FAILED");
  if (painter.out_enabled) std::cout << term::code(term::Style::reset);
  if (allowed_over) {
    if (painter.out_enabled) std::cout << term::code(term::Style::yellow);
    std::cout << " (ALLOWED)";
    if (painter.out_enabled) std::cout << term::code(term::Style::reset);
  }
  if (!r.delta_note.empty()) std::cout << r.delta_note;
  std::cout << '\n';
}

static void print_file_rows(const std::vector<Row>& rows, int max_fn_width,
                            int score_w, int max_complexity_allowed,
                            bool suggest_refactors,
                            const term::Painter& painter) {
  std::string current_file;
  bool first = true;
  for (const auto& r : rows) {
    if (first || r.file != current_file) {
      if (!first) std::cout << '\n';
      current_file = r.file;
      first = false;
      std::cout << escape_controls(r.file) << '\n';
    }
    print_function_row(r, max_fn_width, score_w, max_complexity_allowed,
                       painter);
    if (suggest_refactors && !r.fn.refactor_plans.empty())
      print_plan_block(r, read_source_lines(r.file));
  }
}

struct SummaryCounts {
  size_t failed{0};
  size_t allowed_over{0};
};

static SummaryCounts count_summary(const std::vector<Row>& rows,
                                   int max_complexity_allowed) {
  SummaryCounts counts;
  for (const auto& r : rows) {
    const bool over = std::cmp_greater(r.fn.complexity, max_complexity_allowed);
    if (!row_passes(r, max_complexity_allowed))
      ++counts.failed;
    else if (over)
      ++counts.allowed_over;
  }
  return counts;
}

static void print_summary(const SummaryCounts& counts,
                          int max_complexity_allowed, bool ignore_complexity) {
  if (ignore_complexity) return;
  if (counts.failed == 0) {
    if (counts.allowed_over == 0) {
      std::cout << "All functions are within the allowed complexity.\n";
      return;
    }
    std::cout << "No functions fail the active gate.\n";
    return;
  }
  std::cout << counts.failed
            << (counts.failed == 1 ? " function exceeds" : " functions exceed")
            << " the allowed complexity of " << max_complexity_allowed << ".\n";
}

}  // namespace

void print_table(std::vector<Row> rows, SortType sort, int max_fn_width,
                 int max_complexity_allowed, bool ignore_complexity, bool quiet,
                 DetailType detail, bool failed, bool plain, int top,
                 ColorMode color, bool suggest_refactors) {
  // Quiet mode: suppress all output entirely
  if (quiet) return;

  const SummaryCounts counts = count_summary(rows, max_complexity_allowed);
  filter_rows(rows, max_complexity_allowed, ignore_complexity, detail, failed,
              true);
  group_and_sort_rows(rows, sort, top);

  if (plain) {
    print_plain_rows(rows, suggest_refactors);
    return;
  }

  term::Painter painter;
  painter.init(false, false, color, plain);
  if (top > 0) regroup_by_file(rows);
  print_rule(" cognity ");
  if (!rows.empty()) {
    print_file_rows(rows, max_fn_width, score_width(rows),
                    max_complexity_allowed, suggest_refactors, painter);
    std::cout << '\n';
  }
  print_summary(counts, max_complexity_allowed, ignore_complexity);
  print_rule(" Analysis completed ");
}

[[nodiscard]] std::string sha256_hex(const std::string& input) {
  static constexpr std::array<std::uint32_t, 64> k = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu,
    0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u,
    0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u,
    0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u,
    0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
    0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
    0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u,
    0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u, 0x1e376c08u,
    0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu,
    0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
  std::array<std::uint32_t, 8> h = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u,
                                    0xa54ff53au, 0x510e527fu, 0x9b05688cu,
                                    0x1f83d9abu, 0x5be0cd19u};
  std::vector<std::uint8_t> msg(input.begin(), input.end());
  const std::uint64_t bit_len = static_cast<std::uint64_t>(input.size()) * 8u;
  msg.push_back(0x80u);
  while (msg.size() % 64 != 56) msg.push_back(0u);
  for (int i = 7; i >= 0; --i)
    msg.push_back(static_cast<std::uint8_t>(
      (bit_len >> (static_cast<unsigned>(i) * 8u)) & 0xffu));
  auto rotr = [](std::uint32_t x, unsigned n) {
    return (x >> n) | (x << (32u - n));
  };
  for (size_t chunk = 0; chunk < msg.size(); chunk += 64) {
    std::array<std::uint32_t, 64> w{};
    for (size_t i = 0; i < 16; ++i) {
      w[i] = (static_cast<std::uint32_t>(msg[chunk + i * 4]) << 24u) |
             (static_cast<std::uint32_t>(msg[chunk + i * 4 + 1]) << 16u) |
             (static_cast<std::uint32_t>(msg[chunk + i * 4 + 2]) << 8u) |
             static_cast<std::uint32_t>(msg[chunk + i * 4 + 3]);
    }
    for (size_t i = 16; i < 64; ++i) {
      const std::uint32_t s0 =
        rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3u);
      const std::uint32_t s1 =
        rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10u);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    std::uint32_t a = h[0];
    std::uint32_t b = h[1];
    std::uint32_t c = h[2];
    std::uint32_t d = h[3];
    std::uint32_t e = h[4];
    std::uint32_t f = h[5];
    std::uint32_t g = h[6];
    std::uint32_t hh = h[7];
    for (size_t i = 0; i < 64; ++i) {
      const std::uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
      const std::uint32_t ch = (e & f) ^ ((~e) & g);
      const std::uint32_t t1 = hh + s1 + ch + k[i] + w[i];
      const std::uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
      const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      const std::uint32_t t2 = s0 + maj;
      hh = g;
      g = f;
      f = e;
      e = d + t1;
      d = c;
      c = b;
      b = a;
      a = t1 + t2;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
    h[5] += f;
    h[6] += g;
    h[7] += hh;
  }
  static constexpr std::string_view kHex = "0123456789abcdef";
  std::string out;
  out.reserve(64);
  for (std::uint32_t word : h) {
    for (int shift = 28; shift >= 0; shift -= 4)
      out.push_back(kHex[static_cast<size_t>(
        (word >> static_cast<unsigned>(shift)) & 0xfu)]);
  }
  return out;
}
[[nodiscard]] std::string normalize_gitlab_path(const std::string& path) {
  std::string out = path;
  for (char& c : out)
    if (c == '\\') c = '/';
  while (out.starts_with("./")) out.erase(0, 2);
  return out;
}
[[nodiscard]] std::size_t function_rank_in_file(const std::vector<Row>& rows,
                                                const Row& target) {
  std::size_t rank = 0;
  for (const auto& row : rows) {
    if (row.file != target.file || row.fn.name != target.fn.name) continue;
    if (row_line_start(row) < row_line_start(target)) ++rank;
  }
  return rank;
}
[[nodiscard]] std::string uri_reference(const std::string& path) {
  static constexpr std::string_view kHex = "0123456789ABCDEF";
  std::string out;
  out.reserve(path.size());
  for (char raw : path) {
    if (raw == '\\') raw = '/';
    const auto byte = static_cast<unsigned char>(raw);
    const bool unreserved =
      (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
      (byte >= '0' && byte <= '9') || byte == '-' || byte == '.' ||
      byte == '_' || byte == '~' || byte == '/';
    if (unreserved) {
      out.push_back(static_cast<char>(byte));
    } else {
      out.push_back('%');
      out.push_back(kHex[(static_cast<unsigned>(byte) >> 4u) & 0xfu]);
      out.push_back(kHex[static_cast<unsigned>(byte) & 0xfu]);
    }
  }
  return out;
}
[[nodiscard]] std::string serialize_gitlab(const std::vector<Row>& rows,
                                           int max_complexity_allowed,
                                           const DiffBaseline* baseline,
                                           bool compat_complexipy) {
  std::string out = "[";
  bool first = true;
  for (const auto& row : rows) {
    if (std::cmp_less_equal(row.fn.complexity, max_complexity_allowed))
      continue;
    if (!first) out.push_back(',');
    first = false;
    const std::string path = normalize_gitlab_path(row.file);
    const std::string fingerprint = sha256_hex(
      std::string(compatibility::kRuleId) + ":" + path + ":" + row.fn.name +
      ":" + std::to_string(function_rank_in_file(rows, row)) + ":0");
    out += "\n  {\n";
    out += R"(    "check_name": ")";
    out += compatibility::check_name(compat_complexipy);
    out += "\",\n";
    out += "    \"description\": ";
    append_json_string(
      out, "Function '" + row.fn.name + "' has cognitive complexity " +
             std::to_string(row.fn.complexity) +
             " (max allowed: " + std::to_string(max_complexity_allowed) + ").");
    out += ",\n    \"fingerprint\": ";
    append_json_string(out, fingerprint);
    out += ",\n    \"location\": {\n      \"lines\": {\n        \"begin\": " +
           std::to_string(row_line_start(row)) + "\n      },\n      \"path\": ";
    append_json_string(out, path);
    out += "\n    },\n    \"severity\": \"";
    const std::string key =
      row.identity_key.empty() ? row.fn.name : row.identity_key;
    const auto fails =
      baseline == nullptr ? std::nullopt : baseline->fails(row.file, key);
    out += !fails.has_value() ? "minor" : (*fails ? "major" : "info");
    out += "\"\n  }";
  }
  if (first) return "[]\n";
  out += "\n]\n";
  return out;
}
namespace {

std::string sarif_result_json(const std::vector<Row>& rows, const Row& row,
                              int max_complexity_allowed,
                              const DiffBaseline* baseline,
                              bool compat_complexipy) {
  std::string results;
  const std::string key =
    row.identity_key.empty() ? row.fn.name : row.identity_key;
  const auto fails =
    baseline == nullptr ? std::nullopt : baseline->fails(row.file, key);
  const std::string level =
    !fails.has_value() ? "warning" : (*fails ? "error" : "note");
  const std::string fingerprint = sha256_hex(
    std::string(compatibility::kRuleId) + ":" + row.file + ":" + row.fn.name +
    ":" + std::to_string(function_rank_in_file(rows, row)) + ":0");
  results += "\n        {\n";
  results += R"(          "level": ")";
  results += level;
  results.push_back('"');
  results += ",\n";
  results += "          \"locations\": [\n            {\n";
  results += "              \"logicalLocations\": [\n                {\n";
  results += "                  \"kind\": \"function\",\n";
  results += "                  \"name\": ";
  append_json_string(results, row.fn.name);
  results += "\n                }\n              ],\n";
  results += "              \"physicalLocation\": {\n";
  results += "                \"artifactLocation\": {\n";
  results += "                  \"uri\": ";
  append_json_string(results, uri_reference(row.file));
  results += ",\n                  \"uriBaseId\": \"%SRCROOT%\"\n";
  results += "                },\n";
  results += "                \"region\": {\n";
  results +=
    "                  \"endLine\": " + std::to_string(row_line_end(row)) +
    ",\n";
  results +=
    "                  \"startLine\": " + std::to_string(row_line_start(row)) +
    "\n";
  results +=
    "                }\n              }\n            }\n          ],\n";
  results += "          \"message\": {\n            \"text\": ";
  append_json_string(
    results, "Function '" + row.fn.name + "' has a cognitive complexity of " +
               std::to_string(row.fn.complexity) +
               ", which exceeds the maximum allowed complexity of " +
               std::to_string(max_complexity_allowed) + ".");
  results += "\n          },\n";
  results += "          \"partialFingerprints\": {\n";
  results += "            \"";
  results += compatibility::finding_hash_key(compat_complexipy);
  results += "\": ";
  append_json_string(results, fingerprint);
  results += "\n          },\n";
  results += R"(          "ruleId": ")";
  results += compatibility::kRuleId;
  results.push_back('"');
  if (baseline != nullptr) {
    results += R"(,
          "baselineState": ")";
    results += baseline->state(row.file, key, row.fn.complexity);
    results.push_back('"');
  }
  results += "\n        }";
  return results;
}

}  // namespace

[[nodiscard]] std::string serialize_sarif(const std::vector<Row>& rows,
                                          int max_complexity_allowed,
                                          const DiffBaseline* baseline,
                                          bool compat_complexipy) {
  std::string results;
  bool first = true;
  for (const auto& row : rows) {
    if (std::cmp_less_equal(row.fn.complexity, max_complexity_allowed))
      continue;
    if (!first) results.push_back(',');
    first = false;
    results += sarif_result_json(rows, row, max_complexity_allowed, baseline,
                                 compat_complexipy);
  }
  std::string out = "{\n";
  out +=
    "  \"$schema\": \"https://docs.oasis-open.org/sarif/sarif/v2.1.0/"
    "errata01/os/schemas/sarif-schema-2.1.0.json\",\n";
  out += "  \"runs\": [\n    {\n";
  if (first) {
    out += "      \"results\": [],\n";
  } else {
    out += "      \"results\": [" + results + "\n      ],\n";
  }
  out += "      \"tool\": {\n        \"driver\": {\n";
  out += R"(          "informationUri": ")";
  out += compatibility::driver_uri(compat_complexipy);
  out += "\",\n";
  out += R"(          "name": ")";
  out += compatibility::driver_name(compat_complexipy);
  out += "\",\n";
  out += "          \"rules\": [\n            {\n";
  out += R"(              "helpUri": ")";
  out += compatibility::help_uri(compat_complexipy);
  out += "\",\n";
  out += R"(              "id": ")";
  out += compatibility::kRuleId;
  out += "\",\n";
  out += R"(              "name": ")";
  out += compatibility::kRuleName;
  out += "\",\n";
  out += "              \"properties\": {\n                \"tags\": [\n";
  out += "                  \"maintainability\",\n";
  out +=
    "                  \"readability\"\n                ]\n              },\n";
  out +=
    "              \"shortDescription\": {\n                \"text\": "
    "\"Cognitive complexity exceeds threshold\"\n              }\n";
  out += "            }\n          ],\n";
  out += R"(          "version": ")";
  out += compatibility::driver_version(compat_complexipy);
  out += "\"\n        }\n      }\n    }\n  ],\n";
  out += "  \"version\": \"2.1.0\"\n}\n";
  return out;
}
[[nodiscard]] std::string_view default_output_filename(OutputFormat format,
                                                       bool compat_complexipy) {
  switch (format) {
    case OutputFormat::Csv:
      return compat_complexipy ? compatibility::kResultsCsv
                               : compatibility::kCognityResultsCsv;
    case OutputFormat::Json:
      return compat_complexipy ? compatibility::kResultsJson
                               : compatibility::kCognityResultsJson;
    case OutputFormat::Gitlab:
      return compat_complexipy ? compatibility::kResultsGitlab
                               : compatibility::kCognityResultsGitlab;
    case OutputFormat::Sarif:
      return compat_complexipy ? compatibility::kResultsSarif
                               : compatibility::kCognityResultsSarif;
  }
  return compat_complexipy ? compatibility::kResultsJson
                           : compatibility::kCognityResultsJson;
}

}  // namespace report
