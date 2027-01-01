#ifndef COGNITY_OUTPUT_H
#define COGNITY_OUTPUT_H

#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "./cli_arguments.h"
#include "./cognitive_complexity.h"
#include "./compatibility.h"

namespace term {

enum class Style { reset, bold, dim, red, green, yellow, blue, magenta, cyan };

struct ColorConfig {
  bool ansi_enabled_stdout = false;
  bool ansi_enabled_stderr = false;
};

const char* code(Style s);

struct Painter {
  ColorConfig cfg;
  bool out_enabled = false;
  bool err_enabled = false;

  void init(bool json_mode, bool csv_mode, ColorMode color = ColorMode::Auto,
            bool plain = false);

  template <typename T>
  void print(std::ostream& os, Style style, const T& text,
             bool is_err = false) {
    bool enabled = is_err ? err_enabled : out_enabled;
    if (enabled) {
      os << code(style) << text << code(Style::reset);
    } else {
      os << text;
    }
  }
};

}  // namespace term

namespace report {

inline constexpr unsigned int kUtf8ConsoleCodePage = 65001U;

[[nodiscard]] bool console_uses_unicode();
template <typename CodePageFn>
[[nodiscard]] inline bool console_uses_unicode_via(bool is_tty,
                                                   CodePageFn code_page) {
  return !is_tty || code_page() == kUtf8ConsoleCodePage;
}
[[nodiscard]] bool console_uses_unicode(bool is_tty, unsigned int code_page);

inline constexpr std::string_view kDiffArrowUnicode = "\xE2\x86\x92";
inline constexpr std::string_view kDiffArrowAscii = "->";
inline constexpr std::string_view kDeltaUnicode = "\xCE\x94";
inline constexpr std::string_view kDeltaAscii = "delta";
inline constexpr std::string_view kRuleDashUnicode = "\xE2\x94\x80";
inline constexpr std::string_view kRuleDashAscii = "-";

[[nodiscard]] std::string console_glyph(bool use_unicode,
                                        std::string_view unicode,
                                        std::string_view ascii);
[[nodiscard]] std::string diff_arrow(bool use_unicode);
[[nodiscard]] std::string delta_glyph(bool use_unicode);

[[nodiscard]] std::string escape_controls(const std::string& text);

struct Row {
  std::string file;
  FunctionComplexity fn;
  unsigned int line_end = 0;
  std::optional<bool> passing;
  std::string delta_note;
  std::string identity_key;
};

struct DiffBaseline {
  std::map<std::pair<std::string, std::string>, std::optional<unsigned int>>
    complexities;
  std::optional<std::set<std::pair<std::string, std::string>>> failing;

  [[nodiscard]] std::string_view state(std::string_view path,
                                       std::string_view key,
                                       unsigned int complexity) const {
    const auto it = complexities.find({std::string(path), std::string(key)});
    if (it == complexities.end()) return "unchanged";
    if (!it->second.has_value()) return "new";
    return *it->second != complexity ? "updated" : "unchanged";
  }

  [[nodiscard]] std::optional<bool> fails(std::string_view path,
                                          std::string_view key) const {
    if (!failing.has_value()) return std::nullopt;
    return failing->contains({std::string(path), std::string(key)});
  }
};

[[nodiscard]] unsigned int row_line_start(const Row& row);

[[nodiscard]] unsigned int row_line_end(const Row& row);

void append_json_escaped(std::string& out, const std::string& text);

[[nodiscard]] std::string json_escape(const std::string& text);

void append_json_string(std::string& out, const std::string& text);

[[nodiscard]] std::string file_name_for(const std::string& file);

[[nodiscard]] std::string csv_neutralize(const std::string& cell);

[[nodiscard]] std::string csv_escape_field(const std::string& cell);

void append_plan_json(std::string& out, const RefactorPlan& plan);

[[nodiscard]] std::string serialize_json(const std::vector<Row>& rows,
                                         bool include_plans = false);

[[nodiscard]] std::string serialize_csv(const std::vector<Row>& rows);

[[nodiscard]] std::string sha256_hex(const std::string& input);

[[nodiscard]] std::string normalize_gitlab_path(const std::string& path);

[[nodiscard]] std::size_t function_rank_in_file(const std::vector<Row>& rows,
                                                const Row& target);

[[nodiscard]] std::string uri_reference(const std::string& path);

[[nodiscard]] std::string serialize_gitlab(
  const std::vector<Row>& rows, int max_complexity_allowed,
  const DiffBaseline* baseline = nullptr, bool compat_complexipy = false);

[[nodiscard]] std::string serialize_sarif(
  const std::vector<Row>& rows, int max_complexity_allowed,
  const DiffBaseline* baseline = nullptr, bool compat_complexipy = false);

struct ResolvedOutput {
  OutputFormat format;
  std::string path;
};

[[nodiscard]] std::string_view default_output_filename(
  OutputFormat format, bool compat_complexipy = false);

[[nodiscard]] bool is_directory_output_hint(const std::string& output);

bool resolve_output_paths(const std::vector<OutputFormat>& formats,
                          const std::string& output,
                          const std::string& invocation_path,
                          std::vector<ResolvedOutput>& out, std::string& error,
                          bool compat_complexipy = false);

void sort_functions_stored(std::vector<FunctionComplexity>& functions);

void print_json(std::vector<Row> rows, SortType sort,
                int max_complexity_allowed, bool ignore_complexity,
                DetailType detail);

void print_csv(std::vector<Row> rows, SortType sort, int max_complexity_allowed,
               bool ignore_complexity, DetailType detail);

bool any_exceeds(const std::vector<Row>& rows, int max_complexity_allowed,
                 bool ignore_complexity);
void print_table(std::vector<Row> rows, SortType sort, int max_fn_width,
                 int max_complexity_allowed, bool ignore_complexity, bool quiet,
                 DetailType detail, bool failed = false, bool plain = false,
                 int top = 0, ColorMode color = ColorMode::Auto,
                 bool suggest_refactors = false);

[[nodiscard]] std::string render_json(std::vector<Row> rows, SortType sort,
                                      int max_complexity_allowed,
                                      bool ignore_complexity, DetailType detail,
                                      bool failed, bool include_plans = false);

[[nodiscard]] std::string render_csv(std::vector<Row> rows, SortType sort,
                                     int max_complexity_allowed,
                                     bool ignore_complexity, DetailType detail,
                                     bool failed);

}  // namespace report

#endif
