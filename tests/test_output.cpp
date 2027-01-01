#include "test_harness.h"

#include <iostream>
#include <sstream>

namespace {

class CerrSilencer {
 public:
  explicit CerrSilencer(std::ostream& sink)
      : previous_(std::cerr.rdbuf(sink.rdbuf())) {}

  ~CerrSilencer() { std::cerr.rdbuf(previous_); }

  CerrSilencer(const CerrSilencer&) = delete;
  CerrSilencer& operator=(const CerrSilencer&) = delete;

 private:
  std::streambuf* previous_;
};

}  // namespace

bool test_output() {
  bool ok = true;

  const std::string raw = "a\"b\\c\n\r\t\b\f\x01";
  if (report::json_escape(raw) != R"(a\"b\\c\n\r\t\b\f\u0001)") {
    std::cerr << "JSON escaping mismatch\n";
    ok = false;
  }

  for (const std::string& cell :
       std::vector<std::string>{"=1+1", "+cmd", "-2", "@SUM", "\tx", "\rx"}) {
    std::string expected = "'";
    expected += cell;
    if (report::csv_neutralize(cell) != expected) {
      std::cerr << "CSV neutralization mismatch\n";
      ok = false;
    }
  }
  if (report::csv_neutralize("src/app.py") != "src/app.py") {
    std::cerr << "CSV neutralization changed a plain cell\n";
    ok = false;
  }
  if (report::csv_escape_field("a,b") != "\"a,b\"" ||
      report::csv_escape_field("a\"b") != R"("a""b")" ||
      report::csv_escape_field("a\nb") != "\"a\nb\"" ||
      report::csv_escape_field("=a,b") != "\"'=a,b\"" ||
      report::csv_escape_field("\tx") != "'\tx" ||
      report::csv_escape_field("\rx") != "\"'\rx\"") {
    std::cerr << "CSV quoting mismatch\n";
    ok = false;
  }
  if (report::escape_controls("a\x1b\nb\t\xE2\x80\xAE") !=
      "a\\u{1b}\\u{a}b\t\\u{202e}") {
    std::cerr << "Control escaping mismatch\n";
    ok = false;
  }
  if (report::escape_controls("\x80") != "\x80" ||
      report::escape_controls("\xE2\x80") != "\xE2\x80" ||
      report::escape_controls("\xE2\x41") != "\xE2\x41") {
    std::cerr << "Invalid UTF-8 should pass through unchanged\n";
    ok = false;
  }
  if (report::escape_controls("\x80\x1b") != "\x80\\u{1b}" ||
      report::escape_controls("\xFF\xE2\x80\xAE") != "\xFF\\u{202e}") {
    std::cerr << "Invalid UTF-8 before a control character was not preserved\n";
    ok = false;
  }
  if (category_icon(RuleCategory::Complexity) != "\xE2\x96\xB2" ||
      category_icon(RuleCategory::Readability) != "\xE2\x97\x86" ||
      category_icon_ascii(RuleCategory::Complexity) != "^" ||
      category_icon_ascii(RuleCategory::Readability) != "*") {
    std::cerr << "Category icons mismatch\n";
    ok = false;
  }
  if (report::plan_category_glyph(true, RuleCategory::Complexity) !=
        "\xE2\x96\xB2" ||
      report::plan_category_glyph(false, RuleCategory::Complexity) != "^" ||
      report::plan_category_glyph(true, RuleCategory::Readability) !=
        "\xE2\x97\x86" ||
      report::plan_category_glyph(false, RuleCategory::Readability) != "*") {
    std::cerr << "Plan category glyph mismatch\n";
    ok = false;
  }
  {
    TsParser parser(ts_parser_new());
    const bool parser_ok =
      parser && cli_helpers::ensure_parser_created(parser.get());
    std::ostringstream ignored;
    bool null_ok = false;
    {
      CerrSilencer silence(ignored);
      null_ok = cli_helpers::ensure_parser_created(nullptr);
    }
    if (!parser_ok || null_ok) {
      std::cerr << "Parser creation guard mismatch\n";
      ok = false;
    }
  }

  // CP437, a legacy Windows console code page.
  constexpr unsigned int kLegacyConsoleCodePage = 437U;
  const std::vector<std::tuple<bool, unsigned int, bool>> console_cases = {
    {false, kLegacyConsoleCodePage, true},
    {false, report::kUtf8ConsoleCodePage, true},
    {true, report::kUtf8ConsoleCodePage, true},
    {true, kLegacyConsoleCodePage, false},
  };
  for (const auto& [is_tty, code_page, expected] : console_cases) {
    if (report::console_uses_unicode(is_tty, code_page) != expected) {
      std::cerr << "Console code-page decision mismatch: is_tty=" << is_tty
                << " code_page=" << code_page << " expected=" << expected
                << " got=" << report::console_uses_unicode(is_tty, code_page)
                << "\n";
      ok = false;
    }
  }
  int code_page_calls = 0;
  const auto code_page = [&]() -> unsigned int {
    ++code_page_calls;
    return kLegacyConsoleCodePage;
  };
  if (!report::console_uses_unicode_via(false, code_page) ||
      code_page_calls != 0) {
    std::cerr << "Console non-tty should not read the code page\n";
    ok = false;
  }
  code_page_calls = 0;
  if (report::console_uses_unicode_via(true, code_page) ||
      code_page_calls != 1) {
    std::cerr << "Console tty should read the code page once\n";
    ok = false;
  }
  if (report::diff_arrow(true) != "\xE2\x86\x92" ||
      report::diff_arrow(false) != "->" ||
      report::delta_glyph(true) != "\xCE\x94" ||
      report::delta_glyph(false) != "delta") {
    std::cerr << "Glyph helper literal mismatch\n";
    ok = false;
  }
  const std::string unicode_arrow(report::kDiffArrowUnicode);
  const std::string ascii_arrow(report::kDiffArrowAscii);
  if (report::console_glyph(true, report::kDiffArrowUnicode,
                            report::kDiffArrowAscii) != unicode_arrow ||
      report::console_glyph(false, report::kDiffArrowUnicode,
                            report::kDiffArrowAscii) != ascii_arrow) {
    std::cerr << "Console glyph fallback mismatch\n";
    ok = false;
  }

  DiffEntry regressed;
  regressed.old_complexity = 1;
  regressed.new_complexity = 2;
  DiffEntry unchanged;
  unchanged.old_complexity = 2;
  unchanged.new_complexity = 2;
  DiffEntry new_entry;
  new_entry.new_complexity = 3;
  DiffEntry removed;
  removed.old_complexity = 2;
  DiffEntry improved;
  improved.old_complexity = 2;
  improved.new_complexity = 1;
  if (format_change(regressed, true) != "1 " + unicode_arrow + " 2  (+1)" ||
      format_change(regressed, false) != "1 " + ascii_arrow + " 2  (+1)" ||
      format_change(unchanged, true) != "2 " + unicode_arrow + " 2  (0)" ||
      format_change(unchanged, false) != "2 " + ascii_arrow + " 2  (0)" ||
      format_change(new_entry, true) != "3  (new)" ||
      format_change(new_entry, false) != "3  (new)" ||
      format_change(removed, true) != "2  (removed)" ||
      format_change(removed, false) != "2  (removed)" ||
      format_change(improved, true) != "2 " + unicode_arrow + " 1  (-1)" ||
      format_change(improved, false) != "2 " + ascii_arrow + " 1  (-1)") {
    std::cerr << "Diff change formatting mismatch\n";
    ok = false;
  }

  const std::string ascii_rule = rule_line("t", false);
  if (rule_line("t", true).find("\xE2\x94\x80") == std::string::npos ||
      ascii_rule.find('-') == std::string::npos ||
      !std::ranges::all_of(ascii_rule,
                           [](unsigned char c) { return c < 0x80; })) {
    std::cerr << "Diff rule line glyph fallback mismatch\n";
    ok = false;
  }

  const FunctionComplexity fn{
    .name = "f\"x",
    .complexity = 3,
    .row = 1,
    .start_col = 0,
    .end_col = 0,
    .lines = {{.row = 2, .start_col = 0, .end_col = 0, .complexity = 1},
              {.row = 0, .start_col = 0, .end_col = 0, .complexity = 2},
              {.row = 2, .start_col = 0, .end_col = 0, .complexity = 2},
              {.row = 1, .start_col = 0, .end_col = 0, .complexity = 0}}};
  const report::Row row{
    .file = "dir/weird \"name\",.py", .fn = fn, .line_end = 5};
  const std::string json_text = report::serialize_json({row});
  try {
    auto doc = nlohmann::json::parse(json_text);
    if (!doc.is_array() || doc.size() != 1) {
      std::cerr << "JSON output is not one entry\n";
      ok = false;
    } else {
      const auto& entry = doc[0];
      if (entry.size() != 8 || !entry.contains("path") ||
          !entry.contains("file_name") || !entry.contains("function_name") ||
          !entry.contains("complexity") || !entry.contains("line_start") ||
          !entry.contains("line_end") || !entry.contains("line_complexities") ||
          !entry.contains("refactor_plans") || entry.contains("file") ||
          entry.contains("function") || entry.contains("line")) {
        std::cerr << "JSON schema mismatch\n";
        ok = false;
      }
      if (entry["path"] != "dir/weird \"name\",.py" ||
          entry["file_name"] != "weird \"name\",.py" ||
          entry["function_name"] != "f\"x" || entry["complexity"] != 3 ||
          entry["line_start"] != 2 || entry["line_end"] != 5 ||
          !entry["refactor_plans"].is_array() ||
          !entry["refactor_plans"].empty()) {
        std::cerr << "JSON value mismatch\n";
        ok = false;
      }
      const auto& lines = entry["line_complexities"];
      if (!lines.is_array() || lines.size() != 2 || lines[0]["line"] != 1 ||
          lines[0]["complexity"] != 2 || lines[1]["line"] != 3 ||
          lines[1]["complexity"] != 3) {
        std::cerr << "JSON line_complexities mismatch\n";
        ok = false;
      }
    }
  } catch (const nlohmann::json::exception&) {
    std::cerr << "JSON output did not parse\n";
    ok = false;
  }

  const report::Row csv_row1{.file = "=cmd.py",
                             .fn = FunctionComplexity{.name = "a,b",
                                                      .complexity = 2,
                                                      .row = 0,
                                                      .start_col = 0,
                                                      .end_col = 0,
                                                      .lines = {}},
                             .line_end = 1};
  const report::Row csv_row2{.file = "dir/q\"x.py",
                             .fn = FunctionComplexity{.name = "-neg\n",
                                                      .complexity = 1,
                                                      .row = 0,
                                                      .start_col = 0,
                                                      .end_col = 0,
                                                      .lines = {}},
                             .line_end = 1};
  const std::string csv_text = report::serialize_csv({csv_row1, csv_row2});
  const std::string expected_csv =
    "Path,File Name,Function Name,Cognitive Complexity\n"
    "'=cmd.py,'=cmd.py,\"a,b\",2\n"
    "\"dir/q\"\"x.py\",\"q\"\"x.py\",\"'-neg\n\",1\n";
  if (csv_text != expected_csv) {
    std::cerr << "CSV output mismatch\n";
    ok = false;
  }

  return ok;
}
