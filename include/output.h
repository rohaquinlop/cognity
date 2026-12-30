#pragma once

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

[[nodiscard]] inline std::string sha256_hex(const std::string& input) {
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

[[nodiscard]] inline std::string normalize_gitlab_path(
  const std::string& path) {
  std::string out = path;
  for (char& c : out)
    if (c == '\\') c = '/';
  while (out.starts_with("./")) out.erase(0, 2);
  return out;
}

[[nodiscard]] inline std::size_t function_rank_in_file(
  const std::vector<Row>& rows, const Row& target) {
  std::size_t rank = 0;
  for (const auto& row : rows) {
    if (row.file != target.file || row.fn.name != target.fn.name) continue;
    if (row_line_start(row) < row_line_start(target)) ++rank;
  }
  return rank;
}

[[nodiscard]] inline std::string uri_reference(const std::string& path) {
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

[[nodiscard]] inline std::string serialize_gitlab(
  const std::vector<Row>& rows, int max_complexity_allowed,
  const DiffBaseline* baseline = nullptr, bool compat_complexipy = false) {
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

[[nodiscard]] inline std::string serialize_sarif(
  const std::vector<Row>& rows, int max_complexity_allowed,
  const DiffBaseline* baseline = nullptr, bool compat_complexipy = false) {
  std::string results;
  bool first = true;
  for (const auto& row : rows) {
    if (std::cmp_less_equal(row.fn.complexity, max_complexity_allowed))
      continue;
    if (!first) results.push_back(',');
    first = false;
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
    results += "                  \"startLine\": " +
               std::to_string(row_line_start(row)) + "\n";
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

struct ResolvedOutput {
  OutputFormat format;
  std::string path;
};

[[nodiscard]] inline std::string_view default_output_filename(
  OutputFormat format, bool compat_complexipy = false) {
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
