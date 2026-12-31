#ifndef OUTPUT_H
#define OUTPUT_H

#include <array>
#include <cstdint>
#include <filesystem>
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
[[nodiscard]] inline bool console_uses_unicode(bool is_tty,
                                               unsigned int code_page) {
  return console_uses_unicode_via(is_tty, [code_page] { return code_page; });
}

inline constexpr std::string_view kDiffArrowUnicode = "\xE2\x86\x92";
inline constexpr std::string_view kDiffArrowAscii = "->";
inline constexpr std::string_view kDeltaUnicode = "\xCE\x94";
inline constexpr std::string_view kDeltaAscii = "delta";
inline constexpr std::string_view kRuleDashUnicode = "\xE2\x94\x80";
inline constexpr std::string_view kRuleDashAscii = "-";

[[nodiscard]] inline std::string console_glyph(bool use_unicode,
                                               std::string_view unicode,
                                               std::string_view ascii) {
  return std::string(use_unicode ? unicode : ascii);
}
[[nodiscard]] inline std::string diff_arrow(bool use_unicode) {
  return console_glyph(use_unicode, kDiffArrowUnicode, kDiffArrowAscii);
}
[[nodiscard]] inline std::string delta_glyph(bool use_unicode) {
  return console_glyph(use_unicode, kDeltaUnicode, kDeltaAscii);
}

[[nodiscard]] inline std::string escape_controls(const std::string& text) {
  std::string out;
  out.reserve(text.size() + 8);
  auto needs_escape = [](std::uint32_t cp) {
    if (cp == 0x09) return false;
    if (cp < 0x20 || (cp >= 0x7f && cp <= 0x9f)) return true;
    return cp == 0x061c || cp == 0x200e || cp == 0x200f ||
           (cp >= 0x202a && cp <= 0x202e) || (cp >= 0x2066 && cp <= 0x2069);
  };
  auto append_escape = [&out](std::uint32_t cp) {
    static constexpr std::string_view kHex = "0123456789abcdef";
    out += "\\u{";
    std::array<char, 8> digits{};
    size_t count = 0;
    do {
      digits[count++] = kHex[cp & 0xfu];
      cp >>= 4u;
    } while (cp != 0);
    while (count > 0) out.push_back(digits[--count]);
    out.push_back('}');
  };
  size_t i = 0;
  const auto* bytes = reinterpret_cast<const unsigned char*>(text.data());
  while (i < text.size()) {
    const size_t start = i;
    const std::uint32_t first = bytes[i];
    std::uint32_t cp = first;
    size_t length = 1;
    if (first >= 0x80u) {
      if ((first & 0xe0u) == 0xc0u) {
        length = 2;
        cp = first & 0x1fu;
      } else if ((first & 0xf0u) == 0xe0u) {
        length = 3;
        cp = first & 0x0fu;
      } else if ((first & 0xf8u) == 0xf0u) {
        length = 4;
        cp = first & 0x07u;
      } else {
        out.push_back(static_cast<char>(first));
        ++i;
        continue;
      }
      if (i + length > text.size()) {
        out.push_back(static_cast<char>(first));
        ++i;
        continue;
      }
      bool valid = true;
      for (size_t k = 1; k < length; ++k) {
        const std::uint32_t next = bytes[i + k];
        if ((next & 0xc0u) != 0x80u) {
          valid = false;
          break;
        }
        cp = (cp << 6u) | (next & 0x3fu);
      }
      if (!valid) {
        out.push_back(static_cast<char>(first));
        ++i;
        continue;
      }
    }
    i += length;
    if (needs_escape(cp))
      append_escape(cp);
    else
      out.append(text, start, length);
  }
  return out;
}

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

[[nodiscard]] inline unsigned int row_line_start(const Row& row) {
  return row.fn.row + 1;
}

[[nodiscard]] inline unsigned int row_line_end(const Row& row) {
  return row.line_end > 0 ? row.line_end : row.fn.row + 1;
}

inline void append_json_escaped(std::string& out, const std::string& text) {
  static constexpr std::string_view kHex = "0123456789abcdef";
  for (unsigned char c : text) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\b':
        out += "\\b";
        break;
      case '\f':
        out += "\\f";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (c < 0x20) {
          out += "\\u00";
          const unsigned int value = c;
          out.push_back(kHex[static_cast<size_t>(value / 16)]);
          out.push_back(kHex[static_cast<size_t>(value % 16)]);
        } else {
          out.push_back(static_cast<char>(c));
        }
        break;
    }
  }
}

[[nodiscard]] inline std::string json_escape(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  append_json_escaped(out, text);
  return out;
}

inline void append_json_string(std::string& out, const std::string& text) {
  out.push_back('"');
  append_json_escaped(out, text);
  out.push_back('"');
}

[[nodiscard]] inline std::string file_name_for(const std::string& file) {
  std::filesystem::path p(file);
  std::string name = p.filename().string();
  if (name.empty()) return file;
  return name;
}

[[nodiscard]] inline std::string csv_neutralize(const std::string& cell) {
  if (cell.empty()) return cell;
  const char first = cell.front();
  if (first == '=' || first == '+' || first == '-' || first == '@' ||
      first == '\t' || first == '\r') {
    std::string out;
    out.reserve(cell.size() + 1);
    out.push_back('\'');
    out += cell;
    return out;
  }
  return cell;
}

[[nodiscard]] inline std::string csv_escape_field(const std::string& cell) {
  std::string value = csv_neutralize(cell);
  if (value.find_first_of(",\"\r\n") == std::string::npos) return value;
  std::string out;
  out.reserve(value.size() + 2);
  out.push_back('"');
  for (char c : value) {
    if (c == '"') {
      out += "\"\"";
    } else {
      out.push_back(c);
    }
  }
  out.push_back('"');
  return out;
}

inline void append_plan_json(std::string& out, const RefactorPlan& plan) {
  out += "      {\n";
  out += "        \"applicability\": ";
  append_json_string(out,
                     std::string(applicability_wire_name(plan.applicability)));
  out += ",\n        \"category\": ";
  append_json_string(out, std::string(rule_category_name(plan.category)));
  out +=
    ",\n        \"column_start\": " + std::to_string(plan.column_start) + ",\n";
  out += "        \"current_complexity\": " +
         std::to_string(plan.current_complexity) + ",\n";
  out += "        \"description\": ";
  append_json_string(out, plan.description);
  out += ",\n        \"doc_url\": ";
  append_json_string(out, plan.doc_url);
  out += ",\n        \"estimated_complexity_after\": " +
         std::to_string(plan.estimated_complexity_after) + ",\n";
  out += "        \"estimated_reduction\": " +
         std::to_string(plan.estimated_reduction) + ",\n";
  out += "        \"explanation\": ";
  append_json_string(out, plan.explanation);
  out += ",\n        \"help\": ";
  if (plan.help.has_value())
    append_json_string(out, *plan.help);
  else
    out += "null";
  out += ",\n        \"kind\": ";
  append_json_string(out, plan.kind);
  out += ",\n        \"line_end\": " + std::to_string(plan.line_end) + ",\n";
  out += "        \"line_start\": " + std::to_string(plan.line_start) + ",\n";
  out += "        \"reduction_is_measured\": ";
  out += plan.reduction_is_measured ? "true" : "false";
  out += ",\n        \"references\": [";
  for (size_t i = 0; i < plan.references.size(); ++i) {
    if (i > 0) out += ", ";
    append_json_string(out, plan.references[i]);
  }
  out += "],\n        \"rule_id\": ";
  append_json_string(out, plan.rule_id);
  out += ",\n        \"suggestion\": ";
  if (plan.suggestion.has_value()) {
    const auto& suggestion = *plan.suggestion;
    out += "{\n          \"applicability\": ";
    append_json_string(
      out, std::string(applicability_wire_name(suggestion.applicability)));
    out += ",\n          \"description\": ";
    append_json_string(out, suggestion.description);
    out += ",\n          \"insertions\": [";
    if (!suggestion.insertions.empty()) {
      out.push_back('\n');
      for (size_t i = 0; i < suggestion.insertions.size(); ++i) {
        if (i > 0) out += ",\n";
        out += "            {\n              \"before_line\": " +
               std::to_string(suggestion.insertions[i].before_line) +
               ",\n              \"text\": ";
        append_json_string(out, suggestion.insertions[i].text);
        out += "\n            }";
      }
      out += "\n          ";
    }
    out += "],\n          \"replacement\": ";
    append_json_string(out, suggestion.replacement);
    out += ",\n          \"spliceable\": ";
    out += suggestion.spliceable ? "true" : "false";
    out += "\n        }";
  } else {
    out += "null";
  }
  out += ",\n        \"title\": ";
  append_json_string(out, plan.title);
  out += "\n      }";
}

[[nodiscard]] inline std::string serialize_json(const std::vector<Row>& rows,
                                                bool include_plans = false) {
  if (rows.empty()) return "[]\n";
  std::string out = "[\n";
  for (size_t i = 0; i < rows.size(); ++i) {
    const Row& row = rows[i];
    if (i > 0) out += ",\n";
    out += "  {\n";
    out += "    \"complexity\": " + std::to_string(row.fn.complexity) + ",\n";
    out += "    \"file_name\": ";
    append_json_string(out, file_name_for(row.file));
    out += ",\n";
    out += "    \"function_name\": ";
    append_json_string(out, row.fn.name);
    out += ",\n";

    std::map<unsigned int, unsigned int> per_line;
    for (const auto& line : row.fn.lines) {
      per_line[line.row] += line.complexity;
    }
    std::vector<std::pair<unsigned int, unsigned int>> positive;
    for (const auto& [line, total] : per_line) {
      if (total > 0) positive.emplace_back(line, total);
    }
    out += "    \"line_complexities\": ";
    if (positive.empty()) {
      out += "[],\n";
    } else {
      out += "[\n";
      for (size_t line_index = 0; line_index < positive.size(); ++line_index) {
        if (line_index > 0) out += ",\n";
        out += "      {\n";
        out += "        \"complexity\": " +
               std::to_string(positive[line_index].second) + ",\n";
        out += "        \"line\": " +
               std::to_string(positive[line_index].first + 1) + "\n";
        out += "      }";
      }
      out += "\n    ],\n";
    }

    out += "    \"line_end\": " + std::to_string(row_line_end(row)) + ",\n";
    out += "    \"line_start\": " + std::to_string(row_line_start(row)) + ",\n";
    out += "    \"path\": ";
    append_json_string(out, row.file);
    out += ",\n";
    out += "    \"refactor_plans\": ";
    if (!include_plans || row.fn.refactor_plans.empty()) {
      out += "[]\n";
    } else {
      out += "[\n";
      for (size_t p = 0; p < row.fn.refactor_plans.size(); ++p) {
        if (p > 0) out += ",\n";
        append_plan_json(out, row.fn.refactor_plans[p]);
      }
      out += "\n    ]\n";
    }
    out += "  }";
  }
  out += "\n]\n";
  return out;
}

[[nodiscard]] inline std::string serialize_csv(const std::vector<Row>& rows) {
  std::string out = "Path,File Name,Function Name,Cognitive Complexity\n";
  for (const auto& row : rows) {
    out += csv_escape_field(row.file);
    out.push_back(',');
    out += csv_escape_field(file_name_for(row.file));
    out.push_back(',');
    out += csv_escape_field(row.fn.name);
    out.push_back(',');
    out += std::to_string(row.fn.complexity);
    out.push_back('\n');
  }
  return out;
}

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

[[nodiscard]] inline bool is_directory_output_hint(const std::string& output) {
  if (output.empty()) return false;
  if (output.back() == '/') return true;
#ifdef _WIN32
  return output.back() == '\\';
#else
  return false;
#endif
}

inline bool resolve_output_paths(const std::vector<OutputFormat>& formats,
                                 const std::string& output,
                                 const std::string& invocation_path,
                                 std::vector<ResolvedOutput>& out,
                                 std::string& error,
                                 bool compat_complexipy = false) {
  namespace fs = std::filesystem;
  out.clear();
  if (formats.empty()) return true;
  if (output == "-") {
    if (formats.size() > 1) {
      error =
        "--output - writes one report to stdout, so select exactly one "
        "--output-format.";
      return false;
    }
    out.push_back(ResolvedOutput{.format = formats[0], .path = "-"});
    return true;
  }

  if (output.empty()) {
    fs::path base(invocation_path.empty() ? "." : invocation_path);
    for (OutputFormat format : formats)
      out.push_back(
        ResolvedOutput{.format = format,
                       .path = (base / std::string(default_output_filename(
                                         format, compat_complexipy)))
                                 .string()});
    return true;
  }

  std::error_code ec;
  const bool hint = is_directory_output_hint(output);
  const fs::path destination = fs::absolute(fs::path(output), ec);
  if (ec) {
    error = "Failed to resolve output path " + output;
    return false;
  }
  if (formats.size() > 1) {
    if (fs::exists(destination, ec) && !fs::is_directory(destination, ec)) {
      error =
        "When multiple output formats are selected, --output must point "
        "to a directory.";
      return false;
    }
    if (!hint) {
      error =
        "When multiple output formats are selected, --output must point "
        "to a directory or end with a path separator.";
      return false;
    }
    fs::create_directories(destination, ec);
    if (ec) {
      error = "Failed to create output directory " + destination.string();
      return false;
    }
    for (OutputFormat format : formats)
      out.push_back(ResolvedOutput{
        .format = format,
        .path = (destination / std::string(default_output_filename(
                                 format, compat_complexipy)))
                  .string()});
    return true;
  }

  const OutputFormat format = formats[0];
  if (fs::is_directory(destination, ec) || hint) {
    fs::create_directories(destination, ec);
    if (ec) {
      error = "Failed to create output directory " + destination.string();
      return false;
    }
    out.push_back(ResolvedOutput{
      .format = format,
      .path = (destination /
               std::string(default_output_filename(format, compat_complexipy)))
                .string()});
    return true;
  }
  const fs::path parent = destination.parent_path();
  if (!parent.empty()) {
    fs::create_directories(parent, ec);
    if (ec) {
      error = "Failed to create output directory " + parent.string();
      return false;
    }
  }
  out.push_back(ResolvedOutput{.format = format, .path = destination.string()});
  return true;
}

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
