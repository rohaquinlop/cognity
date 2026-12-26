#pragma once

#include <filesystem>
#include <iostream>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "./cli_arguments.h"
#include "./cognitive_complexity.h"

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

  void init(bool json_mode, bool csv_mode);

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

struct Row {
  std::string file;
  FunctionComplexity fn;
  unsigned int line_end = 0;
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

[[nodiscard]] inline std::string serialize_json(const std::vector<Row>& rows) {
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
    out += "    \"refactor_plans\": []\n";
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

void sort_functions(std::vector<FunctionComplexity>& functions, SortType sort);

void print_json(std::vector<Row> rows, SortType sort,
                int max_complexity_allowed, bool ignore_complexity,
                DetailType detail);

void print_csv(std::vector<Row> rows, SortType sort, int max_complexity_allowed,
               bool ignore_complexity, DetailType detail);

bool any_exceeds(const std::vector<Row>& rows, int max_complexity_allowed,
                 bool ignore_complexity);
void print_table(std::vector<Row> rows, SortType sort, int max_fn_width,
                 int max_complexity_allowed, bool ignore_complexity, bool quiet,
                 DetailType detail);

}  // namespace report
