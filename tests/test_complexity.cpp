#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <tuple>
#include <vector>

#include "../include/analysis_runner.h"
#include "../include/builders/javascript_gsg_builder.h"
#include "../include/builders/python_gsg_builder.h"
#include "../include/cache.h"
#include "../include/cache_store.h"
#include "../include/cli_helpers.h"
#include "../include/cognitive_complexity.h"
#include "../include/config.h"
#include "../include/diff.h"
#include "../include/file_operations.h"
#include "../include/fix_engine.h"
#include "../include/gitignore.h"
#include "../include/ignore_stack_cache.h"
#include "../include/languages.h"
#include "../include/markers.h"
#include "../include/output.h"
#include "../include/path_utils.h"
#include "../include/recursion.h"
#include "../include/rules/python_rules.h"
#include "../include/sourcing.h"
#include "../include/ts_handles.h"

static std::string read_file(const std::filesystem::path& p) {
  std::ifstream ifs(p, std::ios::binary);
  if (!ifs) return {};
  std::string data((std::istreambuf_iterator<char>(ifs)),
                   std::istreambuf_iterator<char>());
  return data;
}

static FileAnalysis analyze_source_full(const std::string& src, Language lang,
                                        std::string_view path = "",
                                        bool check_script = false) {
  const LanguageInfo* info = language_info(lang);
  if (info == nullptr) return {};
  TsParser parser(ts_parser_new());
  ts_parser_set_language(parser.get(), info->grammar(path));
  return analyze_file_complexity(src, parser.get(), lang, check_script);
}

static std::vector<FunctionComplexity> analyze_source(
  const std::string& src, Language lang, std::string_view path = "") {
  return analyze_source_full(src, lang, path).functions;
}

static std::filesystem::path project_root() {
  static const std::filesystem::path root =
    std::filesystem::path(__FILE__).parent_path().parent_path();
  return root;
}

static std::vector<FunctionComplexity> analyze_file(
  const std::filesystem::path& rel, Language lang) {
  return analyze_source(read_file(project_root() / rel), lang, rel.string());
}

static FileAnalysis analyze_file_full(const std::filesystem::path& rel,
                                      Language lang,
                                      bool check_script = false) {
  const LanguageInfo* info = language_info(lang);
  if (info == nullptr) return {};
  TsParser parser(ts_parser_new());
  ts_parser_set_language(parser.get(), info->grammar(rel.string()));
  return analyze_file_complexity(read_file(project_root() / rel), parser.get(),
                                 lang, check_script);
}

static unsigned int total(const std::vector<FunctionComplexity>& fns) {
  unsigned int sum = 0;
  for (const auto& fn : fns) sum += fn.complexity;
  return sum;
}

static unsigned int compute_file_complexity_lang(
  const std::filesystem::path& rel, Language lang) {
  return analyze_file_full(rel, lang).complexity;
}

static std::filesystem::path make_temp_dir(const std::string& name) {
  auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  auto dir = std::filesystem::temp_directory_path() /
             ("cognity_" + name + "_" + std::to_string(stamp));
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  return dir;
}

static void write_temp_file(const std::filesystem::path& path,
                            const std::string& content) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary);
  out << content;
}

static std::vector<std::string> sorted_paths(
  const std::vector<std::string>& paths) {
  std::vector<std::string> sorted = paths;
  std::ranges::sort(sorted);
  return sorted;
}

static FileAnalyzeResult throw_worker_error(const std::string&,
                                            const std::string&, TSParser*,
                                            const CLI_ARGUMENTS&, bool, bool,
                                            const RuleSet&, unsigned int) {
  throw std::runtime_error("worker boom");
}

// Must stay outside std::exception so analyze_source_files reaches catch (...);
// make_exception_ptr avoids the clang-tidy exception-baseclass warning.
struct WorkerFailure {};

static FileAnalyzeResult throw_worker_nonstd(const std::string&,
                                             const std::string&, TSParser*,
                                             const CLI_ARGUMENTS&, bool, bool,
                                             const RuleSet&, unsigned int) {
  std::rethrow_exception(std::make_exception_ptr(WorkerFailure{}));
}

static std::string last_worker_error;

static void capture_worker_error(const std::string& message) {
  last_worker_error = message;
}

static bool test_output() {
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
  if (category_icon(RuleCategory::Complexity) != "\xE2\x96\xB2" ||
      category_icon(RuleCategory::Readability) != "\xE2\x97\x86" ||
      category_icon_ascii(RuleCategory::Complexity) != "^" ||
      category_icon_ascii(RuleCategory::Readability) != "*") {
    std::cerr << "Category icons mismatch\n";
    ok = false;
  }
  {
    TsParser parser(ts_parser_new());
    if (!parser || !cli_helpers::ensure_parser_created(parser.get()) ||
        cli_helpers::ensure_parser_created(nullptr)) {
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

static bool test_sourcing() {
  bool ok = true;
  auto expect_paths = [&](const std::vector<std::string>& got,
                          std::vector<std::string> expected,
                          const char* label) {
    expected = sorted_paths(expected);
    if (sorted_paths(got) != expected) {
      std::cerr << "Sourcing mismatch for " << label << "\n";
      ok = false;
    }
  };

  {
    auto root = make_temp_dir("overlap");
    auto a = root / "src" / "a.py";
    auto b = root / "src" / "sub" / "b.py";
    write_temp_file(a, "def a():\n    return 1\n");
    write_temp_file(b, "def b():\n    return 1\n");
    std::vector<std::string> files;
    sourcing::collect_source_files_impl(
      {a.string(), (root / "src").string(), a.string()}, {}, {}, files);
    expect_paths(files, {a.string(), b.string()}, "overlapping inputs");
    files.clear();
    sourcing::collect_source_files_impl(
      {b.string(), a.string(), (root / "src").string()}, {}, {}, files);
    std::vector<std::string> expected = {b.string(), a.string()};
    if (files != expected) {
      std::cerr << "Sourcing argument order was not stable\n";
      ok = false;
    }
    std::filesystem::remove_all(root);
  }

  {
    auto root = make_temp_dir("explicit_filter");
    auto py = root / "a.py";
    auto js = root / "b.js";
    auto txt = root / "c.txt";
    write_temp_file(py, "def a():\n    return 1\n");
    write_temp_file(js, "function b() { return 1; }\n");
    write_temp_file(txt, "plain text\n");

    std::vector<std::string> files;
    sourcing::collect_source_files_impl({txt.string()}, {}, {}, files);
    expect_paths(files, {}, "explicit unsupported file skipped");
    files.clear();
    sourcing::collect_source_files_impl({py.string(), js.string()},
                                        {Language::JavaScript}, {}, files);
    expect_paths(files, {js.string()}, "explicit language filter");
    files.clear();
    sourcing::collect_source_files_impl({py.string()}, {Language::JavaScript},
                                        {}, files);
    expect_paths(files, {}, "explicit filtered file skipped");
    std::filesystem::remove_all(root);
  }

  {
    auto root = make_temp_dir("hidden");
    auto src = root / "src";
    auto a = src / "a.py";
    auto hidden_dir_file = src / ".hidden" / "h.py";
    auto hidden_file = src / ".hiddenfile.py";
    auto hidden_whitelisted = src / ".hidden.py";
    auto hidden_child = src / ".hidden" / ".inner" / "i.py";
    write_temp_file(a, "def a():\n    return 1\n");
    write_temp_file(src / ".gitignore", "!.hidden.py\n");
    write_temp_file(src / ".ignore", "!.hidden/\n");
    write_temp_file(hidden_dir_file, "def h():\n    return 1\n");
    write_temp_file(hidden_file, "def f():\n    return 1\n");
    write_temp_file(hidden_whitelisted, "def w():\n    return 1\n");
    write_temp_file(hidden_child, "def i():\n    return 1\n");

    std::vector<std::string> files;
    sourcing::collect_source_files_impl({src.string()}, {}, {}, files);
    expect_paths(files, {a.string()}, "hidden paths skipped");
    files.clear();
    sourcing::collect_source_files_impl({hidden_file.string()}, {}, {}, files);
    expect_paths(files, {hidden_file.string()}, "explicit hidden file");
    files.clear();
    sourcing::collect_source_files_impl({(src / ".hidden").string()}, {}, {},
                                        files);
    expect_paths(files, {hidden_dir_file.string()}, "explicit hidden dir");
    std::filesystem::remove_all(root);
  }

  {
    auto root = make_temp_dir("ignored");
    auto src = root / "src";
    write_temp_file(root / ".git" / "info" / "exclude",
                    "local.py\nshared.py\n");
    write_temp_file(root / ".gitignore",
                    "generated/\n*.tmp.py\n!keep.tmp.py\nconflict.py\n"
                    "!shared.py\n");
    write_temp_file(src / ".ignore", "scratch_*.py\n!conflict.py\n");
    auto a = src / "a.py";
    auto generated = src / "generated" / "g.py";
    auto local = src / "local.py";
    auto scratch = src / "scratch_x.py";
    auto conflict = src / "conflict.py";
    auto shared = src / "shared.py";
    auto tmp = src / "x.tmp.py";
    auto keep_tmp = src / "keep.tmp.py";
    for (const auto& p :
         {a, generated, local, scratch, conflict, shared, tmp, keep_tmp})
      write_temp_file(p, "def f():\n    return 1\n");

    std::vector<std::string> files;
    sourcing::collect_source_files_impl({src.string()}, {}, {}, files);
    expect_paths(
      files,
      {a.string(), conflict.string(), keep_tmp.string(), shared.string()},
      "ignore files and precedence");
    std::filesystem::remove_all(root);
  }

  {
    auto root = make_temp_dir("parent_child");
    auto src = root / "src";
    auto child = src / "child";
    write_temp_file(root / ".gitignore", "*.py\n!keep.py\n");
    write_temp_file(child / ".gitignore", "keep.py\n!reenable.py\n");
    auto root_keep = root / "keep.py";
    auto src_keep = src / "keep.py";
    auto child_keep = child / "keep.py";
    auto child_reenable = child / "reenable.py";
    auto child_other = child / "other.py";
    for (const auto& p :
         {root_keep, src_keep, child_keep, child_reenable, child_other})
      write_temp_file(p, "def f():\n    return 1\n");

    std::vector<std::string> files;
    sourcing::collect_source_files_impl({root.string()}, {}, {}, files);
    expect_paths(
      files, {root_keep.string(), src_keep.string(), child_reenable.string()},
      "parent and child ignore precedence");
    std::filesystem::remove_all(root);
  }

  {
    auto root = make_temp_dir("glob");
    auto src = root / "src";
    auto a = src / "a.py";
    auto b = src / "b.py";
    auto sub_b = src / "sub" / "b.py";
    auto sub_c = src / "sub" / "c.py";
    auto deep = src / "other" / "deep" / "d.py";
    for (const auto& p : {a, b, sub_b, sub_c, deep})
      write_temp_file(p, "def f():\n    return 1\n");

    std::vector<std::string> files;
    sourcing::collect_source_files_impl({src.string()}, {}, {"sub/**"}, files);
    expect_paths(files, {a.string(), b.string(), deep.string()},
                 "glob exclude relative to input");
    files.clear();
    sourcing::collect_source_files_impl({root.string()}, {}, {"src/sub/**"},
                                        files);
    expect_paths(files, {a.string(), b.string(), deep.string()},
                 "glob exclude with nested root");
    files.clear();
    sourcing::collect_source_files_impl({src.string()}, {}, {"**/b.py"}, files);
    expect_paths(files, {a.string(), sub_c.string(), deep.string()},
                 "glob exclude double star");
    files.clear();
    sourcing::collect_source_files_impl({src.string()}, {}, {"*.py"}, files);
    expect_paths(files, {sub_b.string(), sub_c.string(), deep.string()},
                 "glob exclude star does not cross slash");
    files.clear();
    sourcing::collect_source_files_impl({sub_b.string()}, {}, {"**/b.py"},
                                        files);
    expect_paths(files, {sub_b.string()}, "explicit file ignores exclude");
    std::filesystem::remove_all(root);
  }

  {
    auto root = make_temp_dir("dir_exclude");
    auto src = root / "src";
    auto keep = src / "keep.py";
    auto other = src / "other.py";
    auto sub_plain = src / "sub" / "plain.py";
    auto node_modules = src / "sub" / "node_modules" / "pkg.py";
    auto nested = src / "sub" / "nested" / "deep.py";
    for (const auto& p : {keep, other, sub_plain, node_modules, nested})
      write_temp_file(p, "def f():\n    return 1\n");

    std::vector<std::string> files;
    sourcing::collect_source_files_impl({src.string()}, {},
                                        {"sub/node_modules"}, files);
    expect_paths(
      files,
      {keep.string(), other.string(), sub_plain.string(), nested.string()},
      "directory exclude prunes nested directory");
    files.clear();
    sourcing::collect_source_files_impl({src.string()}, {}, {"sub/*"}, files);
    expect_paths(files, {keep.string(), other.string()},
                 "glob exclude prunes nested directories");
    std::filesystem::remove_all(root);
  }

  {
    auto root = make_temp_dir("anchor");
    auto b = root / "sub" / "b.py";
    write_temp_file(b, "def b():\n    return 1\n");
    auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    auto local_root = std::filesystem::current_path() /
                      ("cognity_anchor_" + std::to_string(stamp));
    std::filesystem::remove_all(local_root);
    auto local_b = local_root / "sub" / "b.py";
    write_temp_file(local_b, "def b():\n    return 1\n");
    auto cwd_rel =
      std::filesystem::relative(
        std::filesystem::weakly_canonical(local_b),
        std::filesystem::weakly_canonical(std::filesystem::current_path()))
        .generic_string();
    std::vector<std::string> files;
    sourcing::collect_source_files_impl({local_root.string()}, {}, {cwd_rel},
                                        files);
    expect_paths(files, {local_b.string()},
                 "exclude is relative to input root not cwd");
    files.clear();
    sourcing::collect_source_files_impl({local_root.string()}, {}, {"sub/b.py"},
                                        files);
    expect_paths(files, {}, "exclude relative to input root");
    files.clear();
    sourcing::collect_source_files_impl({root.string()}, {}, {"sub/b.py"},
                                        files);
    expect_paths(files, {}, "exclude relative to temp input root");
    std::filesystem::remove_all(local_root);
    std::filesystem::remove_all(root);
  }

  {
    if (!ignore::glob_match("a/**/b", "a/b") ||
        !ignore::glob_match("a/**/b", "a/x/b") ||
        !ignore::glob_match("a/**/b", "a/x/y/b") ||
        ignore::glob_match("a/**/b", "a/xb") ||
        ignore::glob_match("a/**/b", "a/b/c")) {
      std::cerr << "Middle double-star glob mismatch\n";
      ok = false;
    }
    auto root = make_temp_dir("glob_mid");
    auto direct = root / "a" / "b.py";
    auto nested = root / "a" / "x" / "y" / "b.py";
    write_temp_file(direct, "def f():\n    return 1\n");
    write_temp_file(nested, "def f():\n    return 1\n");
    std::vector<std::string> files;
    sourcing::collect_source_files_impl({root.string()}, {}, {"a/**/b.py"},
                                        files);
    expect_paths(files, {}, "middle double-star exclude");
    std::filesystem::remove_all(root);
  }

  {
    auto root = make_temp_dir("ignore_patterns");
    write_temp_file(root / ".gitignore",
                    "sub/*.py\n/anchored.py\ndeep/**/x.py\n!sub/keep.py\n");
    auto anchored = root / "anchored.py";
    auto sub_a = root / "sub" / "a.py";
    auto sub_keep = root / "sub" / "keep.py";
    auto deep_x = root / "deep" / "x.py";
    auto deep_nested = root / "deep" / "a" / "b" / "x.py";
    auto deep_y = root / "deep" / "a" / "y.py";
    auto nested_anchored = root / "nested" / "anchored.py";
    auto other = root / "other.py";
    for (const auto& p : {anchored, sub_a, sub_keep, deep_x, deep_nested,
                          deep_y, nested_anchored, other})
      write_temp_file(p, "def f():\n    return 1\n");

    std::vector<std::string> files;
    sourcing::collect_source_files_impl({root.string()}, {}, {}, files);
    expect_paths(files,
                 {sub_keep.string(), deep_y.string(), nested_anchored.string(),
                  other.string()},
                 "slash and anchored ignore patterns");
    std::filesystem::remove_all(root);
  }

  {
    auto base = make_temp_dir("ignore_base");
    auto outside = make_temp_dir("ignore_outside");
    write_temp_file(base / ".gitignore", "*.py\n");
    std::vector<ignore::RulesFile> stack;
    stack.push_back(ignore::load_rules_file(base, base / ".gitignore",
                                            ignore::RuleKind::GitIgnore));
    if (ignore::match_path(stack, base / "in.py", false) !=
          ignore::MatchResult::Ignored ||
        ignore::match_path(stack, outside / "out.py", false) !=
          ignore::MatchResult::None) {
      std::cerr << "Ignore match outside rule base mismatch\n";
      ok = false;
    }
    std::filesystem::remove_all(base);
    std::filesystem::remove_all(outside);
  }

  {
    auto root = make_temp_dir("ignore_symlink");
    write_temp_file(root / "real" / ".gitignore", "sub/*.py\n");
    write_temp_file(root / "real" / "sub" / "a.py", "def f():\n    return 1\n");
    write_temp_file(root / "real" / "sub" / "b.py", "def f():\n    return 1\n");
    write_temp_file(root / "real" / "top.py", "def f():\n    return 1\n");
    std::error_code symlink_ec;
    std::filesystem::create_directory_symlink(root / "real", root / "link",
                                              symlink_ec);
    if (symlink_ec) {
      std::cerr << "Skipping ignore symlink assertions: "
                << symlink_ec.message() << '\n';
    } else {
      std::vector<ignore::RulesFile> stack;
      stack.push_back(ignore::load_rules_file(root / "link",
                                              root / "link" / ".gitignore",
                                              ignore::RuleKind::GitIgnore));
      if (ignore::match_path(stack, root / "link" / "sub" / "a.py", false) !=
            ignore::MatchResult::Ignored ||
          ignore::match_path(stack, root / "real" / "sub" / "b.py", false) !=
            ignore::MatchResult::Ignored ||
          ignore::match_path(stack, root / "real" / "top.py", false) !=
            ignore::MatchResult::None) {
        std::cerr << "Symlinked ignore base mismatch\n";
        ok = false;
      }
      std::error_code file_ec;
      std::filesystem::create_symlink(root / "real" / "sub" / "a.py",
                                      root / "linked_a.py", file_ec);
      if (file_ec) {
        std::cerr << "Skipping symlinked ignore entry assertion: "
                  << file_ec.message() << '\n';
      } else if (ignore::match_path(stack, root / "linked_a.py", false) !=
                 ignore::MatchResult::Ignored) {
        std::cerr << "Symlinked ignore entry mismatch\n";
        ok = false;
      }
    }
    std::filesystem::remove_all(root);
  }

  auto check = [&](bool condition, const char* message) {
    if (condition) return;
    std::cerr << message << '\n';
    ok = false;
  };

  {
    int loads = 0;
    IgnoreStackCache cache(
      [&](const std::filesystem::path&, const std::filesystem::path&) {
        ++loads;
        return std::vector<ignore::RulesFile>{};
      });
    (void)cache.get("x", "sub/deep");
    (void)cache.get("x", "sub/deep");
    check(loads == 1, "ignore stack cache should load once per parent");
    (void)cache.get("x", "sub");
    check(loads == 2, "ignore stack cache should load distinct parents");
    (void)cache.get("x|a", "b");
    (void)cache.get("x", "a|b");
    check(loads == 4, "ignore stack cache keys should not join with |");
  }

  {
    CLI_ARGUMENTS args;
    const RuleSet rules;
    std::vector<std::string> files{"a.py", "b.py"};
    const std::vector<std::string> originals = files;
    TsParser parser(ts_parser_new());
    bool had_failure = false;
    std::vector<FileState> states;
    std::vector<IgnoredRow> ignored;
    std::vector<RemovableRow> removable;
    last_worker_error.clear();
    const bool ok_run =
      analyze_source_files(files, originals, parser.get(), args, false, false,
                           rules, 15, had_failure, states, ignored, removable,
                           capture_worker_error, throw_worker_error);
    check(!ok_run && had_failure && states.empty() && ignored.empty() &&
            removable.empty() &&
            last_worker_error == "Analysis failed: worker boom",
          "worker exception should fail analysis without merging rows");
    had_failure = false;
    last_worker_error.clear();
    const bool unknown_run =
      analyze_source_files(files, originals, parser.get(), args, false, false,
                           rules, 15, had_failure, states, ignored, removable,
                           capture_worker_error, throw_worker_nonstd);
    check(!unknown_run && had_failure && states.empty() &&
            last_worker_error == "Analysis failed with an unknown error",
          "unknown worker exception should fail analysis");
  }

  {
    int dummy = 0;
    std::vector<int*> extras{&dummy};
    std::mutex visited_mutex;
    std::vector<int> visited;
    bool threw = false;
    try {
      run_indexed_workers(4, static_cast<int*>(nullptr), extras,
                          [&](std::size_t index, int*) {
                            {
                              const std::scoped_lock lock(visited_mutex);
                              visited.push_back(static_cast<int>(index));
                            }
                            if (index == 1)
                              throw std::runtime_error("worker boom");
                          });
    } catch (const std::runtime_error&) {
      threw = true;
    }
    std::ranges::sort(visited);
    check(threw && visited == std::vector<int>({0, 1, 2, 3}),
          "worker exception should rethrow after all indices run once");
  }

  {
    int dummy = 0;
    std::vector<int*> extras{&dummy};
    std::atomic<int> calls{0};
    const auto failing_spawn = [](const auto&, int*) -> std::thread {
      throw std::system_error(
        std::make_error_code(std::errc::resource_unavailable_try_again));
    };
    run_indexed_workers_with(
      4, static_cast<int*>(nullptr), extras,
      [&](std::size_t, int*) { calls.fetch_add(1, std::memory_order_relaxed); },
      failing_spawn);
    check(calls.load(std::memory_order_relaxed) == 4,
          "thread creation failure should fall back to the main worker");
  }

  return ok;
}

static unsigned int row_cost(const std::vector<FunctionComplexity>& fns,
                             unsigned int row) {
  unsigned int sum = 0;
  for (const auto& fn : fns)
    for (const auto& line : fn.lines)
      if (line.row == row) sum += line.complexity;
  return sum;
}

static unsigned int module_row_cost(const std::vector<FunctionComplexity>& fns,
                                    unsigned int row) {
  unsigned int sum = 0;
  for (const auto& fn : fns) {
    if (fn.name != "<module>") continue;
    for (const auto& line : fn.lines)
      if (line.row == row) sum += line.complexity;
  }
  return sum;
}

static std::vector<std::pair<std::string, unsigned int>> recursion_cases() {
  return {
    {R"py(def f(n):
    [x for x in n for y in (f := n)]
    return f(n)
)py",
     0},
    {R"py(def g(n):
    return [y for x in n for y in (z := g(x))] + z
)py",
     1},
    {R"py(def g():
    return f()
def f():
    def g():
        return 1
    return g()
)py",
     0},
    {R"py(if X:
    def f():
        return 1
else:
    def f():
        return g()
def g():
    return f()
)py",
     2},
    {R"py(if X:
    class C:
        def m(self):
            return self.m()
else:
    class C:
        def m(self):
            return 1
)py",
     1},
    {R"py(def helper():
    return 0
def f():
    def helper():
        return 1
    class C:
        def m(self):
            return helper()
    return C
)py",
     0},
    {R"py(def f(n):
    return lambda k: f(k)
)py",
     1},
    {R"py(def f(n):
    return lambda k=f(n): k
)py",
     1},
    {R"py(def f(n):
    def inner(x=f(n)):
        return x
    return inner
)py",
     1},
    {R"py(def f(n):
    @f(n)
    def inner():
        pass
    return inner
)py",
     1},
    {R"py(def f(n):
    class K(f(n)):
        pass
    return K
)py",
     1},
    {R"py(def f(n):
    class K: x = f(n)
    return K
)py",
     1},
    {R"py(def f(n):
    return [f(x) for x in range(n)]
)py",
     1},
    {R"py(def f(n):
    return [x for f in f(n)]
)py",
     1},
    {R"py(def f(n):
    return lambda f: f()
)py",
     0},
    {R"py(def f(n):
    return lambda *f: f()
)py",
     0},
    {R"py(def f(n):
    @f
    def inner():
        pass
    return inner
)py",
     0},
    {R"py(class C:
    def m(self):
        return lambda self: self.m()
)py",
     0},
    {R"py(def f(n):
    def inner():
        return f(n)
    return lambda inner: inner()
)py",
     0},
    {R"py(def f(fs):
    return [f(x) for f in fs]
)py",
     0},
    {R"py(def f(fs):
    return {k: f() for k, f in fs}
)py",
     0},
    {R"py(def f(n):
    class K[f](f()):
        pass
    return K
)py",
     0},
    {R"py(def T(n):
    class Box[T]:
        def m(self):
            return T(self)
    return Box.m(None)
)py",
     0},
    {R"py(def g():
    return f()
def f[g]():
    return g()
)py",
     0},
    {R"py(def other():
    return 1
def f():
    other()
    return f()
)py",
     1},
    {R"py(def g():
    return f()
def f():
    class g:
        pass
    return g()
)py",
     0},
    {R"py(def g():
    return f()
def f():
    from m import g
    return g()
)py",
     0},
    {R"py(import a.g as g
def h():
    return g()
def g():
    return h()
)py",
     2},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
class Box[K]:
    item: K
)py",
     1},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
def f():
    global K
)py",
     1},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
class O:
    global K
)py",
     1},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
xs = [K for K in range(3)]
)py",
     1},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
xs = {K: v for K, *v in []}
)py",
     1},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
def f():
    K = 1
    def g():
        nonlocal K
        K = 2
)py",
     1},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
)py",
     1},
    {R"py(class K:
    @classmethod
    def s(cls, n):
        return K.s(n - 1)
)py",
     1},
    {R"py(class K:
    def s(self, n):
        return K.s(self, n - 1)
)py",
     1},
    {R"py(def f():
    class K:
        @staticmethod
        def s(n):
            return K.s(n - 1)
    return K
)py",
     1},
    {R"py(class O:
    from m import K
class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
)py",
     1},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
class K:
    pass
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
K = object()
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
from m import K
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
def K():
    pass
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
for K in []:
    pass
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
class O:
    global K
    K = 1
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
from m import *
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
with open(p) as K:
    pass
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
del K
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
K += 1
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
type K = int
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
K: int = 1
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
xs = [(K := x) for x in []]
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
def f():
    global K
    import K
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
def f():
    global K
    def K():
        pass
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
try:
    pass
except E as K:
    pass
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
match x:
    case [P(a=(1 | {**K}))]:
        pass
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
def f():
    global K
    K = 1
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(K):
        return K.s(1)
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        K = n
        return K.s(1)
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(ks):
        return [K.s(x) for K in ks]
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        class C:
            K = 1
            x = K.s(n)
        return n
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        class C:
            def K(self):
                pass
            x = K.s(n)
        return n
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        class C:
            import K
            x = K.s(n)
        return n
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        def g(x=(K := 1)):
            pass
        return K.s(n - 1)
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        f = lambda x=(K := 1): x
        return K.s(n - 1)
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        class C((K := object)):
            pass
        return K.s(n - 1)
)py",
     0},
    {R"py(def f():
    class K:
        @staticmethod
        def s(n):
            return K.s(n - 1)
    def g():
        nonlocal K
        K = 1
)py",
     0},
    {R"py(class K:
    @staticmethod
    def t(n):
        return K.s(n)
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s[K](n):
        return K.s(n - 1)
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return C.s(n)
class C[K]:
    @staticmethod
    def s(n):
        return K.s(n - 1)
)py",
     0},
    {R"py(class O:
    class K:
        @staticmethod
        def s(n):
            return K.s(n - 1)
)py",
     0},
    {R"py(K = None
class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
)py",
     1},
    {R"py(from m import K
class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
)py",
     1},
    {R"py(def K():
    pass
class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
)py",
     1},
    {R"py(for K in []:
    pass
class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
)py",
     1},
    {R"py(if c:
    K = None
else:
    class K:
        @staticmethod
        def s(n):
            return K.s(n - 1)
)py",
     1},
    {R"py(for x in xs:
    K = None
    class K:
        @staticmethod
        def s(n):
            return K.s(n - 1)
)py",
     1},
    {R"py(K = None
class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
K = None
)py",
     0},
    {R"py(from m import *
class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
)py",
     0},
    {R"py(for x in xs:
    class K:
        @staticmethod
        def s(n):
            return K.s(n - 1)
    K = None
)py",
     0},
    {R"py(K = None
class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
class K:
    pass
)py",
     0},
    {R"py(def f():
    K = None
    class K:
        x = K.s(1)
        @staticmethod
        def s(n):
            return f()
)py",
     0},
    {R"py(def f():
    class K:
        x = K.s(1)
        @staticmethod
        def s(n):
            return f()
)py",
     0},
    {R"py(def f():
    K = None
    @d(K.s(1))
    class K:
        @staticmethod
        def s(n):
            return f()
)py",
     0},
    {R"py(def f():
    K = None
    class K(K.s(1)):
        @staticmethod
        def s(n):
            return f()
)py",
     0},
    {R"py(def f():
    K = None
    class K:
        class C:
            x = K.s(1)
        @staticmethod
        def s(n):
            return f()
)py",
     0},
    {R"py(def f():
    K = None
    class K:
        x = [K.s(i) for i in r]
        @staticmethod
        def s(n):
            return f()
)py",
     0},
    {R"py(def f():
    class K:
        g = lambda: K.s(1)
        @staticmethod
        def s(n):
            return f()
    return K
)py",
     2},
    {R"py(class C:
    @staticmethod
    def m():
        return f()
def f():
    class K:
        class C:
            x = C.m()
)py",
     2},
    {R"py(class C:
    @staticmethod
    def m():
        return f()
def f():
    class K:
        class C(C.m()):
            pass
)py",
     2},
    {R"py(def f(n):
    class C:
        x = f(n)
        f = 1
    return C
)py",
     1},
    {R"py(def f(n):
    class C:
        f = 1
        x = f(n)
    return C
)py",
     0},
    {R"py(def f(n):
    class C:
        f = f(n)
    return C
)py",
     1},
    {R"py(def f(n):
    class C:
        if n:
            f = 1
        x = f(n)
    return C
)py",
     1},
    {R"py(def f(n):
    class C:
        f = 1
        del f
        x = f(n)
    return C
)py",
     1},
    {R"py(def outer():
    def f(n):
        class C:
            x = f(n)
            f = 1
        return C
    return f
)py",
     0},
    {R"py(def f(n):
    class C:
        def g(x):
            return f(x)
        y = g(n)
    return C
)py",
     2},
    {R"py(def f(f):
    return f()
)py",
     0},
    {R"py(def g(n):
    g = n
    return g()
)py",
     0},
    {R"py(def f(n):
    if (f := n):
        return f()
)py",
     1},
    {R"py(def f(n):
    for f in n:
        f()
)py",
     1},
    {R"py(def f(n):
    with n as f:
        return f()
)py",
     0},
    {R"py(def f(n):
    try:
        pass
    except E as f:
        f()
)py",
     1},
    {R"py(def f(n):
    match n:
        case [f]:
            f()
)py",
     1},
    {R"py(def f(n):
    del f
    return f()
)py",
     0},
    {R"py(def f(n):
    type f = int
    return f()
)py",
     0},
    {R"py(def f(n):
    import f
    return f()
)py",
     0},
    {R"py(def f(n):
    f += 1
    return f()
)py",
     0},
    {R"py(def f(n):
    f: int = n
    return f()
)py",
     0},
    {R"py(def f(n):
    f: int
    return f()
)py",
     0},
    {R"py(def f(n):
    class f:
        pass
    return f()
)py",
     0},
    {R"py(def f(n):
    def outer(f):
        def g(m):
            return f(m)
        return g(f)
    return outer(n)
)py",
     0},
    {R"py(def f(n):
    return f()
f = wrap(f)
)py",
     0},
    {R"py(def f(n):
    return f()
for f in []:
    pass
)py",
     0},
    {R"py(def f(n):
    return f()
def h():
    global f
    f = 1
)py",
     0},
    {R"py(def outer():
    def f(n):
        return f()
    def h():
        nonlocal f
        f = 1
    return f
)py",
     0},
    {R"py(def outer():
    def f(n):
        return f()
    f = wrap(f)
    return f
)py",
     0},
    {R"py(def f(n):
    return f()
class f:
    pass
)py",
     0},
    {R"py(if X:
    def f(n):
        return f()
else:
    pass
f = 1
)py",
     0},
    {R"py(try:
    def f(n):
        return f()
    g()
except E:
    f = 1
)py",
     0},
    {R"py(for x in xs:
    def f(n):
        return f()
else:
    f = 1
)py",
     0},
    {R"py(def g():
    return f()
def f():
    g = 1
    return g()
)py",
     0},
    {R"py(def g():
    return f()
def f():
    def h():
        return g()
    g = 1
    return h()
)py",
     0},
    {R"py(f = 1
def f(n):
    return f()
)py",
     1},
    {R"py(from m import f
def f(n):
    return f()
)py",
     1},
    {R"py(def f(n):
    return f()
f.cache = {}
)py",
     1},
    {R"py(@d(f := 1)
def f(n):
    return f()
)py",
     1},
    {R"py(def outer(f):
    def f(n):
        return f()
    return f
)py",
     1},
    {R"py(if X:
    f = 1
    def f(n):
        return f()
)py",
     1},
    {R"py(class f:
    pass
def f(n):
    return f()
)py",
     1},
    {R"py(def f(n=(f := 1)):
    return f()
)py",
     1},
    {R"py(try:
    f = 1
except E:
    def f(n):
        return f()
)py",
     1},
    {R"py(for x in xs:
    f = 1
else:
    def f(n):
        return f()
)py",
     1},
    {R"py(for x in (f := xs):
    def f(n):
        return f()
)py",
     1},
    {R"py(while (f := X):
    pass
else:
    def f(n):
        return f()
)py",
     1},
    {R"py(def h():
    global g
    return g
def f(n):
    return f()
)py",
     1},
    {R"py(def f(n):
    return f(n)
f = 1
def f(n):
    return f(n)
)py",
     1},
    {R"py(for x in xs:
    f = 1
    def f(n):
        return f()
)py",
     1},
    {R"py(for f in xs:
    def f(n):
        return f()
)py",
     1},
    {R"py(for x in xs:
    f = 1
    for y in ys:
        break
    def f(n):
        return f()
)py",
     1},
    {R"py(for x in xs:
    if c:
        f = 1
        def f(n):
            return f()
)py",
     1},
    {R"py(def f(n):
    return f()
f: int
)py",
     1},
    {R"py(def outer():
    def f(n):
        return f()
    f: int
    return f
)py",
     1},
    {R"py(for x in xs:
    K = None
    if c:
        break
    class K:
        @staticmethod
        def s(n):
            return K.s(n - 1)
)py",
     0},
    {R"py(while X:
    if Y:
        f = 1
    else:
        def f(n):
            return f()
)py",
     0},
    {R"py(for x in xs:
    f = 1
    if c:
        break
    def f(n):
        return f()
)py",
     0},
    {R"py(for x in xs:
    f = 1
    if c:
        continue
    def f(n):
        return f()
)py",
     0},
    {R"py(for x in xs:
    f = 1
    if c:
        def f(n):
            return f()
)py",
     0},
    {R"py(try:
    for x in xs:
        f = 1
        g()
        def f(n):
            return f()
except E:
    pass
)py",
     0},
    {R"py(with m:
    for x in xs:
        f = 1
        def f(n):
            return f()
)py",
     0},
    {R"py(for x in xs:
    try:
        f = 1
        def f(n):
            return f()
    except E:
        pass
)py",
     0},
    {R"py(while (f := g()):
    def f(n):
        return f()
)py",
     0},
    {R"py(if X:
    def f(n):
        return f()
elif (f := Y):
    pass
else:
    f = 1
)py",
     1},
    {R"py(match x:
    case 1:
        def f(n):
            return f()
    case f:
        pass
)py",
     1},
    {R"py(try:
    def f(n):
        return f()
except E:
    f = 1
)py",
     1},
    {R"py(for f in xs:
    def f(n):
        return f()
)py",
     1},
    {R"py(for f in xs:
    if c:
        break
    def f(n):
        return f()
)py",
     0},
    {R"py(for x in xs:
    f = 1
    match x:
        case 1:
            def f(n):
                return f()
)py",
     0},
    {R"py(for x in xs:
    match x:
        case 1:
            f = 1
            def f(n):
                return f()
)py",
     1},
    {R"py(for x in xs:
    f = 1
    for y in ys:
        break
    def f(n):
        return f()
)py",
     1},
    {R"py(try:
    def f(n):
        return f()
    g()
except E:
    f = 1
)py",
     0},
    {R"py(if X:
    class K:
        @staticmethod
        def s(n):
            return K.s(n - 1)
else:
    K = None
)py",
     1},
    {R"py(for x in xs:
    if a:
        def f(n):
            return f()
    elif (f := b):
        pass
)py",
     0},
    {R"py(class C:
    for x in xs:
        f = 1
        def f(self):
            return f()
)py",
     0},
    {R"py(def outer():
    class C:
        if a:
            f = 1
        else:
            def f(self):
                return f()
)py",
     2},
  };
}

static std::vector<std::tuple<std::string, Language, unsigned int>>
c_recursion_cases() {
  return {
    {R"src(int f(int n) {
  {
    int f = 1;
  }
  return f(n - 1);
}
)src",
     Language::C, 1},
    {R"src(int f(int n) {
  int r = f(n - 1);
  int f = 0;
  return r + f;
}
)src",
     Language::C, 1},
    {R"src(int f(int n) {
  int f = 0;
  {
    return f(n);
  }
}
)src",
     Language::C, 0},
    {R"src(int f(int n) {
  for (int f = 0; f < n; f++) {
    f(1);
  }
  return 0;
}
)src",
     Language::C, 1},
    {R"src(int f(int n) {
  for (int f = 0; f < n; f++) {
  }
  return f(n - 1);
}
)src",
     Language::C, 2},
    {R"src(int f(int n) {
  int f = f(1);
  return f;
}
)src",
     Language::C, 0},
    {R"src(#ifdef X
int f(int n) { return n; }
#else
int f(double x) { return f(1); }
#endif
)src",
     Language::C, 5},
    {R"src(int f(int f) { return f(1); }
)src",
     Language::C, 0},
    {R"src(int f(int n) {
  auto g = [](auto f) { return f(1); };
  return g(n);
}
)src",
     Language::Cpp, 0},
    {R"src(int f(int n) {
  auto g = []() { int f = 0; return f; };
  return f(n - 1) + g();
}
)src",
     Language::Cpp, 1},
    {R"src(int f(int n) {
  if (int f = n) {
    return f;
  } else {
    return f(1);
  }
}
)src",
     Language::Cpp, 2},
    {R"src(int f(int n) { return n; }
int f(double x) { return f(1); }
)src",
     Language::Cpp, 0},
    {R"src(int f(int n) { return n; }
int f(double x) { return f(1.0); }
)src",
     Language::Cpp, 1},
    {R"src(int f(int n) { return n; }
int f(double x) { return f(-1); }
)src",
     Language::Cpp, 0},
    {R"src(int f(int a, double b) { return a; }
int f(double a, int b) {
  int x = 0;
  return f(1, x);
}
)src",
     Language::Cpp, 1},
    {R"src(long f(long n) { return n; }
template <class T>
T f(T x) {
  return f(1);
}
)src",
     Language::Cpp, 1},
    {R"src(int f(int g(int)) { return 0; }
int f(double x) { return f(1); }
)src",
     Language::Cpp, 1},
    {R"src(int f(int n) { return n; }
int f(double x) { return f(- 1); }
)src",
     Language::Cpp, 0},
    {R"src(int f(int g(int f)) { return f(1); }
)src",
     Language::Cpp, 1},
    {R"src(int f(int n) {
  int (*fp)(int f) = 0;
  return f(n - 1);
}
)src",
     Language::C, 1},
  };
}

struct RuleCase {
  std::string path;
  Language lang;
  std::map<std::string, unsigned int> functions;
};

static std::vector<std::pair<std::string, unsigned int>>
rust_recursion_cases() {
  return {
    {R"rs(fn f(n: i32) -> i32 {
  f(n - 1)
}
)rs",
     1},
    {R"rs(fn a() { b(); }
fn b() { a(); }
)rs",
     2},
    {R"rs(struct S;
impl S { fn m(&self) { self.m(); } }
)rs",
     1},
    {R"rs(struct T;
impl T { fn m() { Self::m(); } }
)rs",
     1},
    {R"rs(struct U;
impl U { fn m() { U::m(); } }
)rs",
     1},
    {R"rs(fn f(f: i32) { f(); }
)rs",
     0},
    {R"rs(fn f() { let f = 1; f(); }
)rs",
     0},
    {R"rs(fn f() { let f = f(1); }
)rs",
     1},
    {R"rs(fn f() { { let f = 1; } f(); }
)rs",
     1},
    {R"rs(struct A; struct B;
impl A { fn a(&self) { self.b(); } }
impl B { fn b(&self) { self.b(); } }
)rs",
     1},
    {R"rs(trait T { fn d() { Self::d(); } }
)rs",
     1},
    {R"rs(fn f() { let g = || f(); g(); }
)rs",
     1},
    {R"rs(fn f() { fn inner() { inner(); } inner(); }
)rs",
     1},
    {R"rs(mod m { fn x() { x(); } }
)rs",
     1},
    {R"rs(struct S; trait A { fn m(&self); } trait B { fn m(&self); }
impl A for S { fn m(&self) {} }
impl B for S { fn m(&self) { self.m(); } }
)rs",
     0},
  };
}

static std::vector<RuleCase> rule_cases() {
  const std::map<std::string, unsigned int> shared = {
    {"r_if", 1},
    {"r_else_if", 2},
    {"r_else", 2},
    {"r_nest_in_else", 4},
    {"r_for", 3},
    {"r_while", 1},
    {"r_switch", 3},
    {"r_ternary", 1},
    {"r_ternary_nested", 3},
    {"r_bool_seq", 2},
    {"r_not", 1},
    {"r_recursion", 1},
    {"r_break_continue", 3},
  };
  auto with = [&](std::map<std::string, unsigned int> extra) {
    extra.insert(shared.begin(), shared.end());
    return extra;
  };
  const auto js_ts = with({
    {"r_do_while", 1},
    {"r_case_bool", 2},
    {"r_try_catch_finally", 5},
    {"r_arrow_nesting", 2},
    {"r_nested_function", 2},
    {"K::m", 1},
    {"r_unbraced_nested_if", 3},
    {"r_unbraced_loop_body", 3},
    {"r_local_class", 2},
    {"r_object_method", 2},
    {"r_arrow_in_declaration", 2},
    {"r_bool_in_declaration", 1},
    {"r_labeled_continue", 4},
    {"r_labeled_break", 4},
    {"r_labeled_block_break", 2},
    {"r_obj::m", 1},
    {"r_obj::a", 1},
    {"RField::h", 1},
    {"RExpr::m", 1},
    {"ROuter::Inner::n", 1},
    {"r_in_module_if", 1},
    {"r_in_module_try", 1},
    {"RAsg::m", 1},
    {"RAsg2::p::n", 1},
    {"r_in_module_else", 1},
    {"r_in_module_for", 1},
    {"r_in_module_for_in", 1},
    {"r_in_module_while", 1},
    {"r_in_module_do", 1},
    {"r_in_module_case", 1},
    {"r_in_module_catch", 1},
    {"r_in_module_finally", 1},
    {"r_in_module_label", 1},
    {"r_gen", 1},
    {"r_assignment_outer", 2},
    {"r_non_declarative_outer", 3},
    {"r_declarative_inner", 1},
    {"r_declarative_class", 1},
    {"r_declarative_siblings", 2},
    {"r_return_outer", 2},
    {"r_declarative_arrow", 2},
    {"r_declarative_expr", 2},
    {"RDeclMethod::m", 2},
  });
  auto ts = js_ts;
  ts.insert({
    {"r_case_bool", 2},
    {"RAbs::m", 1},
    {"RAbsRec::m", 2},
    {"RNs::f", 1},
    {"RNs2::K::m", 1},
    {"RA::RB::g", 1},
    {"RBlockNs::f", 1},
    {"r_declarative_ts_decls", 1},
  });
  auto rust = with({
    {"r_loop", 1},
    {"r_if_expr", 2},
    {"r_if_expr_nested", 5},
    {"r_labeled_break", 4},
    {"r_labeled_continue", 4},
    {"r_labeled_block", 2},
    {"r_if_let_bool", 2},
    {"r_if_let_chain_change", 3},
    {"r_while_let", 3},
    {"r_match_guard_bool", 2},
    {"r_match_guard_chain", 3},
    {"r_match_value", 1},
    {"r_let_else", 1},
    {"r_let_else_nested", 3},
    {"r_closure_nesting", 2},
    {"r_async_block_nesting", 2},
    {"r_unsafe_block_plain", 1},
    {"r_nested_function", 2},
    {"r_try_question", 0},
    {"r_bool_in_declaration", 1},
    {"r_async_fn", 1},
    {"K::m", 1},
    {"T::d", 1},
    {"S2::u", 1},
    {"mm::h", 1},
    {"G::g", 1},
    {"r_gen_block_nesting", 2},
    {"r_const_block_plain", 2},
    {"r_try_block_plain", 2},
    {"r_macro_zero", 0},
  });
  rust.erase("r_ternary");
  rust.erase("r_ternary_nested");
  return {
    {.path = "tests/src/python/test_rules.py",
     .lang = Language::Python,
     .functions = with({
       {"r_except_star", 4},
       {"r_try_catch_finally", 5},
       {"r_lambda_nesting", 2},
       {"r_nested_function", 2},
       {"r_with", 1},
       {"r_loop_else", 2},
       {"K::m", 1},
     })},
    {.path = "tests/src/javascript/test_rules.js",
     .lang = Language::JavaScript,
     .functions = js_ts},
    {.path = "tests/src/javascript/test_rules_default.js",
     .lang = Language::JavaScript,
     .functions = {{"default", 1}}},
    {.path = "tests/src/javascript/test_rules_cjs.js",
     .lang = Language::JavaScript,
     .functions = {{"module::exports::m", 1}, {"exports::f", 1}}},
    {.path = "tests/src/typescript/test_rules.ts",
     .lang = Language::TypeScript,
     .functions = ts},
    {.path = "tests/src/typescript/test_rules_units.tsx",
     .lang = Language::TypeScript,
     .functions = {{"r_tsx_obj::m", 1}, {"RTsxField::h", 1}}},
    {.path = "tests/src/c/test_rules.c",
     .lang = Language::C,
     .functions = with({
       {"r_do_while", 1},
       {"r_case_bool", 2},
       {"r_labeled_while", 1},
       {"r_bool_in_declaration", 1},
       {"r_goto", 2},
       {"r_ifdef", 3},
       {"r_if_else_directive", 6},
       {"r_elif_bool", 7},
       {"r_if_directive_bool", 5},
       {"r_elifdef", 6},
       {"r_seh_except", 3},
       {"r_seh_finally", 2},
       {"r_seh_leave", 2},
       {"r_preproc_if_function", 3},
       {"r_preproc_ifdef_function", 3},
       {"r_preproc_nested_function", 6},
       {"r_preproc_branch_a", 6},
       {"r_preproc_branch_b", 6},
       {"r_preproc_branch_else", 6},
       {"r_preproc_if_with_else", 4},
     })},
    {.path = "tests/src/c/test_preproc_guard_rules.c",
     .lang = Language::C,
     .functions =
       {
         {"r_guarded_function", 1},
         {"r_guarded_inner_function", 3},
       }},
    {.path = "tests/src/cpp/test_rules.cpp",
     .lang = Language::Cpp,
     .functions = with({
       {"r_do_while", 1},
       {"r_case_bool", 2},
       {"r_try_catch", 4},
       {"r_lambda_nesting", 2},
       {"r_range_for", 3},
       {"K::m", 1},
       {"r_labeled_while", 1},
       {"r_bool_in_declaration", 1},
       {"r_local_struct", 2},
       {"r_lambda_in_ternary", 4},
       {"r_goto", 2},
       {"P::m", 3},
       {"r_seh_except", 3},
       {"r_seh_finally", 2},
       {"r_seh_leave", 2},
       {"r_preproc_if_function", 3},
       {"r_preproc_ifdef_function", 3},
       {"r_preproc_nested_function", 6},
       {"r_preproc_branch_a", 6},
       {"r_preproc_branch_b", 6},
       {"r_preproc_branch_else", 6},
       {"r_preproc_if_with_else", 4},
       {"Ctor::Ctor", 1},
       {"CtorDerived::CtorDerived", 3},
       {"r_function_try_block", 4},
       {"CtorTry::CtorTry", 5},
     })},
    {.path = "tests/src/cpp/test_preproc_guard_rules.cpp",
     .lang = Language::Cpp,
     .functions =
       {
         {"r_guarded_function", 1},
         {"r_guarded_inner_function", 3},
       }},
    {.path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .functions = rust},
  };
}

struct ModuleCase {
  std::string path;
  Language lang;
  unsigned int plain_module;
  unsigned int script_module;
  unsigned int plain_total;
  unsigned int script_total;
  std::vector<std::pair<unsigned int, unsigned int>> script_lines;
};

static std::vector<ModuleCase> module_cases() {
  return {
    {.path = "tests/src/python/test_module.py",
     .lang = Language::Python,
     .plain_module = 5,
     .script_module = 6,
     .plain_total = 6,
     .script_total = 7,
     .script_lines = {{0, 2}, {3, 1}, {4, 1}, {8, 1}, {9, 1}}},
    {.path = "tests/src/javascript/test_module.js",
     .lang = Language::JavaScript,
     .plain_module = 3,
     .script_module = 3,
     .plain_total = 4,
     .script_total = 4,
     .script_lines = {{0, 2}, {3, 1}}},
    {.path = "tests/src/typescript/test_module.ts",
     .lang = Language::TypeScript,
     .plain_module = 3,
     .script_module = 4,
     .plain_total = 5,
     .script_total = 6,
     .script_lines = {{0, 1}, {7, 1}, {8, 1}, {13, 1}}},
    {.path = "tests/src/c/test_module.c",
     .lang = Language::C,
     .plain_module = 2,
     .script_module = 2,
     .plain_total = 3,
     .script_total = 3,
     .script_lines = {{0, 2}}},
    {.path = "tests/src/cpp/test_module.cpp",
     .lang = Language::Cpp,
     .plain_module = 6,
     .script_module = 6,
     .plain_total = 9,
     .script_total = 9,
     .script_lines = {{2, 1}, {11, 1}, {13, 2}, {14, 2}}},
    {.path = "tests/src/c/test_include_guard.c",
     .lang = Language::C,
     .plain_module = 1,
     .script_module = 1,
     .plain_total = 1,
     .script_total = 1,
     .script_lines = {{2, 1}}},
    {.path = "tests/src/cpp/test_include_guard.cpp",
     .lang = Language::Cpp,
     .plain_module = 1,
     .script_module = 1,
     .plain_total = 1,
     .script_total = 1,
     .script_lines = {{2, 1}}},
    {.path = "tests/src/rust/test_module.rs",
     .lang = Language::Rust,
     .plain_module = 3,
     .script_module = 7,
     .plain_total = 4,
     .script_total = 8,
     .script_lines = {{0, 1}, {1, 1}, {4, 1}, {10, 2}, {14, 2}}},
  };
}

struct CoverageCase {
  std::string_view lang;
  std::vector<std::string_view> node_types;
  std::vector<std::string_view> roots;
  std::vector<std::string_view> extra_types;
  std::vector<std::string_view> extra_prefixes;
  std::vector<std::string_view> mapped;
  std::vector<std::string_view> no_score;
};

static std::vector<CoverageCase> coverage_cases() {
  return {
    {.lang = "python",
     .node_types = {COGNITY_NODE_TYPES_PYTHON},
     .roots = {"_compound_statement", "_simple_statement"},
     .extra_types = {"except_clause", "elif_clause", "else_clause",
                     "finally_clause", "case_clause", "if_clause",
                     "for_in_clause", "with_clause"},
     .mapped = {"if_statement",         "for_statement",
                "while_statement",      "match_statement",
                "try_statement",        "with_statement",
                "return_statement",     "raise_statement",
                "assert_statement",     "delete_statement",
                "expression_statement", "function_definition",
                "class_definition",     "decorated_definition",
                "except_clause",        "elif_clause",
                "else_clause",          "finally_clause",
                "case_clause",          "if_clause",
                "for_in_clause",        "with_clause"},
     .no_score = {"break_statement", "continue_statement", "pass_statement",
                  "import_statement", "import_from_statement",
                  "future_import_statement", "global_statement",
                  "nonlocal_statement", "exec_statement", "print_statement",
                  "type_alias_statement"}},
    {.lang = "javascript",
     .node_types = {COGNITY_NODE_TYPES_JAVASCRIPT},
     .roots = {"statement"},
     .extra_types = {"catch_clause", "finally_clause", "switch_case",
                     "switch_default", "else_clause"},
     .mapped = {"if_statement",
                "for_statement",
                "for_in_statement",
                "while_statement",
                "do_statement",
                "switch_statement",
                "try_statement",
                "statement_block",
                "expression_statement",
                "return_statement",
                "throw_statement",
                "break_statement",
                "continue_statement",
                "labeled_statement",
                "with_statement",
                "function_declaration",
                "generator_function_declaration",
                "class_declaration",
                "lexical_declaration",
                "variable_declaration",
                "export_statement",
                "catch_clause",
                "finally_clause",
                "switch_case",
                "switch_default",
                "else_clause"},
     .no_score = {"debugger_statement", "empty_statement", "import_statement"}},
    {.lang = "typescript",
     .node_types = {COGNITY_NODE_TYPES_TYPESCRIPT, COGNITY_NODE_TYPES_TSX},
     .roots = {"statement"},
     .extra_types = {"catch_clause", "finally_clause", "switch_case",
                     "switch_default", "else_clause"},
     .mapped = {"if_statement",
                "for_statement",
                "for_in_statement",
                "while_statement",
                "do_statement",
                "switch_statement",
                "try_statement",
                "statement_block",
                "expression_statement",
                "return_statement",
                "throw_statement",
                "break_statement",
                "continue_statement",
                "labeled_statement",
                "with_statement",
                "function_declaration",
                "generator_function_declaration",
                "class_declaration",
                "abstract_class_declaration",
                "lexical_declaration",
                "variable_declaration",
                "export_statement",
                "internal_module",
                "module",
                "catch_clause",
                "finally_clause",
                "switch_case",
                "switch_default",
                "else_clause"},
     .no_score = {"debugger_statement", "empty_statement", "import_statement",
                  "import_alias", "ambient_declaration", "enum_declaration",
                  "interface_declaration", "type_alias_declaration",
                  "function_signature"}},
    {.lang = "c",
     .node_types = {COGNITY_NODE_TYPES_C},
     .roots = {"statement"},
     .extra_types = {"else_clause", "seh_except_clause", "seh_finally_clause"},
     .extra_prefixes = {"preproc_"},
     .mapped = {"if_statement", "for_statement", "while_statement",
                "do_statement", "switch_statement", "case_statement",
                "compound_statement", "expression_statement", "goto_statement",
                "seh_try_statement", "seh_leave_statement", "preproc_if",
                "preproc_ifdef", "preproc_elif", "preproc_elifdef",
                "preproc_else", "else_clause", "seh_except_clause",
                "seh_finally_clause"},
     .no_score = {"break_statement", "continue_statement", "return_statement",
                  "labeled_statement", "attributed_statement", "preproc_arg",
                  "preproc_call", "preproc_def", "preproc_defined",
                  "preproc_directive", "preproc_function_def",
                  "preproc_include", "preproc_params"}},
    {.lang = "cpp",
     .node_types = {COGNITY_NODE_TYPES_CPP},
     .roots = {"statement"},
     .extra_types = {"else_clause", "catch_clause", "seh_except_clause",
                     "seh_finally_clause"},
     .extra_prefixes = {"preproc_"},
     .mapped = {"if_statement",         "for_statement",   "for_range_loop",
                "while_statement",      "do_statement",    "switch_statement",
                "case_statement",       "try_statement",   "compound_statement",
                "expression_statement", "goto_statement",  "seh_try_statement",
                "seh_leave_statement",  "preproc_if",      "preproc_ifdef",
                "preproc_elif",         "preproc_elifdef", "preproc_else",
                "else_clause",          "catch_clause",    "seh_except_clause",
                "seh_finally_clause"},
     .no_score = {"break_statement", "continue_statement", "return_statement",
                  "throw_statement", "labeled_statement",
                  "attributed_statement", "co_return_statement",
                  "co_yield_statement", "preproc_arg", "preproc_call",
                  "preproc_def", "preproc_defined", "preproc_directive",
                  "preproc_function_def", "preproc_include", "preproc_params"}},
    {.lang = "rust",
     .node_types = {COGNITY_NODE_TYPES_RUST},
     .roots = {"_declaration_statement", "_expression"},
     .extra_types = {"else_clause", "match_arm", "match_pattern",
                     "let_condition", "let_chain", "expression_statement"},
     .mapped = {"const_item",
                "enum_item",
                "function_item",
                "impl_item",
                "let_declaration",
                "mod_item",
                "static_item",
                "trait_item",
                "async_block",
                "binary_expression",
                "block",
                "break_expression",
                "closure_expression",
                "const_block",
                "continue_expression",
                "for_expression",
                "gen_block",
                "if_expression",
                "loop_expression",
                "match_expression",
                "parenthesized_expression",
                "try_block",
                "unsafe_block",
                "while_expression",
                "else_clause",
                "match_arm",
                "expression_statement",
                "let_chain"},
     .no_score = {"associated_type",
                  "attribute_item",
                  "empty_statement",
                  "extern_crate_declaration",
                  "foreign_mod_item",
                  "function_signature_item",
                  "inner_attribute_item",
                  "macro_definition",
                  "macro_invocation",
                  "struct_item",
                  "type_item",
                  "union_item",
                  "use_declaration",
                  "array_expression",
                  "assignment_expression",
                  "await_expression",
                  "boolean_literal",
                  "call_expression",
                  "char_literal",
                  "compound_assignment_expr",
                  "field_expression",
                  "float_literal",
                  "generic_function",
                  "identifier",
                  "index_expression",
                  "integer_literal",
                  "metavariable",
                  "range_expression",
                  "raw_string_literal",
                  "reference_expression",
                  "return_expression",
                  "scoped_identifier",
                  "self",
                  "string_literal",
                  "struct_expression",
                  "try_expression",
                  "tuple_expression",
                  "type_cast_expression",
                  "unary_expression",
                  "unit_expression",
                  "yield_expression",
                  "match_pattern",
                  "let_condition"}},
  };
}

struct ConstructCase {
  std::string_view label;
  std::string path;
  Language lang;
  std::string_view function;
  unsigned int complexity;
};

static std::vector<ConstructCase> construct_cases() {
  return {
    {.label = "python except* handler",
     .path = "tests/src/python/test_rules.py",
     .lang = Language::Python,
     .function = "r_except_star",
     .complexity = 4},
    {.label = "python decorated definition header",
     .path = "tests/src/python/test_module.py",
     .lang = Language::Python,
     .function = "f",
     .complexity = 1},
    {.label = "javascript case label boolean",
     .path = "tests/src/javascript/test_rules.js",
     .lang = Language::JavaScript,
     .function = "r_case_bool",
     .complexity = 2},
    {.label = "javascript default argument header",
     .path = "tests/src/javascript/test_module.js",
     .lang = Language::JavaScript,
     .function = "f",
     .complexity = 1},
    {.label = "typescript case label boolean",
     .path = "tests/src/typescript/test_rules.ts",
     .lang = Language::TypeScript,
     .function = "r_case_bool",
     .complexity = 2},
    {.label = "typescript method decorator and default header",
     .path = "tests/src/typescript/test_module.ts",
     .lang = Language::TypeScript,
     .function = "C::m",
     .complexity = 1},
    {.label = "c case label boolean",
     .path = "tests/src/c/test_rules.c",
     .lang = Language::C,
     .function = "r_case_bool",
     .complexity = 2},
    {.label = "c preprocessor function wrapper",
     .path = "tests/src/c/test_rules.c",
     .lang = Language::C,
     .function = "r_preproc_if_function",
     .complexity = 3},
    {.label = "cpp case label boolean",
     .path = "tests/src/cpp/test_rules.cpp",
     .lang = Language::Cpp,
     .function = "r_case_bool",
     .complexity = 2},
    {.label = "cpp preprocessor function wrapper",
     .path = "tests/src/cpp/test_rules.cpp",
     .lang = Language::Cpp,
     .function = "r_preproc_if_function",
     .complexity = 3},
    {.label = "cpp constructor initializer",
     .path = "tests/src/cpp/test_rules.cpp",
     .lang = Language::Cpp,
     .function = "Ctor::Ctor",
     .complexity = 1},
    {.label = "cpp function try block",
     .path = "tests/src/cpp/test_rules.cpp",
     .lang = Language::Cpp,
     .function = "r_function_try_block",
     .complexity = 4},
    {.label = "rust if-let boolean chain",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "r_if_let_bool",
     .complexity = 2},
    {.label = "rust if-let chain operator change",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "r_if_let_chain_change",
     .complexity = 3},
    {.label = "rust match guard boolean",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "r_match_guard_bool",
     .complexity = 2},
    {.label = "rust match guard operator change",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "r_match_guard_chain",
     .complexity = 3},
    {.label = "rust let-else block",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "r_let_else",
     .complexity = 1},
    {.label = "rust nested let-else block",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "r_let_else_nested",
     .complexity = 3},
    {.label = "rust closure nesting",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "r_closure_nesting",
     .complexity = 2},
    {.label = "rust async block nesting",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "r_async_block_nesting",
     .complexity = 2},
    {.label = "rust nested function",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "r_nested_function",
     .complexity = 2},
    {.label = "rust labeled break",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "r_labeled_break",
     .complexity = 4},
    {.label = "rust labeled block",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "r_labeled_block",
     .complexity = 2},
    {.label = "rust question operator",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "r_try_question",
     .complexity = 0},
    {.label = "rust impl method name",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "K::m",
     .complexity = 1},
    {.label = "rust trait default name",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "T::d",
     .complexity = 1},
    {.label = "rust trait impl name",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "S2::u",
     .complexity = 1},
    {.label = "rust module function name",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "mm::h",
     .complexity = 1},
    {.label = "rust generic impl name",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "G::g",
     .complexity = 1},
    {.label = "rust gen block nesting",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "r_gen_block_nesting",
     .complexity = 2},
    {.label = "rust const block plain",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "r_const_block_plain",
     .complexity = 2},
    {.label = "rust try block plain",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "r_try_block_plain",
     .complexity = 2},
    {.label = "rust macro zero",
     .path = "tests/src/rust/test_rules.rs",
     .lang = Language::Rust,
     .function = "r_macro_zero",
     .complexity = 0},
  };
}

static bool check_constructs() {
  bool ok = true;
  for (const auto& cc : construct_cases()) {
    try {
      auto fns = analyze_file(cc.path, cc.lang);
      bool found = false;
      for (const auto& fn : fns) {
        if (fn.name != cc.function) continue;
        found = true;
        if (fn.complexity != cc.complexity) {
          std::cerr << "Construct coverage " << cc.label << ": expected "
                    << cc.complexity << ", got " << fn.complexity << "\n";
          ok = false;
        }
      }
      if (!found) {
        std::cerr << "Construct coverage " << cc.label << ": missing function "
                  << cc.function << "\n";
        ok = false;
      }
    } catch (const std::exception&) {
      std::cerr << "Construct coverage " << cc.label
                << ": fixture failed to analyze\n";
      ok = false;
    }
  }
  return ok;
}

static bool grammar_statements(std::string_view path, const CoverageCase& cc,
                               std::set<std::string>& out,
                               std::set<std::string>& available) {
  std::ifstream ifs{std::filesystem::path(path)};
  if (!ifs) return false;
  std::map<std::string, std::vector<std::string>> subtypes;
  try {
    nlohmann::json doc = nlohmann::json::parse(ifs);
    if (!doc.is_array()) return false;
    for (const auto& node : doc) {
      auto ty = node.value("type", "");
      available.insert(ty);
      if (!node.contains("subtypes")) continue;
      auto& subs = subtypes[ty];
      for (const auto& sub : node["subtypes"])
        subs.push_back(sub.value("type", ""));
    }
  } catch (const nlohmann::json::exception&) {
    return false;
  }
  std::vector<std::string> stack(cc.roots.begin(), cc.roots.end());
  while (!stack.empty()) {
    std::string ty = std::move(stack.back());
    stack.pop_back();
    auto it = subtypes.find(ty);
    if (it == subtypes.end()) {
      out.insert(ty);
      continue;
    }
    stack.insert(stack.end(), it->second.begin(), it->second.end());
  }
  for (std::string_view extra : cc.extra_types)
    if (available.contains(std::string(extra))) out.insert(std::string(extra));
  for (std::string_view prefix : cc.extra_prefixes)
    for (const auto& ty : available)
      if (ty.starts_with(prefix)) out.insert(ty);
  return true;
}

static bool check_coverage(const CoverageCase& cc) {
  bool ok = true;
  std::set<std::string> grammar;
  std::set<std::string> available;
  for (std::string_view path : cc.node_types) {
    if (!grammar_statements(path, cc, grammar, available)) {
      std::cerr << "Coverage: " << cc.lang << " cannot read " << path << "\n";
      return false;
    }
  }
  if (grammar.empty()) {
    std::cerr << "Coverage: " << cc.lang << " has no statement types\n";
    return false;
  }
  for (std::string_view extra : cc.extra_types) {
    if (!available.contains(std::string(extra))) {
      std::cerr << "Coverage: " << cc.lang << " extra type '" << extra
                << "' is absent from the grammar\n";
      ok = false;
    }
  }
  for (std::string_view prefix : cc.extra_prefixes) {
    bool found = false;
    for (const auto& ty : available)
      if (ty.starts_with(prefix)) found = true;
    if (!found) {
      std::cerr << "Coverage: " << cc.lang << " prefix '" << prefix
                << "' has no grammar types\n";
      ok = false;
    }
  }
  std::map<std::string, int> listed;
  for (std::string_view ty : cc.mapped) listed[std::string(ty)] += 1;
  for (std::string_view ty : cc.no_score) listed[std::string(ty)] += 1;
  for (const auto& ty : grammar) {
    if (!listed.contains(ty)) {
      std::cerr << "Coverage: " << cc.lang << " statement '" << ty
                << "' is neither mapped nor no_score\n";
      ok = false;
    }
  }
  for (const auto& [ty, count] : listed) {
    if (count > 1) {
      std::cerr << "Coverage: " << cc.lang << " statement '" << ty
                << "' is listed more than once\n";
      ok = false;
    }
    if (!grammar.contains(ty)) {
      std::cerr << "Coverage: " << cc.lang << " entry '" << ty
                << "' is not a grammar statement type (stale)\n";
      ok = false;
    }
  }
  return ok;
}

struct ConfigTempDir {
  std::filesystem::path path;

  explicit ConfigTempDir(const std::string& name) {
    static int counter = 0;
    const auto stamp = static_cast<long long>(
      std::chrono::steady_clock::now().time_since_epoch().count());
    path = std::filesystem::temp_directory_path() /
           ("cognity_config_" + name + "_" + std::to_string(stamp) + "_" +
            std::to_string(counter++));
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
    std::filesystem::create_directories(path, ec);
  }

  ~ConfigTempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }

  ConfigTempDir(const ConfigTempDir&) = delete;
  ConfigTempDir& operator=(const ConfigTempDir&) = delete;
};

static void write_config_file(const std::filesystem::path& path,
                              const std::string& text) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << text;
}

static void remove_config_file(const std::filesystem::path& path) {
  std::error_code ec;
  std::filesystem::remove(path, ec);
}

static bool text_has(const std::string& text, const std::string& needle) {
  return text.find(needle) != std::string::npos;
}

static std::string toml_basic_string(const std::string& value) {
  std::string out = "\"";
  for (char c : value) {
    if (c == '\\')
      out += "\\\\";
    else if (c == '"')
      out += "\\\"";
    else
      out += c;
  }
  out += '"';
  return out;
}

static CLI_PARSE_RESULT cli_with_paths(std::vector<std::string> paths) {
  CLI_PARSE_RESULT parsed;
  parsed.args.paths = std::move(paths);
  parsed.has_paths = !parsed.args.paths.empty();
  return parsed;
}

static bool run_config_tests() {
  bool ok = true;
  auto check = [&](bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "Config test: " << message << "\n";
    ok = false;
  };

  {
    ConfigTempDir dir("precedence");
    write_config_file(dir.path / "cognity.toml",
                      "paths = [\"src\"]\nmax_complexity = 13\n");
    write_config_file(dir.path / "complexipy.toml",
                      "max-complexity-allowed = 3\n");
    write_config_file(dir.path / ".complexipy.toml",
                      "max-complexity-allowed = 9\n");
    write_config_file(dir.path / "pyproject.toml",
                      "[tool.complexipy]\nmax-complexity-allowed = 11\n");

    auto candidates = config_candidates(dir.path.string());
    check(candidates.size() == 4, "expected four config candidates");
    if (candidates.size() == 4) {
      check(candidates[0].kind == ConfigFileKind::CognityToml &&
              candidates[1].kind == ConfigFileKind::CompatToml &&
              candidates[2].kind == ConfigFileKind::DotCompatToml &&
              candidates[3].kind == ConfigFileKind::PyprojectToml,
            "default candidate order should put cognity.toml first");
    }

    auto result = load_config(dir.path.string());
    check(result.error.empty(), "precedence load should not error");
    check(result.config.loaded, "cognity.toml should load by default");
    check(result.config.args.max_complexity_allowed == 13,
          "cognity.toml should win by default");
    check(std::filesystem::path(result.config.source_path).filename() ==
            "cognity.toml",
          "source path should be cognity.toml");
    check(result.warnings.size() == 3,
          "three shadow warnings expected for cognity.toml");
    bool default_shadowed_complexipy = false;
    bool default_shadowed_dot = false;
    bool default_shadowed_pyproject = false;
    for (const auto& warning : result.warnings) {
      check(text_has(warning, "takes precedence over") &&
              text_has(warning, "is not applied"),
            "shadow warning should name precedence and omission");
      default_shadowed_complexipy |= text_has(warning, "complexipy.toml");
      default_shadowed_dot |= text_has(warning, ".complexipy.toml");
      default_shadowed_pyproject |= text_has(warning, "pyproject.toml");
    }
    check(default_shadowed_complexipy && default_shadowed_dot &&
            default_shadowed_pyproject,
          "shadow warnings should name each lower config file");

    remove_config_file(dir.path / "cognity.toml");
    result = load_config(dir.path.string());
    check(result.config.loaded &&
            result.config.args.max_complexity_allowed == 3 &&
            std::filesystem::path(result.config.source_path).filename() ==
              "complexipy.toml",
          "complexipy.toml should be the next default config");
    check(result.warnings.size() == 2,
          "two shadow warnings expected for complexipy.toml by default");

    remove_config_file(dir.path / "complexipy.toml");
    result = load_config(dir.path.string());
    check(result.config.loaded &&
            result.config.args.max_complexity_allowed == 9 &&
            std::filesystem::path(result.config.source_path).filename() ==
              ".complexipy.toml",
          ".complexipy.toml should be the third default config");

    remove_config_file(dir.path / ".complexipy.toml");
    result = load_config(dir.path.string());
    check(result.config.loaded &&
            result.config.args.max_complexity_allowed == 11 &&
            std::filesystem::path(result.config.source_path).filename() ==
              "pyproject.toml",
          "pyproject.toml should be the final default config");

    remove_config_file(dir.path / "pyproject.toml");
    result = load_config(dir.path.string());
    check(!result.config.loaded && result.warnings.empty(),
          "no config should load after removing all default candidates");
    write_config_file(dir.path / "cognity.toml",
                      "paths = [\"src\"]\nmax_complexity = 13\n");
    write_config_file(dir.path / "complexipy.toml",
                      "max-complexity-allowed = 3\n");
    write_config_file(dir.path / ".complexipy.toml",
                      "max-complexity-allowed = 9\n");
    write_config_file(dir.path / "pyproject.toml",
                      "[tool.complexipy]\nmax-complexity-allowed = 11\n");

    ConfigLoadOptions compat;
    compat.compat_complexipy = true;
    auto compat_candidates = config_candidates(dir.path.string(), true);
    check(compat_candidates.size() == 4,
          "expected four compat config candidates");
    if (compat_candidates.size() == 4) {
      check(compat_candidates[0].kind == ConfigFileKind::CompatToml &&
              compat_candidates[1].kind == ConfigFileKind::DotCompatToml &&
              compat_candidates[2].kind == ConfigFileKind::PyprojectToml &&
              compat_candidates[3].kind == ConfigFileKind::CognityToml,
            "compat candidate order should keep compatibility files first");
    }

    result = load_config(dir.path.string(), compat);
    check(result.error.empty(), "compat precedence load should not error");
    check(result.config.loaded, "complexipy.toml should load in compat mode");
    check(result.config.args.max_complexity_allowed == 3,
          "complexipy.toml should win in compat mode");
    check(std::filesystem::path(result.config.source_path).filename() ==
            "complexipy.toml",
          "compat source path should be complexipy.toml");
    check(result.warnings.size() == 3,
          "three shadow warnings expected for complexipy.toml in compat mode");
    bool compat_shadowed_dot = false;
    bool compat_shadowed_pyproject = false;
    bool compat_shadowed_cognity = false;
    for (const auto& warning : result.warnings) {
      check(text_has(warning, "takes precedence over") &&
              text_has(warning, "is not applied"),
            "compat shadow warning should name precedence and omission");
      compat_shadowed_dot |= text_has(warning, ".complexipy.toml");
      compat_shadowed_pyproject |= text_has(warning, "pyproject.toml");
      compat_shadowed_cognity |= text_has(warning, "cognity.toml");
    }
    check(compat_shadowed_dot && compat_shadowed_pyproject &&
            compat_shadowed_cognity,
          "compat shadow warnings should name each lower config file");

    remove_config_file(dir.path / "complexipy.toml");
    result = load_config(dir.path.string(), compat);
    check(
      result.config.loaded && result.config.args.max_complexity_allowed == 9,
      ".complexipy.toml should win after complexipy.toml is removed");
    check(result.warnings.size() == 2,
          "two shadow warnings expected for .complexipy.toml");

    remove_config_file(dir.path / ".complexipy.toml");
    result = load_config(dir.path.string(), compat);
    check(
      result.config.loaded && result.config.args.max_complexity_allowed == 11,
      "pyproject.toml should win after .complexipy.toml is removed");
    check(result.warnings.size() == 1,
          "one shadow warning expected for pyproject.toml");

    remove_config_file(dir.path / "pyproject.toml");
    result = load_config(dir.path.string(), compat);
    check(
      result.config.loaded && result.config.args.max_complexity_allowed == 13,
      "cognity.toml should be the final compat fallback");
    check(result.warnings.empty(), "fallback should have no shadow warnings");
  }

  {
    ConfigTempDir dir("pyproject");
    write_config_file(
      dir.path / "pyproject.toml",
      "[project]\n"
      "name = \"demo\"\n"
      "version = \"1.0\"\n"
      "requires-python = \">=3.10\"\n"
      "dependencies = [\"requests\", \"click\"]\n"
      "license = { text = \"MIT\" }\n"
      "authors = [{ name = \"A\", email = \"a@example.com\" }]\n"
      "\n"
      "[tool.ruff]\n"
      "line-length = 88\n"
      "\n"
      "[tool.complexipy]\n"
      "paths = [\"src\", \"tests\"]\n"
      "exclude = \"tests/**\"\n"
      "max-complexity-allowed = 7\n"
      "quiet = true\n"
      "sort = \"desc\"\n"
      "check-script = true\n"
      "output-format = [\"json\"]\n"
      "select = [\"C001\"]\n"
      "ignore = \"C007\"\n"
      "color = \"auto\"\n"
      "snapshot-create = true\n");
    write_config_file(dir.path / "cognity.toml", "max_complexity = 99\n");

    auto default_result = load_config(dir.path.string());
    check(default_result.error.empty() && default_result.config.loaded &&
            default_result.config.args.max_complexity_allowed == 99,
          "cognity.toml should win over pyproject.toml by default");
    bool default_shadowed_pyproject = false;
    for (const auto& warning : default_result.warnings)
      default_shadowed_pyproject |= text_has(warning, "pyproject.toml");
    check(default_shadowed_pyproject,
          "default precedence should report pyproject.toml as shadowed");

    ConfigLoadOptions compat;
    compat.compat_complexipy = true;
    auto result = load_config(dir.path.string(), compat);
    check(result.error.empty(), "pyproject section load should not error");
    check(result.config.loaded, "[tool.complexipy] should load");
    check(result.config.args.max_complexity_allowed == 7,
          "[tool.complexipy] max-complexity-allowed should apply");
    check(result.config.args.paths.size() == 2 &&
            result.config.args.paths[0] == "src" &&
            result.config.args.paths[1] == "tests",
          "[tool.complexipy] paths should load");
    check(result.config.args.excludes.size() == 1 &&
            result.config.args.excludes[0] == "tests/**",
          "[tool.complexipy] exclude string should load");
    check(result.config.args.quiet, "[tool.complexipy] quiet should load");
    check(result.config.args.sort == DESC, "sort desc should load");
    check(result.config.args.check_script, "check-script should load");
    check(result.config.args.output_json, "output-format json should map");
    check(result.config.args.select.size() == 1 &&
            result.config.args.select[0] == "C001",
          "[tool.complexipy] select should load");
    check(result.config.args.ignore.size() == 1 &&
            result.config.args.ignore[0] == "C007",
          "[tool.complexipy] ignore should load");
    bool saw_shadow = false;
    bool saw_deferred = false;
    for (const auto& warning : result.warnings) {
      if (text_has(warning, "cognity.toml")) saw_shadow = true;
      if (text_has(warning, "#52") || text_has(warning, "#53"))
        saw_deferred = true;
    }
    check(saw_shadow,
          "cognity.toml should be reported as shadowed by pyproject.toml");
    check(!saw_deferred,
          "implemented #52/#53 config keys should not warn as deferred");

    remove_config_file(dir.path / "cognity.toml");
    result = load_config(dir.path.string());
    check(result.error.empty() && result.config.loaded &&
            result.config.args.max_complexity_allowed == 7 &&
            result.config.args.paths.size() == 2,
          "pyproject.toml should load by default without cognity.toml");
    check(result.warnings.empty(),
          "pyproject.toml alone should not produce warnings");
    write_config_file(dir.path / "cognity.toml", "max_complexity = 99\n");

    write_config_file(dir.path / "pyproject.toml",
                      "[project]\nkind = \"library\"\n"
                      "[tool.ruff]\nline-length = 88\n");
    result = load_config(dir.path.string());
    check(
      result.config.loaded && result.config.args.max_complexity_allowed == 99,
      "pyproject without [tool.complexipy] should fall back to cognity.toml");
    check(result.warnings.empty(),
          "pyproject without [tool.complexipy] should not warn as shadowed");

    remove_config_file(dir.path / "cognity.toml");
    result = load_config(dir.path.string());
    check(!result.config.loaded, "no config should load without a section");
    check(result.warnings.empty(),
          "pyproject without a section should not warn");
  }

  {
    ConfigTempDir dir("rules_cli_only");
    write_config_file(dir.path / "complexipy.toml",
                      "select = [\"C001\"]\nfix = true\ndry-run = true\n"
                      "suggest-refactors = true\nexplain = \"C007\"\n");
    auto loaded = load_config(dir.path.string());
    check(loaded.config.loaded, "CLI-only rule keys should still load config");
    check(loaded.config.args.select.size() == 1 &&
            loaded.config.args.select[0] == "C001",
          "config select should apply");
    check(!loaded.config.present.fix && !loaded.config.args.fix &&
            !loaded.config.present.dry_run && !loaded.config.args.dry_run &&
            !loaded.config.present.suggest_refactors &&
            !loaded.config.args.suggest_refactors &&
            !loaded.config.present.explain &&
            loaded.config.args.explain.empty(),
          "config fix/dry-run/suggest-refactors/explain stay inactive");
    auto resolved =
      resolve_config(dir.path.string(), {}, cli_with_paths({"a.py"}));
    check(resolved.ok && !resolved.args.fix && !resolved.args.dry_run &&
            !resolved.args.suggest_refactors && resolved.args.explain.empty(),
          "CLI-only rule options require flags");
  }

  {
    ConfigTempDir dir("toml");
    write_config_file(dir.path / "complexipy.toml",
                      "paths = [\"src/a#b.py\", 'tests/c#d.py']  # comment\n"
                      "exclude = \"dir#one\" # trailing comment\n"
                      "unknown-key = \"has # hash\"\n"
                      "unknown-table = { nested = { value = \"x#y\" }, "
                      "nums = [1, 2.5, 1979-05-27] }\n"
                      "\n"
                      "[custom]\n"
                      "nested = \"value # not a comment\"\n"
                      "max-complexity-allowed = 99\n"
                      "quiet = \"not a bool in a custom table\"\n");
    auto result = load_config(dir.path.string());
    check(result.error.empty(), "quoted hashes and nested tables should parse");
    check(result.config.loaded, "quoted hash config should load");
    check(result.config.args.paths.size() == 2 &&
            result.config.args.paths[0] == "src/a#b.py" &&
            result.config.args.paths[1] == "tests/c#d.py",
          "quoted # characters should stay in paths");
    check(result.config.args.excludes.size() == 1 &&
            result.config.args.excludes[0] == "dir#one",
          "quoted # characters should stay in exclude");
    check(result.config.args.max_complexity_allowed == 15,
          "nested table key should not set a top-level option");
    check(!result.config.args.quiet, "nested table value should not set quiet");
  }

  {
    ConfigTempDir dir("invalid");
    write_config_file(dir.path / ".complexipy.toml",
                      "max-complexity-allowed = 11\n");

    write_config_file(dir.path / "complexipy.toml",
                      "max-complexity-allowed = 5\nquiet = \"yes\"\n");
    auto result = load_config(dir.path.string());
    check(
      result.config.loaded && result.config.args.max_complexity_allowed == 11,
      "invalid value should fall through to .complexipy.toml");
    check(result.warnings.size() == 1,
          "invalid value should produce one warning");
    if (!result.warnings.empty()) {
      const auto& warning = result.warnings[0];
      check(text_has(warning, "Invalid config in"),
            "warning names invalid config");
      check(text_has(warning, "complexipy.toml"),
            "invalid warning names the file");
      check(text_has(warning, "invalid value for \"quiet\""),
            "invalid warning names the key");
      check(text_has(warning, "at line 2, column 9"),
            "invalid warning gives line and column");
      check(!text_has(warning, "yes"),
            "invalid warning should not repeat the value");
    }

    write_config_file(dir.path / "complexipy.toml",
                      "max-complexity-allowed = 2\nbroken = AKIAFAKE1234\n");
    result = load_config(dir.path.string());
    check(
      result.config.loaded && result.config.args.max_complexity_allowed == 11,
      "syntax error should fall through to .complexipy.toml");
    check(result.warnings.size() == 1,
          "syntax error should produce one warning");
    if (!result.warnings.empty()) {
      const auto& warning = result.warnings[0];
      check(text_has(warning, "Failed to parse"),
            "syntax warning names parse failure");
      check(text_has(warning, "TOML syntax error at line 2, column 10"),
            "syntax warning gives line and column");
      check(!text_has(warning, "AKIAFAKE1234"),
            "syntax warning should not repeat file contents");
    }

    const std::vector<std::pair<std::string, std::string>> invalid_values = {
      {"max-complexity-allowed = -1\n", "max-complexity-allowed"},
      {"max-complexity-allowed = \"x\"\n", "max-complexity-allowed"},
      {"quiet = 1\n", "quiet"},
      {"sort = \"sideways\"\n", "sort"},
      {"detail = \"verbose\"\n", "detail"},
      {"languages = [\"py\", \"java\"]\n", "languages"},
      {"output-format = \"xml\"\n", "output-format"},
      {"max-fn-width = -2\n", "max-fn-width"},
    };
    for (const auto& [source, key] : invalid_values) {
      write_config_file(dir.path / "complexipy.toml", source);
      result = load_config(dir.path.string());
      check(
        result.config.loaded && result.config.args.max_complexity_allowed == 11,
        "invalid " + key + " should fall through");
      check(result.warnings.size() == 1,
            "invalid " + key + " should produce one warning");
      if (!result.warnings.empty()) {
        check(text_has(result.warnings[0], "invalid value for \"" + key + "\""),
              "invalid " + key + " should name the key");
        check(text_has(result.warnings[0], "at line 1, column "),
              "invalid " + key + " should give a position");
      }
    }
  }

  {
    ConfigTempDir dir("duplicates");
    ConfigLoadOptions compat;
    compat.compat_complexipy = true;
    write_config_file(dir.path / "cognity.toml",
                      "max-complexity-allowed = 11\n");

    struct DuplicateCase {
      std::string file_name;
      std::string source;
      std::string detail;
      std::string position;
    };
    const std::vector<DuplicateCase> duplicate_cases = {
      {.file_name = "complexipy.toml",
       .source = "max-complexity-allowed = 1\nmax-complexity-allowed = 2\n",
       .detail = "duplicate key",
       .position = "at line 2, column 1"},
      {.file_name = "complexipy.toml",
       .source = "diff = { branch = \"main\", branch = \"dev\" }\n",
       .detail = "duplicate inline table key",
       .position = "at line 1, column "},
      {.file_name = "pyproject.toml",
       .source = "[tool.complexipy]\nmax-complexity-allowed = 1\n"
                 "[tool.complexipy]\nmax-complexity-allowed = 2\n",
       .detail = "duplicate table",
       .position = "at line 3, column 1"},
    };
    remove_config_file(dir.path / "complexipy.toml");
    remove_config_file(dir.path / "pyproject.toml");
    for (const auto& item : duplicate_cases) {
      remove_config_file(dir.path / "complexipy.toml");
      remove_config_file(dir.path / "pyproject.toml");
      write_config_file(dir.path / item.file_name, item.source);
      auto result = load_config(dir.path.string(), compat);
      check(
        result.config.loaded && result.config.args.max_complexity_allowed == 11,
        item.detail + " should fall through to cognity.toml");
      check(result.warnings.size() == 1,
            item.detail + " should produce one warning");
      if (!result.warnings.empty()) {
        check(text_has(result.warnings[0], "Failed to parse"),
              item.detail + " should report parse failure");
        check(text_has(result.warnings[0], item.detail),
              item.detail + " should report the expected error");
        check(text_has(result.warnings[0], item.position),
              item.detail + " should include the expected position");
      }
    }

    remove_config_file(dir.path / "complexipy.toml");
    remove_config_file(dir.path / "pyproject.toml");
    write_config_file(dir.path / "pyproject.toml",
                      "[tool]\ncomplexipy = { max-complexity-allowed = 7 }\n");
    write_config_file(dir.path / "cognity.toml",
                      "max-complexity-allowed = 99\n");
    auto result = load_config(dir.path.string(), compat);
    check(result.error.empty() && result.config.loaded &&
            result.config.args.max_complexity_allowed == 7,
          "[tool] complexipy inline table should apply as top-level config");

    write_config_file(dir.path / "pyproject.toml",
                      "[tool]\ncomplexipy = \"invalid\"\n");
    result = load_config(dir.path.string(), compat);
    check(result.warnings.size() == 1 &&
            text_has(result.warnings[0], "tool.complexipy"),
          "scalar [tool] complexipy should be rejected");
    check(
      result.config.loaded && result.config.args.max_complexity_allowed == 99,
      "invalid [tool] complexipy should fall through to cognity.toml");
  }

  {
    ConfigTempDir dir("paths");
    ConfigTempDir outside("paths_outside");
    write_config_file(dir.path / "complexipy.toml",
                      "paths = [\"../outside\"]\n");

    auto cli = cli_with_paths({});
    auto result = resolve_config(dir.path.string(), {}, cli);
    check(!result.ok, "relative path outside the project should be rejected");
    check(text_has(result.error, "points outside the project directory") &&
            text_has(result.error, "'paths'"),
          "outside path error should name the key");

    write_config_file(
      dir.path / "complexipy.toml",
      "paths = [" +
        toml_basic_string((dir.path.parent_path() / "elsewhere").string()) +
        "]\n");
    result = resolve_config(dir.path.string(), {}, cli);
    check(!result.ok, "absolute path outside the project should be rejected");

    write_config_file(
      dir.path / "complexipy.toml",
      "paths = [" + toml_basic_string(dir.path.string()) + "]\n");
    result = resolve_config(dir.path.string(), {}, cli);
    check(result.ok, "absolute path inside the project should be allowed");

    write_config_file(dir.path / "complexipy.toml",
                      "paths = [\"../outside\"]\nmax-complexity-allowed = 5\n");
    cli = cli_with_paths({"../elsewhere"});
    cli.has_max_complexity = true;
    cli.args.max_complexity_allowed = 25;
    result = resolve_config(dir.path.string(), {}, cli);
    check(result.ok, "CLI paths should override config path validation");
    check(
      result.args.paths.size() == 1 && result.args.paths[0] == "../elsewhere",
      "CLI paths should be used when supplied");
    check(result.args.max_complexity_allowed == 25,
          "CLI max complexity should override config");

    write_config_file(dir.path / "complexipy.toml",
                      "paths = [\"src\"]\noutput = \"../out.json\"\n");
    result = resolve_config(dir.path.string(), {}, cli_with_paths({"src"}));
    check(!result.ok && text_has(result.error, "'output'"),
          "config output outside the project should be rejected");

    write_config_file(dir.path / "complexipy.toml",
                      "paths = [\"src\"]\ncache-dir = \"../cache\"\n");
    result = resolve_config(dir.path.string(), {}, cli_with_paths({"src"}));
    check(!result.ok && text_has(result.error, "'cache-dir'"),
          "config cache-dir outside the project should be rejected");

    write_config_file(dir.path / "complexipy.toml",
                      "paths = [\"src\"]\ncache-dir = \"\"\n");
    result = resolve_config(dir.path.string(), {}, cli_with_paths({"src"}));
    check(!result.ok && text_has(result.error, "empty string"),
          "empty cache-dir should be rejected");

    write_config_file(dir.path / "complexipy.toml",
                      "paths = [\"src\"]\n[diff]\nbranch = \"--output=x\"\n");
    result = resolve_config(dir.path.string(), {}, cli_with_paths({"src"}));
    check(!result.ok && text_has(result.error, "starts with '-'"),
          "option-like diff branch should be rejected");

    std::error_code ec;
    std::filesystem::create_directories(dir.path / "real");
    std::filesystem::create_directory_symlink(dir.path / "real",
                                              dir.path / "alias", ec);
    if (!ec) {
      write_config_file(dir.path / "complexipy.toml", "paths = [\"alias\"]\n");
      result = resolve_config(dir.path.string(), {}, cli_with_paths({}));
      check(result.ok, "symlink inside the project should be allowed");
    }
    ec.clear();
    std::filesystem::create_directory_symlink(outside.path, dir.path / "escape",
                                              ec);
    if (!ec) {
      write_config_file(dir.path / "complexipy.toml", "paths = [\"escape\"]\n");
      result = resolve_config(dir.path.string(), {}, cli_with_paths({}));
      check(!result.ok,
            "symlinked directory outside the project should be rejected");
    }
  }

  {
    ConfigTempDir dir("symlink");
    ConfigTempDir outside("symlink_outside");
    write_config_file(outside.path / "secret.toml",
                      "max-complexity-allowed = 99\n");
    write_config_file(dir.path / ".complexipy.toml",
                      "max-complexity-allowed = 9\n");
    write_config_file(outside.path / "secret.toml",
                      "# secret_marker_az\nmax-complexity-allowed = 99\n");
    std::error_code ec;
    std::filesystem::create_symlink(outside.path / "secret.toml",
                                    dir.path / "complexipy.toml", ec);
    if (!ec) {
      auto result = load_config(dir.path.string());
      check(
        result.config.loaded && result.config.args.max_complexity_allowed == 9,
        "config symlink outside the project should be skipped");
      check(result.warnings.size() == 1,
            "skipped symlink should produce one warning");
      if (!result.warnings.empty()) {
        check(text_has(result.warnings[0], "Skipped") &&
                text_has(result.warnings[0], "resolves outside"),
              "symlink warning should name the skip reason");
        check(!text_has(result.warnings[0], "secret_marker_az"),
              "symlink warning should not repeat file contents");
      }
    }
  }

  {
    ConfigTempDir base("path_boundary");
    const auto project = base.path / "project";
    const auto sibling = base.path / "project-other";
    std::filesystem::create_directories(project);
    std::filesystem::create_directories(sibling);
    auto cli = cli_with_paths({"a.py"});
    write_config_file(project / "complexipy.toml",
                      "output = \"../project-other/out.json\"\n");
    auto result = resolve_config(project.string(), {}, cli);
    check(!result.ok && text_has(result.error, "'output'"),
          "sibling prefix output path should be rejected");
    write_config_file(project / "complexipy.toml",
                      "output = \"link/out.json\"\n");
    std::error_code symlink_ec;
    std::filesystem::create_directory_symlink(sibling, project / "link",
                                              symlink_ec);
    if (!symlink_ec) {
      result = resolve_config(project.string(), {}, cli);
      check(!result.ok && text_has(result.error, "'output'"),
            "symlinked output outside project should be rejected");
    }
    write_config_file(project / "complexipy.toml",
                      "output = \"safe/out.json\"\n");
    result = resolve_config(project.string(), {}, cli);
    check(result.ok, "output inside project should resolve");
  }

  {
    ConfigTempDir dir("size");
    write_config_file(dir.path / "complexipy.toml",
                      std::string(kMaxConfigBytes + 1, '#'));
    write_config_file(dir.path / ".complexipy.toml",
                      "max-complexity-allowed = 8\n");
    auto result = load_config(dir.path.string());
    check(
      result.config.loaded && result.config.args.max_complexity_allowed == 8,
      "oversized config should be skipped and fall through");
    check(result.warnings.size() == 1,
          "oversized config should produce one warning");
    if (!result.warnings.empty()) {
      check(text_has(result.warnings[0], "Skipped") &&
              text_has(result.warnings[0], "larger than 4 MiB"),
            "oversized warning should name the size limit");
    }
  }

  {
    ConfigTempDir dir("named");
    ConfigTempDir outside("named_outside");
    write_config_file(dir.path / "complexipy.toml",
                      "max-complexity-allowed = 3\n");
    write_config_file(dir.path / "ci.toml", "max-complexity-allowed = 5\n");

    ConfigLoadOptions options;
    options.config_path = (dir.path / "ci.toml").string();
    auto result = load_config(dir.path.string(), options);
    check(result.error.empty() && result.config.loaded &&
            result.config.args.max_complexity_allowed == 5,
          "named --config file should be read whole");
    check(result.warnings.empty(),
          "named --config should ignore discovery chain");

    write_config_file(dir.path / "pyproject.toml",
                      "[tool.complexipy]\nmax-complexity-allowed = 6\n");
    options.config_path = (dir.path / "pyproject.toml").string();
    result = load_config(dir.path.string(), options);
    check(result.error.empty() && result.config.loaded &&
            result.config.args.max_complexity_allowed == 6,
          "named pyproject.toml should read [tool.complexipy]");

    write_config_file(dir.path / "pyproject.toml",
                      "[project]\nname = \"demo\"\n");
    result = load_config(dir.path.string(), options);
    check(!result.error.empty() &&
            text_has(result.error, "has no [tool.complexipy] section"),
          "named pyproject without section should be an error");
    check(!result.config.loaded,
          "named pyproject without section should not load");

    options.config_path = (dir.path / "missing.toml").string();
    result = load_config(dir.path.string(), options);
    check(!result.error.empty() && text_has(result.error, "does not exist"),
          "missing named config should be an error");

    write_config_file(outside.path / "outside.toml",
                      "max-complexity-allowed = 7\n");
    options.config_path = (outside.path / "outside.toml").string();
    result = load_config(dir.path.string(), options);
    check(result.error.empty() && result.config.loaded &&
            result.config.args.max_complexity_allowed == 7,
          "named config outside the project should be allowed");

    ConfigLoadOptions isolated;
    isolated.isolated = true;
    result = load_config(dir.path.string(), isolated);
    check(
      result.error.empty() && !result.config.loaded && result.warnings.empty(),
      "isolated mode should ignore every config file");
  }

  {
    ConfigTempDir dir("languages");
    write_config_file(
      dir.path / "complexipy.toml",
      "languages = [\"py\", \"javascript\", \"typescript\", \"c\", \"cpp\", "
      "\"rust\"]\n");
    auto result = load_config(dir.path.string());
    check(result.config.loaded, "languages config should load");
    check(result.config.args.languages.size() == 6,
          "all supported language tokens should load");
    for (Language lang :
         {Language::Python, Language::JavaScript, Language::TypeScript,
          Language::C, Language::Cpp, Language::Rust}) {
      check(std::ranges::find(result.config.args.languages, lang) !=
              result.config.args.languages.end(),
            "language config should include every supported language");
    }

    write_config_file(dir.path / "complexipy.toml",
                      "languages = \"py,js,tsx,c,c++\"\n");
    result = load_config(dir.path.string());
    check(result.config.loaded && result.config.args.languages.size() == 5,
          "comma-separated language string should load");

    write_config_file(dir.path / "complexipy.toml",
                      "languages = [\"py\", \"java\"]\n");
    result = load_config(dir.path.string());
    check(!result.config.loaded, "unknown language should make config invalid");
    check(result.warnings.size() == 1 &&
            text_has(result.warnings[0], "invalid value for \"languages\""),
          "unknown language should report the key");
  }

  {
    ConfigTempDir dir("directory");
    std::filesystem::create_directories(dir.path / "complexipy.toml");
    write_config_file(dir.path / ".complexipy.toml",
                      "max-complexity-allowed = 4\n");
    auto result = load_config(dir.path.string());
    check(
      result.config.loaded && result.config.args.max_complexity_allowed == 4,
      "directory named as config should be skipped");
    check(result.warnings.size() == 1 &&
            text_has(result.warnings[0], "is not a regular file"),
          "directory config warning should name the reason");
  }

  {
    ConfigTempDir dir("lsp");
    auto result = load_config(dir.path.string());
    check(result.config.lsp.diagnostics,
          "lsp diagnostics should default to true");
    check(result.config.lsp.diagnostic_range == LspDiagnosticRange::Name,
          "lsp diagnostic range should default to name");
    check(!result.config.lsp.workspace_diagnostics,
          "lsp workspace diagnostics should default to false");
    check(result.config.args.max_complexity_allowed == 15,
          "lsp threshold should default to 15");

    write_config_file(dir.path / ".complexipy.toml",
                      "max-complexity-allowed = 8\n");
    write_config_file(dir.path / "complexipy.toml",
                      "max-complexity-allowed = 9\n"
                      "[lsp]\n"
                      "diagnostics = true\n"
                      "diagnostic-range = \"function\"\n"
                      "workspace-diagnostics = true\n"
                      "inlay-hints = \"never\"\n"
                      "per-line-hints = false\n"
                      "hover = \"never\"\n");
    result = load_config(dir.path.string());
    check(result.config.loaded, "lsp config should load");
    check(result.config.lsp.diagnostics, "lsp diagnostics should load");
    check(result.config.lsp.diagnostic_range == LspDiagnosticRange::Function,
          "lsp diagnostic range should load");
    check(result.config.lsp.workspace_diagnostics,
          "lsp workspace diagnostics should load");
    check(result.config.args.max_complexity_allowed == 9,
          "lsp config should share the threshold setting");

    write_config_file(dir.path / "complexipy.toml",
                      "max-complexity-allowed = 7\n"
                      "[lsp]\n"
                      "diagnostic-range = \"sideways\"\n");
    result = load_config(dir.path.string());
    check(
      result.config.loaded && result.config.args.max_complexity_allowed == 8,
      "invalid lsp diagnostic-range should fall through");
    check(result.warnings.size() == 1 &&
            text_has(result.warnings[0], "lsp.diagnostic-range"),
          "invalid lsp diagnostic-range should name the key");

    remove_config_file(dir.path / "complexipy.toml");
    remove_config_file(dir.path / ".complexipy.toml");
    write_config_file(dir.path / "pyproject.toml",
                      "[tool.complexipy]\n"
                      "max-complexity-allowed = 2\n"
                      "[tool.complexipy.lsp]\n"
                      "diagnostics = false\n"
                      "diagnostic-range = \"function\"\n");
    result = load_config(dir.path.string());
    check(result.config.loaded, "pyproject lsp config should load");
    check(!result.config.lsp.diagnostics,
          "pyproject lsp diagnostics should load");
    check(result.config.lsp.diagnostic_range == LspDiagnosticRange::Function,
          "pyproject lsp diagnostic range should load");
    check(result.config.args.max_complexity_allowed == 2,
          "pyproject lsp threshold should load");

    write_config_file(dir.path / "pyproject.toml",
                      "[tool.complexipy]\n"
                      "lsp = { diagnostics = false, "
                      "diagnostic-range = \"function\" }\n");
    result = load_config(dir.path.string());
    check(result.config.loaded && !result.config.lsp.diagnostics &&
            result.config.lsp.diagnostic_range == LspDiagnosticRange::Function,
          "inline lsp table should load");
  }

  {
    ConfigTempDir dir("snapshot_warning");
    write_config_file(dir.path / "complexipy.toml", "snapshot-create = true\n");
    auto cli = cli_with_paths({"a.py"});
    auto result = resolve_config(dir.path.string(), {}, cli);
    check(result.ok, "default snapshot warning config should resolve");
    bool default_mentions_cognity = false;
    bool default_mentions_complexipy = false;
    for (const auto& warning : result.warnings) {
      check(text_has(warning, "snapshot-create = true"),
            "snapshot warning should name the config key");
      default_mentions_cognity |= text_has(warning, "cognity-snapshot.json");
      default_mentions_complexipy |=
        text_has(warning, "complexipy-snapshot.json");
    }
    check(default_mentions_cognity && !default_mentions_complexipy,
          "default snapshot warning should name cognity-snapshot.json");

    ConfigLoadOptions compat;
    compat.compat_complexipy = true;
    result = resolve_config(dir.path.string(), compat, cli);
    check(result.ok, "compat snapshot warning config should resolve");
    bool compat_mentions_cognity = false;
    bool compat_mentions_complexipy = false;
    for (const auto& warning : result.warnings) {
      check(text_has(warning, "snapshot-create = true"),
            "compat snapshot warning should name the config key");
      compat_mentions_cognity |= text_has(warning, "cognity-snapshot.json");
      compat_mentions_complexipy |=
        text_has(warning, "complexipy-snapshot.json");
    }
    check(compat_mentions_complexipy && !compat_mentions_cognity,
          "compat snapshot warning should name complexipy-snapshot.json");
  }

  {
    ConfigTempDir dir("resolve_compat_flag");
    write_config_file(dir.path / "cognity.toml",
                      "paths = [\"a.py\"]\nmax_complexity = 2\n");
    write_config_file(dir.path / "complexipy.toml",
                      "max-complexity-allowed = 9\nsnapshot-create = true\n");
    auto cli = cli_with_paths({"a.py"});
    ConfigLoadOptions compat;
    compat.compat_complexipy = true;
    auto result = resolve_config(dir.path.string(), compat, cli);
    check(result.ok && result.args.compat_complexipy &&
            result.args.max_complexity_allowed == 9,
          "compat option should drive config search and resolved args");
    bool option_warning_complexipy = false;
    bool option_warning_cognity = false;
    for (const auto& warning : result.warnings) {
      option_warning_complexipy |=
        text_has(warning, "complexipy-snapshot.json");
      option_warning_cognity |= text_has(warning, "cognity-snapshot.json");
    }
    check(option_warning_complexipy && !option_warning_cognity,
          "compat option warning should name complexipy-snapshot.json");

    auto parsed = cli_with_paths({"a.py"});
    parsed.args.compat_complexipy = true;
    parsed.has_compat_complexipy = true;
    result = resolve_config(dir.path.string(), {}, parsed);
    check(result.ok && result.args.compat_complexipy &&
            result.args.max_complexity_allowed == 9,
          "parsed compat flag should drive config search and resolved args");
    bool parsed_warning_complexipy = false;
    bool parsed_warning_cognity = false;
    for (const auto& warning : result.warnings) {
      parsed_warning_complexipy |=
        text_has(warning, "complexipy-snapshot.json");
      parsed_warning_cognity |= text_has(warning, "cognity-snapshot.json");
    }
    check(parsed_warning_complexipy && !parsed_warning_cognity,
          "parsed compat warning should name complexipy-snapshot.json");
  }

  return ok;
}

static const nlohmann::json* entries_of(const nlohmann::json& root) {
  const auto it = root.find("entries");
  if (it == root.end() || !it->is_object()) return nullptr;
  return &(*it);
}

static bool run_cache_tests() {
  bool ok = true;
  auto check = [&](bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "Cache test: " << message << "\n";
    ok = false;
  };
  auto make_files = []() {
    FunctionComplexity fn{.name = "f",
                          .complexity = 2,
                          .row = 0,
                          .start_col = 0,
                          .end_col = 0,
                          .lines = {}};
    FileComplexity file{
      .path = "mod.py", .file_name = "mod.py", .functions = {fn}};
    return std::vector<FileComplexity>{file};
  };

  {
    ConfigTempDir dir("cache_defaults");
    write_config_file(dir.path / "mod.py", "def f(x):\n    return x\n");
    (void)remember_previous_functions(dir.path.string(), {"mod.py"},
                                      make_files(), std::nullopt);
    const auto cache = dir.path / ".cognity_cache";
    check(std::filesystem::exists(cache / ".gitignore") &&
            std::filesystem::exists(cache / "CACHEDIR.TAG") &&
            std::filesystem::exists(cache / "README.md") &&
            std::filesystem::exists(cache / "v/cache/functions"),
          "default cache should use .cognity_cache support files");
    check(!std::filesystem::exists(dir.path / ".complexipy_cache"),
          "default cache should not use .complexipy_cache");
    check(read_file(cache / ".gitignore") == "*\n", "default cache gitignore");
    const std::string tag = read_file(cache / "CACHEDIR.TAG");
    check(text_has(tag, "created by cognity") && !text_has(tag, "complexipy"),
          "default cache tag text");
    const std::string readme = read_file(cache / "README.md");
    check(text_has(readme, "# cognity cache directory #") &&
            text_has(readme, "cognity's cache") &&
            !text_has(readme, "complexipy"),
          "default cache readme text");
  }

  {
    ConfigTempDir dir("cache_relative_invocation");
    write_config_file(dir.path / "mod.py", "def f(x):\n    return x\n");
    std::error_code ec;
    const auto previous = std::filesystem::current_path(ec);
    check(!ec, "relative cache test should read working directory");
    if (!ec) {
      std::filesystem::current_path(dir.path, ec);
      check(!ec, "relative cache test should enter temp directory");
      if (!ec) {
        (void)remember_previous_functions(".", {"mod.py"}, make_files(),
                                          std::nullopt);
        std::filesystem::current_path(previous, ec);
        check(!ec, "relative cache test should restore working directory");
      }
    }
    check(std::filesystem::exists(dir.path / ".cognity_cache" / ".gitignore"),
          "relative invocation path should create default cache files");
  }

  {
    ConfigTempDir dir("cache_symlink_escape");
    ConfigTempDir outside("cache_symlink_victim");
    write_config_file(dir.path / "mod.py", "def f(x):\n    return x\n");
    std::error_code symlink_ec;
    std::filesystem::create_directory_symlink(
      outside.path, dir.path / ".cognity_cache", symlink_ec);
#ifndef _WIN32
    check(!symlink_ec, "symlink setup should succeed");
#endif
    if (!symlink_ec) {
      (void)remember_previous_functions(dir.path.string(), {"mod.py"},
                                        make_files(), std::nullopt);
      check(std::filesystem::is_empty(outside.path),
            "symlinked cache dir outside invocation should stay empty");
    }
  }

  {
    ConfigTempDir dir("cache_compat");
    write_config_file(dir.path / "mod.py", "def f(x):\n    return x\n");
    (void)remember_previous_functions(dir.path.string(), {"mod.py"},
                                      make_files(), std::nullopt, true);
    const auto cache = dir.path / ".complexipy_cache";
    check(std::filesystem::exists(cache / ".gitignore") &&
            std::filesystem::exists(cache / "CACHEDIR.TAG") &&
            std::filesystem::exists(cache / "README.md") &&
            std::filesystem::exists(cache / "v/cache/functions"),
          "compat cache should use .complexipy_cache support files");
    check(!std::filesystem::exists(dir.path / ".cognity_cache"),
          "compat cache should not use .cognity_cache");
    const std::string tag = read_file(cache / "CACHEDIR.TAG");
    check(text_has(tag, "created by complexipy") && !text_has(tag, "cognity"),
          "compat cache tag text");
    const std::string readme = read_file(cache / "README.md");
    check(text_has(readme, "# complexipy cache directory #") &&
            text_has(readme, "complexipy's cache") &&
            !text_has(readme, "cognity"),
          "compat cache readme text");
  }

  {
    ConfigTempDir dir("cache_multi_entry");
    write_config_file(dir.path / "mod.py", "def f(x):\n    return x\n");
    (void)remember_previous_functions(dir.path.string(), {"mod.py"},
                                      make_files(), std::nullopt);
    (void)remember_previous_functions(dir.path.string(), {"other.py"},
                                      make_files(), std::nullopt);
    const auto store = dir.path / ".cognity_cache" / "v/cache/functions";
    auto updated_files = make_files();
    updated_files[0].functions[0].complexity = 5;
    const auto previous = remember_previous_functions(
      dir.path.string(), {"mod.py"}, updated_files, std::nullopt);
    check(previous.has_value() && previous->size() == 1 &&
            previous->begin()->second == 2,
          "multi entry previous map should return the old score");
    const std::string updated = read_file(store);
    int old_scores = 0;
    int new_scores = 0;
    bool parsed_store = false;
    std::size_t entry_count = 0;
    try {
      const auto parsed = nlohmann::json::parse(updated);
      const auto* entries = entries_of(parsed);
      if (entries != nullptr) {
        parsed_store = true;
        entry_count = entries->size();
        for (const auto& item : *entries) {
          if (!item.is_object()) continue;
          const auto functions = item.find("functions");
          if (functions == item.end() || !functions->is_array() ||
              functions->empty())
            continue;
          const auto& first = *functions->begin();
          const auto complexity = first.find("complexity");
          if (complexity == first.end()) continue;
          if (*complexity == 2) ++old_scores;
          if (*complexity == 5) ++new_scores;
        }
      }
    } catch (...) {
      parsed_store = false;
    }
    check(parsed_store && entry_count == 2,
          "multi entry store should keep both target sets");
    check(old_scores == 1 && new_scores == 1,
          "multi entry store should update only the selected entry");
    check(updated.find("\"complexity\":5") != std::string::npos,
          "multi entry store should write the updated complexity");
    const auto unchanged = remember_previous_functions(
      dir.path.string(), {"mod.py"}, updated_files, std::nullopt);
    check(unchanged.has_value() && unchanged->begin()->second == 5,
          "unchanged run should return the updated map");
    check(read_file(store) == updated,
          "unchanged multi entry store should stay byte-identical");
  }

  {
    ConfigTempDir dir("cache_invalid_sibling");
    write_config_file(dir.path / "mod.py", "def f(x):\n    return x\n");
    (void)remember_previous_functions(dir.path.string(), {"mod.py"},
                                      make_files(), std::nullopt);
    const auto store = dir.path / ".cognity_cache" / "v/cache/functions";
    std::string text = read_file(store);
    const std::string marker = "\"entries\": {";
    const auto pos = text.find(marker);
    check(pos != std::string::npos, "invalid sibling setup finds entries");
    if (pos != std::string::npos)
      text.insert(pos + marker.size(),
                  R"("bad": {"targets": , "functions": []},)");
    write_config_file(store, text);
    const auto previous = remember_previous_functions(
      dir.path.string(), {"mod.py"}, make_files(), std::nullopt);
    check(!previous.has_value(),
          "invalid sibling store should fall back and drop prior history");
    const std::string rewritten = read_file(store);
    check(rewritten.find("\"bad\"") == std::string::npos &&
            rewritten.find("\"complexity\":2") != std::string::npos,
          "invalid sibling store should be rewritten clean");
  }

  {
    ConfigTempDir dir("cache_empty_entries");
    write_config_file(dir.path / "mod.py", "def f(x):\n    return x\n");
    const auto store = dir.path / ".cognity_cache" / "v/cache/functions";
    write_config_file(store, "{\n  \"entries\": {}\n}");
    const auto previous = remember_previous_functions(
      dir.path.string(), {"mod.py"}, make_files(), std::nullopt);
    check(!previous.has_value(), "empty entries store has no history");
    const std::string updated = read_file(store);
    check(updated.find("\"complexity\":2") != std::string::npos,
          "empty entries store should gain the new entry");
    const auto again = remember_previous_functions(
      dir.path.string(), {"mod.py"}, make_files(), std::nullopt);
    check(again.has_value() && again->begin()->second == 2,
          "empty entries store should round-trip the new entry");
  }

  {
    ConfigTempDir dir("cache_escaped_whitespace");
    write_config_file(dir.path / "mod.py", "def f(x):\n    return x\n");
    const auto store = dir.path / ".cognity_cache" / "v/cache/functions";
    const std::string sibling =
      R"("a\"b\\c\u00e9": {"targets": [], "functions": []})";
    write_config_file(store,
                      "{\n  \"entries\": {\n    " + sibling + "\n  }\n}");
    const auto previous = remember_previous_functions(
      dir.path.string(), {"mod.py"}, make_files(), std::nullopt);
    check(!previous.has_value(), "whitespace store has no history");
    const std::string updated = read_file(store);
    check(updated.find(sibling) != std::string::npos,
          "escaped pretty-printed sibling should stay untouched");
    check(updated.find("\"complexity\":2") != std::string::npos,
          "whitespace store should gain the new entry");
  }

  {
    ConfigTempDir dir("cache_duplicate_keys");
    write_config_file(dir.path / "mod.py", "def f(x):\n    return x\n");
    const auto store = dir.path / ".cognity_cache" / "v/cache/functions";
    write_config_file(
      store,
      R"({"meta": 1, "meta": 2, "entries": {"k": {"targets": [], "functions": [], "updated_at": 1}, "k": {"targets": [], "functions": [], "updated_at": 2}}})");
    const auto previous = remember_previous_functions(
      dir.path.string(), {"mod.py"}, make_files(), std::nullopt);
    check(!previous.has_value(), "duplicate key store has no history");
    bool parsed_ok = false;
    bool meta_ok = false;
    bool dup_ok = false;
    try {
      const auto parsed = nlohmann::json::parse(read_file(store));
      meta_ok = parsed.value("meta", 0) == 2;
      const auto* entries = entries_of(parsed);
      if (entries != nullptr && entries->size() == 2) {
        const auto k = entries->find("k");
        dup_ok = k != entries->end() && k->is_object() &&
                 k->value("updated_at", 0) == 2;
      }
      parsed_ok = true;
    } catch (...) {
      parsed_ok = false;
    }
    check(parsed_ok && meta_ok && dup_ok,
          "duplicate keys should fall back to last-wins DOM parse");
  }

  {
    ConfigTempDir dir("cache_entry_limit");
    write_config_file(dir.path / "mod.py", "def f(x):\n    return x\n");
    const auto store = dir.path / ".cognity_cache" / "v/cache/functions";
    std::string content = R"({"entries":{)";
    for (int i = 0; i < 64; ++i) {
      if (i > 0) content += ',';
      content += R"("k)" + std::to_string(i) +
                 R"(":{"targets":[],"functions":[],"updated_at":)" +
                 std::to_string(i) + "}";
    }
    content += "}}";
    write_config_file(store, content);
    const auto previous = remember_previous_functions(
      dir.path.string(), {"mod.py"}, make_files(), std::nullopt);
    check(!previous.has_value(), "full store has no matching history");
    bool count_ok = false;
    bool target_ok = false;
    try {
      const auto parsed = nlohmann::json::parse(read_file(store));
      const auto* entries = entries_of(parsed);
      count_ok = entries != nullptr && entries->size() == 64;
      target_ok =
        read_file(store).find("\"complexity\":2") != std::string::npos;
    } catch (...) {
      count_ok = false;
    }
    check(count_ok && target_ok,
          "65th entry should prune through the DOM path");
  }

  {
    ConfigTempDir dir("cache_read_limit");
    write_config_file(dir.path / "mod.py", "def f(x):\n    return x\n");
    const auto store = dir.path / ".cognity_cache" / "v/cache/functions";
    (void)remember_previous_functions(dir.path.string(), {"mod.py"},
                                      make_files(), std::nullopt);
    bool boundary_ok = false;
    bool guarded = false;
    try {
      auto parsed = nlohmann::json::parse(read_file(store));
      parsed["pad"] = std::string(200, 'p');
      const std::string seeded = parsed.dump();
      write_config_file(store, seeded);
      const auto boundary =
        remember_previous_functions(dir.path.string(), {"mod.py"}, make_files(),
                                    std::nullopt, false, seeded.size());
      const std::string after_boundary = read_file(store);
      bool score_ok = false;
      if (boundary.has_value()) {
        const PreviousFunctions::key_type expected{"mod.py", "mod.py", "f"};
        const auto it = boundary->find(expected);
        score_ok = it != boundary->end() && it->second == 2;
      }
      boundary_ok = score_ok && after_boundary == seeded;
      const auto previous =
        remember_previous_functions(dir.path.string(), {"mod.py"}, make_files(),
                                    std::nullopt, false, seeded.size() - 1);
      const std::string rewritten = read_file(store);
      guarded = !previous.has_value() &&
                rewritten.find("\"pad\"") == std::string::npos &&
                rewritten.find("\"complexity\":2") != std::string::npos;
    } catch (...) {
      boundary_ok = false;
      guarded = false;
    }
    check(boundary_ok,
          "store at byte limit should keep history and file unchanged");
    check(guarded,
          "store over byte limit should discard history and drop extra fields");
  }

  {
    ConfigTempDir dir("cache_update_preserves_field");
    write_config_file(dir.path / "mod.py", "def f(x):\n    return x\n");
    const auto store = dir.path / ".cognity_cache" / "v/cache/functions";
    (void)remember_previous_functions(dir.path.string(), {"mod.py"},
                                      make_files(), std::nullopt);
    std::string key;
    try {
      const auto parsed = nlohmann::json::parse(read_file(store));
      const auto* entries = entries_of(parsed);
      if (entries != nullptr && !entries->empty()) key = entries->begin().key();
    } catch (...) {
      key.clear();
    }
    check(!key.empty(), "field preservation setup reads its cache key");
    std::error_code canonical_error;
    const auto canonical_target =
      std::filesystem::canonical(dir.path / "mod.py", canonical_error);
    const std::string expected_target =
      canonical_error ? std::string() : canonical_target.generic_string();
    check(!canonical_error, "fast-path setup resolves its target path");
    bool compact = false;
    bool field_ok = false;
    bool entry_ok = false;
    try {
      nlohmann::json root = nlohmann::json::object();
      root["pad"] = "keep";
      root["entries"] = nlohmann::json::object();
      nlohmann::json entry = nlohmann::json::object();
      entry["targets"] = nlohmann::json::array();
      entry["functions"] = nlohmann::json::array();
      entry["updated_at"] = 1;
      root["entries"][key] = entry;
      write_config_file(store, root.dump());
      (void)remember_previous_functions(dir.path.string(), {"mod.py"},
                                        make_files(), std::nullopt);
      const std::string updated = read_file(store);
      compact = updated.find('\n') == std::string::npos;
      field_ok = updated.find(R"("pad":"keep")") != std::string::npos;
      const auto parsed = nlohmann::json::parse(updated);
      const auto* entries = entries_of(parsed);
      if (entries != nullptr && entries->size() == 1) {
        const auto stored = entries->find(key);
        if (stored != entries->end() && stored->is_object()) {
          const auto functions = stored->find("functions");
          const auto targets = stored->find("targets");
          if (functions != stored->end() && functions->is_array() &&
              functions->size() == 1 && targets != stored->end() &&
              targets->is_array() && targets->size() == 1 &&
              (*targets)[0] == expected_target) {
            const auto& function = (*functions)[0];
            entry_ok = function.is_object() && function.size() == 4 &&
                       function.value("path", "") == "mod.py" &&
                       function.value("file_name", "") == "mod.py" &&
                       function.value("function_name", "") == "f" &&
                       function.value("complexity", 0) == 2;
          }
        }
      }
    } catch (...) {
      entry_ok = false;
    }
    check(compact, "fast-path update should keep compact store output");
    check(field_ok,
          "fast-path update should preserve unknown top-level fields");
    check(entry_ok,
          "fast-path update should replace the matching entry in place");
  }

  {
    ConfigTempDir dir("cache_update_limit_fallback");
    write_config_file(dir.path / "mod.py", "def f(x):\n    return x\n");
    const auto store = dir.path / ".cognity_cache" / "v/cache/functions";
    (void)remember_previous_functions(dir.path.string(), {"mod.py"},
                                      make_files(), std::nullopt);
    std::string key;
    try {
      const auto parsed = nlohmann::json::parse(read_file(store));
      const auto* entries = entries_of(parsed);
      if (entries != nullptr && !entries->empty()) key = entries->begin().key();
    } catch (...) {
      key.clear();
    }
    check(!key.empty(), "update limit setup reads its cache key");
    bool fallback_ok = false;
    try {
      nlohmann::json root = nlohmann::json::object();
      root["pad"] = std::string(420, 'p');
      root["entries"] = nlohmann::json::object();
      nlohmann::json entry = nlohmann::json::object();
      entry["targets"] = nlohmann::json::array();
      entry["functions"] = nlohmann::json::array();
      entry["updated_at"] = 1;
      root["entries"][key] = entry;
      const std::string seed_text = root.dump();
      write_config_file(store, seed_text);
      (void)remember_previous_functions(dir.path.string(), {"mod.py"},
                                        make_files(), std::nullopt, false,
                                        seed_text.size());
      const std::string rewritten = read_file(store);
      fallback_ok = rewritten.find("\n  \"entries\":") != std::string::npos &&
                    rewritten.find("\"complexity\":2") != std::string::npos;
    } catch (...) {
      fallback_ok = false;
    }
    check(fallback_ok,
          "update over byte limit should fall back to the DOM store");
  }

  {
    ConfigTempDir dir("cache_insert_limit_fallback");
    write_config_file(dir.path / "mod.py", "def f(x):\n    return x\n");
    const auto store = dir.path / ".cognity_cache" / "v/cache/functions";
    bool fallback_ok = false;
    try {
      nlohmann::json root = nlohmann::json::object();
      root["pad"] = std::string(420, 'p');
      root["entries"] = nlohmann::json::object();
      const std::string seed_text = root.dump();
      write_config_file(store, seed_text);
      const auto previous =
        remember_previous_functions(dir.path.string(), {"mod.py"}, make_files(),
                                    std::nullopt, false, seed_text.size());
      const std::string rewritten = read_file(store);
      fallback_ok = !previous.has_value() &&
                    rewritten.find("\n  \"entries\":") != std::string::npos &&
                    rewritten.find("\"complexity\":2") != std::string::npos;
    } catch (...) {
      fallback_ok = false;
    }
    check(fallback_ok,
          "insertion over byte limit should fall back to the DOM store");
  }

  {
    ConfigTempDir dir("cache_sorted_insert");
    write_config_file(dir.path / "mod.py", "def f(x):\n    return x\n");
    const auto store = dir.path / ".cognity_cache" / "v/cache/functions";
    write_config_file(
      store,
      R"({"entries":{"0":{"targets":[],"functions":[],"updated_at":1},"zz":{"targets":[],"functions":[],"updated_at":2}}})");
    const auto previous = remember_previous_functions(
      dir.path.string(), {"mod.py"}, make_files(), std::nullopt);
    check(!previous.has_value(), "sorted insert store has no history");
    const std::string updated = read_file(store);
    const auto complexity_pos = updated.find("\"complexity\":2");
    const auto zz_pos = updated.find("\"zz\"");
    bool parsed_ok = false;
    std::size_t count = 0;
    try {
      const auto parsed = nlohmann::json::parse(updated);
      const auto* entries = entries_of(parsed);
      if (entries != nullptr) {
        count = entries->size();
        parsed_ok = true;
      }
    } catch (...) {
      parsed_ok = false;
    }
    check(parsed_ok && count == 3 && complexity_pos != std::string::npos &&
            zz_pos != std::string::npos && complexity_pos < zz_pos,
          "sorted insert should place the new entry before the next key");
  }

  {
    ConfigTempDir dir("cache_prune_keeps_target");
    write_config_file(dir.path / "mod.py", "def f(x):\n    return x\n");
    const auto store = dir.path / ".cognity_cache" / "v/cache/functions";
    (void)remember_previous_functions(dir.path.string(), {"mod.py"},
                                      make_files(), std::nullopt);
    std::string key;
    try {
      const auto parsed = nlohmann::json::parse(read_file(store));
      const auto* entries = entries_of(parsed);
      if (entries != nullptr && !entries->empty()) key = entries->begin().key();
    } catch (...) {
      key.clear();
    }
    check(!key.empty(), "prune keep target should read its cache key");
    std::string content = R"({"entries":{)";
    for (int i = 0; i < 70; ++i) {
      if (i > 0) content += ',';
      content +=
        R"("z)" + std::to_string(i) +
        R"(":{"targets":[],"functions":[],"updated_at":9999999999999})";
    }
    content +=
      R"(,")" + key + R"(":{"targets":[],"functions":[],"updated_at":1}}})";
    write_config_file(store, content);
    auto updated_files = make_files();
    updated_files[0].functions[0].complexity = 5;
    (void)remember_previous_functions(dir.path.string(), {"mod.py"},
                                      updated_files, std::nullopt);
    bool keep_ok = false;
    bool count_ok = false;
    try {
      const auto parsed = nlohmann::json::parse(read_file(store));
      const auto* entries = entries_of(parsed);
      if (entries != nullptr) {
        count_ok = entries->size() == 64;
        const auto kept = entries->find(key);
        if (kept != entries->end() && kept->is_object()) {
          const auto functions = kept->find("functions");
          if (functions != kept->end() && functions->is_array() &&
              !functions->empty()) {
            const auto& function = (*functions)[0];
            keep_ok =
              function.is_object() && function.value("complexity", 0) == 5;
          }
        }
      }
    } catch (...) {
      keep_ok = false;
    }
    check(count_ok && keep_ok,
          "prune should keep the requested entry despite stale timestamps");
  }

  {
    bool pruned_ok = false;
    std::string error;
    try {
      const auto entry = []() {
        nlohmann::json value = nlohmann::json::object();
        value["targets"] = nlohmann::json::array();
        value["functions"] = nlohmann::json::array();
        value["updated_at"] = 1;
        return value;
      };
      CacheStore store;
      store.fields["pad"] = std::string(100, 'a');
      for (int i = 0; i < 65; ++i) {
        auto value = entry();
        value["updated_at"] = 9999999999999;
        store.entries["z" + std::to_string(i)] = std::move(value);
      }
      store.entries["keep"] = entry();
      store.prune("keep", 300);
      pruned_ok = store.entries.contains("keep") && store.entries.size() < 64 &&
                  store.serialize().size() <= 300;
    } catch (const std::exception& e) {
      pruned_ok = false;
      error = e.what();
    } catch (...) {
      pruned_ok = false;
      error = "unknown error";
    }
    check(pruned_ok,
          error.empty()
            ? "byte budget prune should drop entries to fit the store limit"
            : "byte budget prune should drop entries to fit the store limit: " +
                error);
  }

  return ok;
}

static CLI_PARSE_RESULT parse_test_args(std::vector<std::string> args) {
  return parse_arguments_relaxed(args);
}

static nlohmann::json parse_json_checked(const std::string& text) {
  try {
    return nlohmann::json::parse(text);
  } catch (const nlohmann::json::exception&) {
    return {};
  }
}

static bool expect_parse_throws(const std::vector<std::string>& args,
                                const char* label) {
  auto copy = args;
  try {
    (void)parse_arguments_relaxed(copy);
  } catch (const std::invalid_argument&) {
    return true;
  }
  std::cerr << "CLI parse should fail for " << label << "\n";
  return false;
}

static bool run_cli_tests() {
  bool ok = true;
  auto check = [&](bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "CLI test: " << message << "\n";
    ok = false;
  };

  {
    auto parsed = parse_test_args(
      {"src", "--failed", "--color", "yes", "--sort", "file_name", "--output",
       "-", "--output-format", "csv,json", "--top", "3", "--plain",
       "--no-ignore", "--report-ignored", "--force-exclude"});
    check(parsed.args.paths.size() == 1 && parsed.args.paths[0] == "src",
          "path should parse before options");
    check(parsed.has_failed && parsed.args.failed, "failed flag");
    check(parsed.has_color && parsed.args.color == ColorMode::Yes, "color yes");
    check(parsed.args.sort == NAME, "file_name sort maps to NAME");
    check(parsed.has_output && parsed.args.output == "-", "output dash");
    check(parsed.has_output_formats && parsed.args.output_formats.size() == 2 &&
            parsed.args.output_formats[0] == OutputFormat::Csv &&
            parsed.args.output_formats[1] == OutputFormat::Json,
          "comma output formats");
    check(parsed.has_top && parsed.args.top == 3, "top value");
    check(parsed.has_plain && parsed.args.plain, "plain flag");
    check(parsed.has_no_ignore && parsed.args.no_ignore, "no-ignore flag");
    check(parsed.has_report_ignored && parsed.args.report_ignored,
          "report-ignored flag");
    check(parsed.has_force_exclude && parsed.args.force_exclude,
          "force-exclude flag");
  }

  {
    auto parsed = parse_test_args(
      {"src", "--quiet=false", "--ignore-complexity=false", "--failed=true",
       "--staged=false", "--no-ignore=false", "--report-ignored=false",
       "--force-exclude=false", "--isolated=false", "--check-script=false",
       "--snapshot-create=false", "--snapshot-ignore=false",
       "--suggest-refactors=false", "--fix=false", "--dry-run=false"});
    check(parsed.has_quiet && !parsed.args.quiet, "quiet=false override");
    check(parsed.has_ignore_complexity && !parsed.args.ignore_complexity,
          "ignore-complexity=false override");
    check(parsed.has_failed && parsed.args.failed, "failed=true");
    check(parsed.has_staged && !parsed.args.staged, "staged=false");
    check(parsed.has_no_ignore && !parsed.args.no_ignore, "no-ignore=false");
    check(parsed.has_report_ignored && !parsed.args.report_ignored,
          "report-ignored=false");
    check(parsed.has_force_exclude && !parsed.args.force_exclude,
          "force-exclude=false");
    check(parsed.has_isolated && !parsed.args.isolated, "isolated=false");
    check(parsed.has_check_script && !parsed.args.check_script,
          "check-script=false");
    check(parsed.has_snapshot_create && !parsed.args.snapshot_create &&
            parsed.has_snapshot_ignore && !parsed.args.snapshot_ignore,
          "snapshot bool false");
    check(parsed.has_suggest_refactors && !parsed.args.suggest_refactors &&
            parsed.has_fix && !parsed.args.fix && parsed.has_dry_run &&
            !parsed.args.dry_run,
          "refactor bool false");
    auto plain_false = parse_test_args({"src", "--plain=false"});
    check(plain_false.has_plain && !plain_false.args.plain,
          "plain=false override");
  }

  {
    auto parsed =
      parse_test_args({"src", "-qf", "-C", "no", "-s", "desc", "-t", "2", "-d",
                       "main", "--detail", "low", "-e", "a,b", "-x", "c"});
    check(parsed.args.quiet && parsed.args.failed, "short cluster -qf");
    check(parsed.args.color == ColorMode::No, "short color value");
    check(parsed.args.sort == DESC, "short sort value");
    check(parsed.args.top == 2, "short top value");
    check(parsed.has_diff && parsed.args.diff == "main", "-d is diff");
    check(parsed.has_detail && parsed.args.detail == LOW,
          "--detail remains long-only");
    check(parsed.args.excludes.size() == 3 && parsed.args.excludes[0] == "a" &&
            parsed.args.excludes[1] == "b" && parsed.args.excludes[2] == "c",
          "exclude aliases and comma lists");
  }

  {
    auto parsed = parse_test_args(
      {"src", "-t5", "-Cno", "-sdesc", "-dmain", "-efoo,bar", "-lpy", "-qif"});
    check(parsed.args.top == 5, "attached short top value");
    check(parsed.args.color == ColorMode::No, "attached short color value");
    check(parsed.args.sort == DESC, "attached short sort value");
    check(parsed.has_diff && parsed.args.diff == "main",
          "attached short diff value");
    check(parsed.args.excludes.size() == 2 &&
            parsed.args.excludes[0] == "foo" &&
            parsed.args.excludes[1] == "bar",
          "attached short exclude value");
    check(parsed.args.languages.size() == 1 &&
            parsed.args.languages[0] == Language::Python,
          "attached short lang value");
    check(
      parsed.args.quiet && parsed.args.ignore_complexity && parsed.args.failed,
      "short bool cluster");
    parsed =
      parse_test_args({"src", "-qt5", "-xold", "-mx7", "-fw20", "-json"});
    check(parsed.args.quiet && parsed.args.top == 5,
          "cluster bool before attached value");
    check(parsed.args.excludes.size() == 1 && parsed.args.excludes[0] == "old",
          "attached old exclude alias");
    check(parsed.args.max_complexity_allowed == 7, "attached old max alias");
    check(parsed.args.max_function_width == 20,
          "attached old max fn width alias");
    check(parsed.args.output_json, "legacy json alias");
    parsed = parse_test_args({"src", "-mx", "5", "-fw=20", "-csv=false"});
    check(parsed.args.max_complexity_allowed == 5 &&
            parsed.args.max_function_width == 20 && parsed.has_output_csv &&
            !parsed.args.output_csv,
          "legacy aliases with equals and separate values");
    parsed = parse_test_args({"src", "--quiet=false"});
    check(parsed.has_quiet && !parsed.args.quiet, "quiet false presence flag");
  }

  {
    auto parsed = parse_test_args({"src",
                                   "--select",
                                   "C001,C002",
                                   "--select",
                                   "C003",
                                   "--ignore",
                                   "C007,C008",
                                   "--snapshot-create",
                                   "--snapshot-ignore",
                                   "--diff",
                                   "main",
                                   "--diff-only",
                                   "dev",
                                   "--staged",
                                   "--cache-dir",
                                   ".cache",
                                   "--suggest-refactors",
                                   "--fix",
                                   "--dry-run",
                                   "--explain",
                                   "C001"});
    check(parsed.has_select && parsed.args.select.size() == 3 &&
            parsed.args.select[2] == "C003",
          "select fields parse");
    check(parsed.has_ignore && parsed.args.ignore.size() == 2 &&
            parsed.args.ignore[1] == "C008",
          "ignore fields parse");
    check(parsed.has_snapshot_create && parsed.args.snapshot_create &&
            parsed.has_snapshot_ignore && parsed.args.snapshot_ignore,
          "snapshot fields parse");
    check(parsed.has_diff && parsed.args.diff == "main" &&
            parsed.has_diff_only && parsed.args.diff_only == "dev",
          "diff fields parse");
    check(parsed.has_staged && parsed.args.staged, "staged field parse");
    check(parsed.has_cache_dir && parsed.args.cache_dir == ".cache",
          "cache-dir field parse");
    check(parsed.has_suggest_refactors && parsed.args.suggest_refactors &&
            parsed.has_fix && parsed.args.fix && parsed.has_dry_run &&
            parsed.args.dry_run,
          "refactor fields parse");
    check(parsed.has_explain && parsed.args.explain == "C001",
          "explain field parse");
  }

  {
    auto parsed = parse_test_args(
      {"src", "--max-complexity-allowed", "7", "--output-format", "sarif",
       "--output-format", "gitlab", "--config", "ci.toml"});
    check(parsed.has_max_complexity && parsed.args.max_complexity_allowed == 7,
          "max-complexity-allowed parse");
    check(parsed.args.output_formats.size() == 2 &&
            parsed.args.output_formats[0] == OutputFormat::Sarif &&
            parsed.args.output_formats[1] == OutputFormat::Gitlab,
          "repeated output formats parse");
    check(parsed.has_config && parsed.args.config_path == "ci.toml",
          "config path parse");
  }

  {
    auto parsed = parse_test_args({"--quiet", "false"});
    check(parsed.args.quiet && parsed.args.paths.size() == 1 &&
            parsed.args.paths[0] == "false",
          "space-separated bool value stays a path");
    parsed = parse_test_args({"-mx", "5", "-json", "src"});
    check(parsed.args.max_complexity_allowed == 5 && parsed.args.output_json,
          "legacy aliases parse");
    check(parsed.args.paths.size() == 1 && parsed.args.paths[0] == "src",
          "paths after options parse");
    parsed = parse_test_args({"src", "--sort", "name"});
    check(parsed.args.sort == NAME, "old name sort alias");
    parsed = parse_test_args({"src"});
    check(parsed.args.sort == ASC, "default sort is asc");
    parsed = parse_test_args({"src", "-V"});
    check(parsed.has_version && parsed.args.show_version, "-V version alias");
  }

  check(expect_parse_throws({"src", "--color", "maybe"}, "invalid color"),
        "invalid color should throw");
  check(expect_parse_throws({"src", "--top", "0"}, "top zero"),
        "top zero should throw");
  check(expect_parse_throws({"src", "--output-format", "xml"},
                            "invalid output format"),
        "invalid output format should throw");
  check(expect_parse_throws({"src", "--sort", "sideways"}, "invalid sort"),
        "invalid sort should throw");
  check(expect_parse_throws({"src", "--failed=maybe"}, "invalid bool"),
        "invalid bool should throw");
  check(expect_parse_throws({"src", "--plain", "--quiet"}, "plain quiet"),
        "plain and quiet conflict");
  check(expect_parse_throws({"src", "--plain", "--quiet=false"},
                            "plain quiet false"),
        "plain and quiet=false conflict");
  check(expect_parse_throws({"src", "--plain=false", "--quiet"},
                            "plain false quiet"),
        "plain=false and quiet conflict");
  check(expect_parse_throws({"src", "--plain=false", "--quiet=false"},
                            "plain false quiet false"),
        "plain=false and quiet=false conflict");
  check(expect_parse_throws({"src", "--config", "a.toml", "--isolated"},
                            "config isolated"),
        "config and isolated conflict");

  {
    auto parsed = parse_test_args({"src", "--compat", "complexipy"});
    check(parsed.has_compat_complexipy && parsed.args.compat_complexipy,
          "--compat complexipy should enable compatibility mode");
    parsed = parse_test_args({"src", "--compat=complexipy"});
    check(parsed.has_compat_complexipy && parsed.args.compat_complexipy,
          "--compat=complexipy should enable compatibility mode");
    check(!parse_test_args({"src"}).args.compat_complexipy,
          "compatibility mode should be off by default");
    parsed = parse_test_args({"src", "--compat", "complexipy",
                              "--output-format", "json", "--output", "out.json",
                              "--snapshot-create", "--cache-dir", ".cache",
                              "--max-complexity-allowed", "7", "--isolated"});
    check(parsed.args.compat_complexipy && parsed.args.output == "out.json" &&
            parsed.has_output_formats &&
            parsed.args.output_formats.size() == 1 &&
            parsed.args.output_formats[0] == OutputFormat::Json &&
            parsed.has_snapshot_create && parsed.args.snapshot_create &&
            parsed.has_cache_dir && parsed.args.cache_dir == ".cache" &&
            parsed.args.max_complexity_allowed == 7 && parsed.has_isolated &&
            parsed.args.isolated,
          "--compat should combine with valid options");
    parsed =
      parse_test_args({"src", "--compat", "complexipy", "--config", "ci.toml"});
    check(parsed.args.compat_complexipy && parsed.has_config &&
            parsed.args.config_path == "ci.toml",
          "--compat should combine with --config");
    check(expect_parse_throws({"src", "--compat", "legacy"},
                              "invalid compat profile"),
          "invalid --compat value should throw");
    check(expect_parse_throws({"src", "--compat=legacy"},
                              "invalid attached compat profile"),
          "invalid --compat= value should throw");
    check(expect_parse_throws({"src", "--compat"}, "missing compat value"),
          "missing --compat value should throw");
    check(expect_parse_throws({"src", "--compat", "complexipy", "--config",
                               "a.toml", "--isolated"},
                              "compat config isolated"),
          "--compat should keep config and isolated conflict");
  }

  {
    ConfigTempDir dir("cli_wiring");
    write_config_file(
      dir.path / "complexipy.toml",
      "failed = false\ncolor = \"yes\"\noutput-format = [\"json\"]\n"
      "output = \"out/res.json\"\nno-ignore = true\nreport-ignored = true\n"
      "force-exclude = true\n");
    auto loaded = load_config(dir.path.string());
    check(loaded.config.loaded, "config should load");
    check(loaded.config.args.failed == false && loaded.config.present.failed,
          "failed config presence");
    check(
      loaded.config.args.color == ColorMode::Yes && loaded.config.present.color,
      "color config value");
    check(loaded.config.args.output_formats.size() == 1 &&
            loaded.config.args.output_formats[0] == OutputFormat::Json &&
            loaded.config.present.output_formats,
          "output-format config value");
    check(loaded.config.args.no_ignore && loaded.config.present.no_ignore &&
            loaded.config.args.report_ignored &&
            loaded.config.present.report_ignored &&
            loaded.config.args.force_exclude &&
            loaded.config.present.force_exclude,
          "ignore config values");
    check(loaded.config.output.has_value() &&
            *loaded.config.output == "out/res.json",
          "output config value");

    auto cli =
      parse_test_args({"a.py", "--failed=true", "--color=no", "--output-format",
                       "csv", "--output", "cli.csv", "--no-ignore=false",
                       "--report-ignored=false", "--force-exclude=false"});
    auto resolved = resolve_config(dir.path.string(), {}, cli);
    check(resolved.ok, "config merge should succeed");
    check(resolved.args.failed && resolved.args.color == ColorMode::No &&
            resolved.args.output_formats.size() == 1 &&
            resolved.args.output_formats[0] == OutputFormat::Csv &&
            resolved.args.output == "cli.csv" && !resolved.args.no_ignore &&
            !resolved.args.report_ignored && !resolved.args.force_exclude,
          "CLI values should override config values");

    cli = parse_test_args({"a.py"});
    auto inside = resolve_config(dir.path.string(), {}, cli);
    check(inside.ok, "valid config output inside project should resolve");
    write_config_file(dir.path / "complexipy.toml",
                      "output = \"../outside.json\"\n");
    auto rejected = resolve_config(dir.path.string(), {}, cli);
    check(!rejected.ok && text_has(rejected.error, "'output'"),
          "config output outside project rejected");
    auto override_cli = parse_test_args({"a.py", "--output", "safe.json"});
    auto allowed = resolve_config(dir.path.string(), {}, override_cli);
    check(allowed.ok, "CLI output should bypass config output validation");

    write_config_file(dir.path / "complexipy.toml",
                      "paths = [\"a.py\"]\nmax_complexity = 7\n");
    ConfigLoadOptions options;
    options.config_path = (dir.path / "complexipy.toml").string();
    auto named =
      resolve_config(dir.path.string(), options, parse_test_args({"a.py"}));
    check(named.ok && named.args.max_complexity_allowed == 7,
          "named config should resolve");
    ConfigLoadOptions isolated;
    isolated.isolated = true;
    write_config_file(dir.path / "complexipy.toml", "max_complexity = 1\n");
    auto iso = resolve_config(dir.path.string(), isolated,
                              parse_test_args({"a.py", "-mx", "9"}));
    check(iso.ok && iso.args.max_complexity_allowed == 9 && !iso.loaded,
          "isolated mode should ignore config files");
  }

  {
    auto analyze_lang = [](const std::string& code, Language lang,
                           const char* path, bool no_ignore, bool collect,
                           unsigned int max_allowed) {
      const LanguageInfo* info = language_info(lang);
      TsParser parser(ts_parser_new());
      ts_parser_set_language(parser.get(), info->grammar(path));
      return analyze_file_complexity(code, parser.get(), lang, false, no_ignore,
                                     collect, max_allowed);
    };
    auto analyze_opts = [&](const std::string& code, bool no_ignore,
                            bool collect, unsigned int max_allowed) {
      return analyze_lang(code, Language::Python, "a.py", no_ignore, collect,
                          max_allowed);
    };
    const std::string code =
      "# cognity: ignore\n"
      "def stale(x):\n"
      "    return x\n"
      "\n"
      "def live(x):  # complexipy: ignore\n"
      "    if x:\n"
      "        if x > 1:\n"
      "            return 1\n"
      "    return 0\n"
      "\n"
      "def normal(x):\n"
      "    return x\n";
    auto filtered = analyze_opts(code, false, true, 15);
    check(
      filtered.functions.size() == 1 && filtered.functions[0].name == "normal",
      "markers should hide functions by default");
    check(filtered.complexity == 0,
          "ignored functions should not add to the file score");
    check(filtered.ignored_locations.size() == 2 &&
            filtered.ignored_locations[0].line == 2 &&
            filtered.ignored_locations[0].comment == "# cognity: ignore" &&
            filtered.ignored_locations[1].line == 5 &&
            filtered.ignored_locations[1].comment == "# complexipy: ignore",
          "ignored locations should report def lines and normalized markers");
    check(filtered.removable_ignores.size() == 2 &&
            filtered.removable_ignores[0].function == "stale" &&
            filtered.removable_ignores[1].function == "live",
          "removable ignores should list functions under threshold");

    auto no_ignore = analyze_opts(code, true, true, 0);
    check(no_ignore.functions.size() == 3,
          "no-ignore should include suppressed functions");
    check(no_ignore.ignored_locations.size() == 2,
          "report markers still present under no-ignore");
    check(no_ignore.removable_ignores.size() == 1 &&
            no_ignore.removable_ignores[0].function == "stale",
          "threshold should filter stale markers");
    auto body_marker = analyze_opts(
      "def f(x):\n    # cognity: ignore\n    if x:\n        return 1\n", false,
      true, 15);
    check(body_marker.ignored_locations.empty(),
          "body marker should not be reported as whole-function suppression");
    auto decorator_marker = analyze_opts(
      "# cognity: ignore\n@deco\ndef decorated(x):\n    return x\n", false,
      true, 15);
    check(decorator_marker.functions.empty() &&
            decorator_marker.ignored_locations.size() == 1 &&
            decorator_marker.ignored_locations[0].line == 3,
          "decorator marker should attach to the def line");
    auto js_arrow = analyze_lang(
      "// cognity: ignore\nconst f =\n  (x) => {\n    if (x) return 1;\n  };\n"
      "const g = (x) => {\n  if (x) return 1;\n};\n",
      Language::JavaScript, "a.js", false, true, 15);
    check(js_arrow.functions.size() == 1 && js_arrow.functions[0].name == "g" &&
            js_arrow.ignored_locations.size() == 1 &&
            js_arrow.ignored_locations[0].line == 3 &&
            js_arrow.ignored_locations[0].comment == "// cognity: ignore" &&
            js_arrow.removable_ignores.size() == 1 &&
            js_arrow.removable_ignores[0].function == "f" &&
            js_arrow.removable_ignores[0].complexity == 1,
          "js declaration arrow marker reporting");
    auto ts_export = analyze_lang(
      "// cognity: ignore\n@dec\nexport function f(x: number): number {\n"
      "  if (x) return 1;\n  return 0;\n}\n"
      "export function g(x: number): number {\n"
      "  if (x) return 1;\n  return 0;\n}\n",
      Language::TypeScript, "a.ts", false, true, 15);
    check(ts_export.functions.size() == 1 &&
            ts_export.functions[0].name == "g" &&
            ts_export.ignored_locations.size() == 1 &&
            ts_export.ignored_locations[0].line == 3 &&
            ts_export.ignored_locations[0].comment == "// cognity: ignore" &&
            ts_export.removable_ignores.size() == 1 &&
            ts_export.removable_ignores[0].function == "f",
          "ts export decorator marker reporting");
    auto ts_decorator = analyze_lang(
      "class C {\n  // cognity: ignore\n  @dec\n"
      "  m(x: number): number {\n    if (x) return 1;\n    return 0;\n  }\n"
      "  n(x: number): number {\n    if (x) return 1;\n    return 0;\n  }\n}\n",
      Language::TypeScript, "a.ts", false, true, 15);
    check(ts_decorator.functions.size() == 1 &&
            ts_decorator.functions[0].name == "C::n" &&
            ts_decorator.ignored_locations.size() == 1 &&
            ts_decorator.ignored_locations[0].line == 4 &&
            ts_decorator.removable_ignores.size() == 1 &&
            ts_decorator.removable_ignores[0].function == "C::m",
          "ts method decorator marker reporting");
    auto cpp_template = analyze_lang(
      "// cognity: ignore\ntemplate <typename T>\nT f(T x) {\n"
      "  if (x) return x;\n  return x;\n}\n"
      "int g(int x) {\n  if (x) return 1;\n  return 0;\n}\n",
      Language::Cpp, "a.cpp", false, true, 15);
    check(cpp_template.functions.size() == 1 &&
            cpp_template.functions[0].name == "g" &&
            cpp_template.ignored_locations.size() == 1 &&
            cpp_template.ignored_locations[0].line == 3 &&
            cpp_template.ignored_locations[0].comment == "// cognity: ignore" &&
            cpp_template.removable_ignores.size() == 1 &&
            cpp_template.removable_ignores[0].function == "f",
          "cpp template marker reporting");
    auto c_ignored = analyze_lang(
      "// cognity: ignore\nint f(int x) {\n  if (x) return 1;\n"
      "  return 0;\n}\nint g(int x) {\n  if (x) return 1;\n  return 0;\n}\n",
      Language::C, "a.c", false, true, 15);
    check(c_ignored.functions.size() == 1 &&
            c_ignored.functions[0].name == "g" &&
            c_ignored.ignored_locations.size() == 1 &&
            c_ignored.ignored_locations[0].line == 2 &&
            c_ignored.removable_ignores.size() == 1 &&
            c_ignored.removable_ignores[0].function == "f",
          "c marker reporting");
    auto rust_ignored = analyze_lang(
      "// cognity: ignore\nfn f(x: i32) -> i32 {\n"
      "    if x > 0 { 1 } else { 0 }\n}\n"
      "fn g(x: i32) -> i32 {\n    if x > 0 { 1 } else { 0 }\n}\n",
      Language::Rust, "a.rs", false, true, 15);
    check(rust_ignored.functions.size() == 1 &&
            rust_ignored.functions[0].name == "g" &&
            rust_ignored.ignored_locations.size() == 1 &&
            rust_ignored.ignored_locations[0].line == 2 &&
            rust_ignored.removable_ignores.size() == 1 &&
            rust_ignored.removable_ignores[0].function == "f",
          "rust marker reporting");
    auto tsx_ignored = analyze_lang(
      "// cognity: ignore\nconst F = (x: number) => {\n"
      "  if (x) return 1;\n  return 0;\n};\n"
      "const G = (x: number) => {\n  if (x) return 1;\n  return 0;\n};\n",
      Language::TypeScript, "a.tsx", false, true, 15);
    check(tsx_ignored.functions.size() == 1 &&
            tsx_ignored.functions[0].name == "G" &&
            tsx_ignored.ignored_locations.size() == 1 &&
            tsx_ignored.ignored_locations[0].line == 2 &&
            tsx_ignored.removable_ignores.size() == 1 &&
            tsx_ignored.removable_ignores[0].function == "F",
          "tsx marker reporting");
  }

  {
    try {
      check(
        report::sha256_hex("abc") ==
          "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        "sha256 known vector");
      std::vector<report::Row> rows;
      FunctionComplexity fn{.name = "live",
                            .complexity = 3,
                            .row = 0,
                            .start_col = 0,
                            .end_col = 0,
                            .lines = {}};
      rows.push_back(report::Row{.file = "a.py", .fn = fn, .line_end = 5});
      const std::string expected_fingerprint =
        "750c7575fb236ddb74a21fe52676e54d200230546e8c70a4367abc4a8721dd0b";
      auto gitlab = parse_json_checked(report::serialize_gitlab(rows, 2));
      check(gitlab.is_array() && gitlab.size() == 1 &&
              gitlab[0]["check_name"] == "cognity/cognitive-complexity" &&
              gitlab[0]["fingerprint"] == expected_fingerprint &&
              gitlab[0]["severity"] == "minor" &&
              gitlab[0]["location"]["path"] == "a.py" &&
              gitlab[0]["location"]["lines"]["begin"] == 1,
            "gitlab default shape and fingerprint");
      auto compat_gitlab =
        parse_json_checked(report::serialize_gitlab(rows, 2, nullptr, true));
      check(
        compat_gitlab.is_array() && compat_gitlab.size() == 1 &&
          compat_gitlab[0]["check_name"] == "complexipy/cognitive-complexity" &&
          compat_gitlab[0]["fingerprint"] == expected_fingerprint &&
          compat_gitlab[0]["severity"] == "minor",
        "compat gitlab shape and fingerprint");
      check(report::serialize_gitlab(rows, 5) == "[]\n", "gitlab empty report");
      auto sarif = parse_json_checked(report::serialize_sarif(rows, 2));
      check(
        sarif["version"] == "2.1.0" &&
          sarif["runs"][0]["tool"]["driver"]["name"] == "cognity" &&
          sarif["runs"][0]["tool"]["driver"]["version"] == COGNITY_VERSION &&
          sarif["runs"][0]["tool"]["driver"]["informationUri"] ==
            "https://github.com/rohaquinlop/cognity" &&
          sarif["runs"][0]["tool"]["driver"]["rules"][0]["id"] == "CC001" &&
          sarif["runs"][0]["tool"]["driver"]["rules"][0]["name"] ==
            "CognitiveComplexity" &&
          sarif["runs"][0]["tool"]["driver"]["rules"][0]["helpUri"] ==
            "https://github.com/rohaquinlop/cognity/blob/main/README.md" &&
          sarif["runs"][0]["results"].size() == 1 &&
          sarif["runs"][0]["results"][0]["ruleId"] == "CC001" &&
          sarif["runs"][0]["results"][0]["level"] == "warning" &&
          sarif["runs"][0]["results"][0]["locations"][0]["physicalLocation"]
               ["region"]["endLine"] == 5 &&
          sarif["runs"][0]["results"][0]["locations"][0]["physicalLocation"]
               ["region"]["startLine"] == 1 &&
          sarif["runs"][0]["results"][0]["locations"][0]["logicalLocations"][0]
               ["name"] == "live",
        "sarif default shape");
      check(sarif["runs"][0]["results"][0]["partialFingerprints"].contains(
              "cognityFindingHash/v1") &&
              !sarif["runs"][0]["results"][0]["partialFingerprints"].contains(
                "complexipyFindingHash/v1") &&
              sarif["runs"][0]["results"][0]["partialFingerprints"]
                   ["cognityFindingHash/v1"] == expected_fingerprint,
            "sarif default fingerprint");
      auto compat_sarif =
        parse_json_checked(report::serialize_sarif(rows, 2, nullptr, true));
      check(
        compat_sarif["version"] == "2.1.0" &&
          compat_sarif["runs"][0]["tool"]["driver"]["name"] == "complexipy" &&
          compat_sarif["runs"][0]["tool"]["driver"]["version"] == "9.0.0" &&
          compat_sarif["runs"][0]["tool"]["driver"]["informationUri"] ==
            "https://complexipy.com/" &&
          compat_sarif["runs"][0]["tool"]["driver"]["rules"][0]["helpUri"] ==
            "https://complexipy.com/understanding-scores/" &&
          compat_sarif["runs"][0]["results"].size() == 1 &&
          compat_sarif["runs"][0]["results"][0]["ruleId"] == "CC001",
        "compat sarif metadata");
      check(
        compat_sarif["runs"][0]["results"][0]["partialFingerprints"].contains(
          "complexipyFindingHash/v1") &&
          !compat_sarif["runs"][0]["results"][0]["partialFingerprints"]
             .contains("cognityFindingHash/v1") &&
          compat_sarif["runs"][0]["results"][0]["partialFingerprints"]
                      ["complexipyFindingHash/v1"] == expected_fingerprint,
        "compat sarif fingerprint");
      auto empty_sarif = parse_json_checked(report::serialize_sarif(rows, 5));
      check(empty_sarif["runs"][0]["results"].empty(), "sarif empty results");
      std::vector<report::Row> uri_rows = rows;
      uri_rows[0].file = "src/my file#1?.py";
      auto uri_sarif = parse_json_checked(report::serialize_sarif(uri_rows, 2));
      check(uri_sarif["runs"][0]["results"][0]["locations"][0]
                     ["physicalLocation"]["artifactLocation"]["uri"] ==
              "src/my%20file%231%3F.py",
            "sarif uri percent encoding");
    } catch (const nlohmann::json::exception&) {
      check(false, "machine output JSON did not parse");
    }
  }

  {
    auto provider = make_python_rule_provider();
    const std::map<std::string, std::string> anchors = {
      {"C001", "#c001-flatten-nested-conditions"},
      {"C002", "#c002-loop-guards"},
      {"C003", "#c003-extract-helper-function"},
      {"C004", "#c004-split-dispatcher"},
      {"C005", "#c005-extract-predicate"},
      {"C011", "#c011-flatten-tryexcept"},
      {"C007", "#c007-collapsible-if"},
    };
    const std::string base =
      "https://github.com/rohaquinlop/cognity/blob/main/docs/"
      "refactoring-rules.md";
    for (const auto& rule : provider->rules()) {
      const auto it = anchors.find(rule.id);
      check(it != anchors.end() && rule.doc_url == base + it->second,
            "rule documentation URL");
    }
  }

  {
    ConfigTempDir dir("output_paths");
    std::vector<report::ResolvedOutput> resolved;
    std::string error;
    const std::vector<std::pair<OutputFormat, std::string>> filename_cases = {
      {OutputFormat::Csv, "cognity-results.csv"},
      {OutputFormat::Json, "cognity-results.json"},
      {OutputFormat::Gitlab, "cognity-results.gitlab.json"},
      {OutputFormat::Sarif, "cognity-results.sarif"},
    };
    for (const auto& [format, expected] : filename_cases) {
      check(std::string(report::default_output_filename(format)) == expected,
            "default output filename " + expected);
    }
    check(
      std::string(report::default_output_filename(OutputFormat::Csv, true)) ==
          "complexipy-results.csv" &&
        std::string(report::default_output_filename(
          OutputFormat::Json, true)) == "complexipy-results.json" &&
        std::string(report::default_output_filename(
          OutputFormat::Gitlab, true)) == "complexipy-results.gitlab.json" &&
        std::string(report::default_output_filename(
          OutputFormat::Sarif, true)) == "complexipy-results.sarif",
      "compat output filenames");
    check(
      !report::resolve_output_paths({OutputFormat::Csv, OutputFormat::Json},
                                    "-", dir.path.string(), resolved, error) &&
        text_has(error, "one report"),
      "stdout multi-format rejected");
    resolved.clear();
    check(!report::resolve_output_paths({OutputFormat::Csv, OutputFormat::Json},
                                        (dir.path / "out").string(),
                                        dir.path.string(), resolved, error),
          "multi-format without separator rejected");
    resolved.clear();
    const std::string out_dir = (dir.path / "out").string() + "/";
    check(report::resolve_output_paths({OutputFormat::Csv, OutputFormat::Json},
                                       out_dir, dir.path.string(), resolved,
                                       error) &&
            resolved.size() == 2 &&
            std::filesystem::path(resolved[0].path).filename() ==
              "cognity-results.csv" &&
            std::filesystem::path(resolved[1].path).filename() ==
              "cognity-results.json",
          "multi-format directory output");
    resolved.clear();
    check(report::resolve_output_paths({OutputFormat::Csv, OutputFormat::Json},
                                       out_dir, dir.path.string(), resolved,
                                       error, true) &&
            resolved.size() == 2 &&
            std::filesystem::path(resolved[0].path).filename() ==
              "complexipy-results.csv" &&
            std::filesystem::path(resolved[1].path).filename() ==
              "complexipy-results.json",
          "compat multi-format directory output");
    resolved.clear();
    const auto nested = dir.path / "nested" / "deep" / "r.json";
    check(report::resolve_output_paths({OutputFormat::Json}, nested.string(),
                                       dir.path.string(), resolved, error) &&
            resolved.size() == 1 &&
            std::filesystem::path(resolved[0].path) == nested,
          "single file output");
    resolved.clear();
    const auto compat_nested = dir.path / "compat" / "r.json";
    check(
      report::resolve_output_paths({OutputFormat::Json}, compat_nested.string(),
                                   dir.path.string(), resolved, error, true) &&
        resolved.size() == 1 &&
        std::filesystem::path(resolved[0].path) == compat_nested,
      "explicit output path in compat mode");
    resolved.clear();
    const auto default_json = dir.path / "results";
    check(report::resolve_output_paths({OutputFormat::Json}, "", ".", resolved,
                                       error) &&
            resolved.size() == 1 &&
            std::filesystem::path(resolved[0].path) ==
              (std::filesystem::path(".") / "cognity-results.json"),
          "default output path");
    resolved.clear();
    check(report::resolve_output_paths({OutputFormat::Json}, "", ".", resolved,
                                       error, true) &&
            resolved.size() == 1 &&
            std::filesystem::path(resolved[0].path) ==
              (std::filesystem::path(".") / "complexipy-results.json"),
          "compat default output path");
    (void)default_json;
  }

  {
    ConfigTempDir dir("sourcing_force");
    write_temp_file(dir.path / "migrations" / "m.py",
                    "def f(x):\n    return x\n");
    write_temp_file(dir.path / "src" / ".hidden" / "h.py",
                    "def h(x):\n    return x\n");
    write_temp_file(dir.path / "src" / ".gitignore", "ignored/\n");
    write_temp_file(dir.path / "src" / "ignored" / "g.py",
                    "def g(x):\n    return x\n");
    write_temp_file(dir.path / "src" / "a.py", "def a(x):\n    return x\n");
    std::error_code cwd_ec;
    auto original_cwd = std::filesystem::current_path(cwd_ec);
    std::filesystem::current_path(dir.path, cwd_ec);
    check(!cwd_ec, "change working directory for force-exclude test");
    std::vector<std::string> files;
    sourcing::collect_source_files_impl({"migrations/m.py"}, {},
                                        {"migrations/**"}, files, true);
    check(files.empty(), "force-exclude should drop explicit excluded file");
    files.clear();
    sourcing::collect_source_files_impl({"migrations/m.py"}, {},
                                        {"migrations/**"}, files, false);
    check(files.size() == 1, "explicit excluded file stays without force");
    files.clear();
    SourcingReport normal_report;
    sourcing::collect_source_files_impl({"src"}, {}, {}, files, false,
                                        &normal_report);
    check(files.size() == 1, "hidden files stay excluded");
    check(normal_report.ignored_files.empty(),
          "ignored collection stays gated when disabled");
    files.clear();
    SourcingReport report;
    sourcing::collect_source_files_impl({"src"}, {}, {}, files, false, &report,
                                        true);
    check(files.size() == 1, "hidden files stay excluded");
    check(report.ignored_files.size() == 2 &&
            std::ranges::any_of(
              report.ignored_files,
              [](const auto& path) { return text_has(path, "h.py"); }) &&
            std::ranges::any_of(
              report.ignored_files,
              [](const auto& path) { return text_has(path, "g.py"); }),
          "report should list hidden and ignored skipped files");
    files.clear();
    SourcingReport missing_report;
    sourcing::collect_source_files_impl({"missing.py"}, {}, {}, files, true,
                                        &missing_report);
    check(missing_report.missing_inputs.size() == 1 &&
            missing_report.missing_inputs[0] == "missing.py",
          "missing explicit input should be reported");
    files.clear();
    SourcingReport excluded_report;
    sourcing::collect_source_files_impl({"migrations/m.py"}, {},
                                        {"migrations/**"}, files, true,
                                        &excluded_report);
    check(excluded_report.excluded_explicit_file &&
            excluded_report.excluded_explicit_python,
          "explicit excluded Python file should be recorded");
    std::filesystem::current_path(original_cwd, cwd_ec);
  }

  return ok;
}

static bool run_fix_file_tests() {
  bool ok = true;
  auto check = [&](bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "Fix file test: " << message << "\n";
    ok = false;
  };
  const std::string original = "def a():\n    return 1\n";
  const std::string patched = "def a():\n    return 2\n";

  {
    ConfigTempDir dir("fix_atomic");
    const auto file = dir.path / "a.py";
    write_config_file(file, original);
#ifndef _WIN32
    std::error_code perm_ec;
    std::filesystem::permissions(
      file,
      std::filesystem::perms::owner_read | std::filesystem::perms::owner_write |
        std::filesystem::perms::group_read,
      std::filesystem::perm_options::replace, perm_ec);
    check(!perm_ec, "permission setup should succeed");
#endif
    std::string content;
    std::string error;
    check(
      read_fix_target_file(file.string(), dir.path.string(), content, error) &&
        content == original,
      "regular target should read raw bytes");
    check(write_fix_target_file(file.string(), dir.path.string(), original,
                                patched, error),
          "atomic replace should succeed");
    check(read_file(file) == patched, "atomic replace should update content");
    size_t entries = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir.path)) {
      (void)entry;
      ++entries;
    }
    check(entries == 1, "atomic replace should leave no temporary file");
#ifndef _WIN32
    const auto perms = std::filesystem::status(file).permissions();
    check((perms & std::filesystem::perms::owner_read) !=
              std::filesystem::perms::none &&
            (perms & std::filesystem::perms::owner_write) !=
              std::filesystem::perms::none &&
            (perms & std::filesystem::perms::group_read) !=
              std::filesystem::perms::none &&
            (perms & std::filesystem::perms::others_read) ==
              std::filesystem::perms::none,
          "atomic replace should preserve permissions");
#endif
  }

  {
    ConfigTempDir dir("fix_changed");
    const auto file = dir.path / "a.py";
    const std::string changed = "def a():\n    return 3\n";
    write_config_file(file, changed);
    std::string error;
    check(!write_fix_target_file(file.string(), dir.path.string(), original,
                                 patched, error),
          "changed disk file should be refused");
    check(text_has(error, "changed on disk"),
          "changed disk file error should name the change");
    check(read_file(file) == changed,
          "changed disk file should stay unchanged");
  }

  {
    ConfigTempDir dir("fix_outside");
    ConfigTempDir outside("fix_outside_victim");
    const auto root = dir.path / "root";
    std::filesystem::create_directories(root);
    const auto victim = outside.path / "victim.py";
    write_config_file(victim, original);
    std::string content;
    std::string error;
    check(!read_fix_target_file(victim.string(), root.string(), content, error),
          "outside-root target should be refused");
    check(text_has(error, "outside the directory"),
          "outside-root error should name the directory");
    check(!write_fix_target_file(victim.string(), root.string(), original,
                                 patched, error),
          "outside-root write should be refused");
    check(read_file(victim) == original,
          "outside-root file should stay unchanged");
  }

#ifndef _WIN32
  {
    ConfigTempDir dir("fix_symlink");
    const auto victim = dir.path / "real.py";
    const auto link = dir.path / "link.py";
    write_config_file(victim, original);
    std::error_code symlink_ec;
    std::filesystem::create_symlink(victim, link, symlink_ec);
    check(!symlink_ec, "symlink setup should succeed");
    std::string content;
    std::string error;
    check(
      !read_fix_target_file(link.string(), dir.path.string(), content, error),
      "symlink target should be refused");
    check(text_has(error, "symlink"),
          "symlink refusal should name the symlink");
    check(!write_fix_target_file(link.string(), dir.path.string(), original,
                                 patched, error),
          "symlink write should be refused");
    check(read_file(victim) == original,
          "symlink victim should stay unchanged");
  }
#endif

  {
    FixReport report;
    AppliedFix fix;
    fix.rule_id = "C007";
    fix.title = "Merge nested if statements";
    fix.line_start = 2;
    fix.line_end = 3;
    fix.replacement = "    if a and b:";
    fix.reduction = 5;
    fix.reduction_is_measured = false;
    report.applied.push_back(fix);
    LineMap map(3);
    check(format_fix_summary("a.py", report, false, map) ==
            "Fixed C007 at a.py:2-3 (-~5 complexity)",
          "unmeasured summary qualifier should match plan text");
    report.applied[0].reduction_is_measured = true;
    check(format_fix_summary("a.py", report, false, map) ==
            "Fixed C007 at a.py:2-3 (-5 complexity)",
          "measured summary should omit the estimate qualifier");
  }

  {
    std::string raw = "\xEF\xBB\xBF";
    raw += "lazy import os\ndef f(x):\n    if x:\n        return 1\n";
    SourceDecoding decoding = decode_source_pair(raw, Language::Python);
    check(decoding.decoded.size() == decoding.normalized.size(),
          "BOM source keeps decoded and normalized lengths aligned");
    RefactorPlan plan;
    plan.rule_id = "C007";
    plan.title = "Test";
    plan.applicability = Applicability::MachineApplicable;
    plan.line_start = 1;
    plan.line_end = 1;
    plan.column_start = 1;
    CodeSuggestion suggestion;
    suggestion.applicability = Applicability::MachineApplicable;
    suggestion.spliceable = true;
    suggestion.replacement = "pass;import os";
    plan.suggestion = suggestion;
    const FixReport report = apply_fixes_to_raw_source(
      raw, decoding.decoded, decoding.normalized, Language::Python, {plan},
      [](const std::string&) { return true; });
    check(report.applied.size() == 1, "BOM lazy fix should apply");
    check(text_has(report.patched, "lazy import os") &&
            !text_has(report.patched, "pass;"),
          "BOM lazy fix should restore the raw line");
    check(report.patched == raw,
          "BOM lazy fix should keep the BOM and raw line");
    RefactorPlan insert_plan = plan;
    insert_plan.line_start = 2;
    insert_plan.line_end = 2;
    CodeSuggestion insertion_suggestion;
    insertion_suggestion.applicability = Applicability::MachineApplicable;
    insertion_suggestion.spliceable = true;
    insertion_suggestion.replacement = "    if x:\n        return 1";
    insertion_suggestion.insertions.push_back(
      CodeInsertion{.before_line = 1, .text = "import os"});
    insert_plan.suggestion = insertion_suggestion;
    const FixReport insert_report = apply_fixes_to_raw_source(
      raw, decoding.decoded, decoding.normalized, Language::Python,
      {insert_plan}, [](const std::string&) { return true; });
    check(insert_report.applied.size() == 1, "BOM insertion fix should apply");
    check(insert_report.patched.starts_with("\xEF\xBB\xBF") &&
            insert_report.patched.find("\xEF\xBB\xBF", 3) == std::string::npos,
          "BOM insertion fix should keep a single leading BOM");
  }

  return ok;
}

static bool test_path_utils() {
  bool ok = true;
  auto check = [&](bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "Path utils test: " << message << "\n";
    ok = false;
  };
  const std::filesystem::path lexical_root = "project";
  const std::filesystem::path lexical_sibling = "project-other";
  check(path_utils::path_within_components(lexical_root, lexical_root),
        "component check should accept the root itself");
  check(
    path_utils::path_within_components(lexical_root, lexical_root / "src/a.py"),
    "component check should accept a child");
  check(
    !path_utils::path_within_components(lexical_root, lexical_sibling / "a.py"),
    "component check should reject a sibling prefix");
  check(!path_utils::path_within_components(lexical_root / "sub", lexical_root),
        "component check should reject a parent");
  const auto trailing = lexical_root / "sub";
  const auto trailing_text =
    trailing.string() +
    std::string(1,
                static_cast<char>(std::filesystem::path::preferred_separator));
  check(path_utils::normalize_path(trailing_text) == trailing,
        "normalize should remove a trailing separator");

  {
    ConfigTempDir base("path_utils");
    const auto project = base.path / "project";
    const auto project_sibling = base.path / "project-sibling";
    const auto target = project / "src/a.py";
    write_config_file(target, "def f():\n    return 0\n");
    std::filesystem::create_directories(project_sibling);

    check(path_utils::is_within_canonical(project, project),
          "canonical root should contain itself");
    check(path_utils::is_within_canonical(project, target),
          "canonical root should contain a child file");
    check(!path_utils::is_within_canonical(project, project_sibling),
          "canonical root should reject a sibling prefix");
    check(!path_utils::is_within_canonical(project, project_sibling / "a.py"),
          "canonical root should reject a sibling child");

    check(path_utils::is_within_project(project, "src/a.py"),
          "project check should accept a relative child");
    check(!path_utils::is_within_project(project, "../project-sibling/a.py"),
          "project check should reject a sibling escape");
    check(!path_utils::is_within_project(project, project_sibling / "a.py"),
          "project check should reject an absolute sibling");
    check(!path_utils::is_within_project(project, "../project-sibling"),
          "project check should reject a sibling escape");
    check(!path_utils::is_within_project(project, ".."),
          "project check should reject a parent escape");

    std::filesystem::path ancestor;
    check(path_utils::find_existing_ancestor(project / "missing/deep.py",
                                             ancestor) &&
            ancestor == project,
          "ancestor lookup should find the nearest existing directory");
    std::filesystem::path resolved;
    check(path_utils::resolve_with_canonical_prefix(project / "missing/deep.py",
                                                    resolved) &&
            resolved == std::filesystem::canonical(project) / "missing/deep.py",
          "canonical prefix should resolve missing children under the root");
  }
  return ok;
}

static bool test_markers() {
  bool ok = true;
  auto check = [&](bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "Marker test: " << message << "\n";
    ok = false;
  };
  markers::Match match;
  const std::string_view canonical = "# cognity: ignore";
  check(markers::parse_at(canonical, 2, match) && match.first == "cognity" &&
          !match.has_rule_list && match.end == canonical.size(),
        "canonical marker parse");
  const std::string_view rule_list = "# complexipy: ignore[C007, c001]";
  check(markers::parse_at(rule_list, 2, match) && match.has_rule_list &&
          match.rules.size() == 2 && match.rules[0] == "C007" &&
          match.rules[1] == "C001",
        "rule list parse");
  const std::string_view noqa = "// noqa: complexipy";
  check(markers::parse_at(noqa, 3, match) && match.first == "noqa",
        "noqa alias parse");
  check(!markers::comment_has_marker("noqa without a colon") &&
          !markers::comment_has_marker("xcognity: ignore"),
        "invalid marker detection");
  check(markers::strip_from_line("x = 1  # cognity: ignore") == "x = 1" &&
          markers::strip_from_line("# complexipy: ignore[C007]") == "",
        "line stripping");
  const std::string_view unclosed = "# cognity: ignore[C007";
  check(markers::parse_at(unclosed, 2, match) && !match.has_rule_list &&
          match.rules.empty() && match.end == 17,
        "unclosed bracket is not a rule list");
  check(markers::text_for("# cognity: ignore", "cognity", {}, false) ==
            "# cognity: ignore" &&
          markers::text_for("// noqa: complexipy", "noqa", {"C007", "C001"},
                            true) == "// noqa: complexipy[C007,C001]" &&
          markers::text_for("/* complexipy: ignore */", "complexipy", {},
                            false) == "/* complexipy: ignore */" &&
          markers::text_for("plain", "cognity", {}, false) == "cognity: ignore",
        "text_for comment styles");
  markers::Match found;
  const std::string_view multi = "// note\n// cognity: ignore[C007]\n";
  const auto row = markers::find_row(multi, 10, found);
  check(row.has_value() && *row == 11 && found.first == "cognity" &&
          found.rules.size() == 1 && found.rules[0] == "C007",
        "find_row locates the marker row");
  check(!markers::find_row("xcognity: ignore", 0, found).has_value(),
        "find_row skips a keyword inside a word");
  std::string text = "x = 1  # cognity: ignore";
  markers::neutralize_comment(text, text, 9, text.size());
  check(text == "x = 1  # xognity: ignore",
        "neutralize_comment blanks the keyword's first byte");
  return ok;
}

int main() {
  const std::vector<std::tuple<std::string, Language, unsigned int>>
    file_totals = {
      {"tests/src/python/test_main.py", Language::Python, 0},
      {"tests/src/python/test_for.py", Language::Python, 5},
      {"tests/src/python/test_for_assign.py", Language::Python, 1},
      {"tests/src/python/test_if.py", Language::Python, 3},
      {"tests/src/python/test_match.py", Language::Python, 1},
      {"tests/src/python/test_multiple_func.py", Language::Python, 0},
      {"tests/src/python/test_nested_func.py", Language::Python, 2},
      {"tests/src/python/test_recursive.py", Language::Python, 1},
      {"tests/src/python/test_ternary_op.py", Language::Python, 1},
      {"tests/src/python/test_try.py", Language::Python, 3},
      {"tests/src/python/test_try_nested.py", Language::Python, 13},
      {"tests/src/python/test_break_continue.py", Language::Python, 3},
      {"tests/src/python/test_class.py", Language::Python, 1},
      {"tests/src/python/test_decorator.py", Language::Python, 1},
      {"tests/src/python/test_while.py", Language::Python, 1},
      {"tests/src/python/test.py", Language::Python, 9},
      {"tests/src/python/test_elif_else.py", Language::Python, 22},
      {"tests/src/python/test_finally_with.py", Language::Python, 2},
      {"tests/src/python/test_match_case.py", Language::Python, 7},
      {"tests/src/python/test_loop_try_else.py", Language::Python, 6},
      {"tests/src/python/test_nested_def_nesting.py", Language::Python, 6},
      {"tests/src/python/test_except_match_nesting.py", Language::Python, 6},
      {"tests/src/python/test_ternary_nesting.py", Language::Python, 3},
      {"tests/src/python/test_ternary_branches.py", Language::Python, 6},
      {"tests/src/python/test_ternary_comment.py", Language::Python, 2},
      {"tests/src/python/test_return_value.py", Language::Python, 11},
      {"tests/src/python/test_bool_sequences.py", Language::Python, 22},
      {"tests/src/python/test_lambda_nesting.py", Language::Python, 8},
      {"tests/src/python/test_expr_sites.py", Language::Python, 17},
      {"tests/src/python/test_case_guard.py", Language::Python, 6},
      {"tests/src/python/test_decorator_rule.py", Language::Python, 12},
      {"tests/src/python/test_definition_headers.py", Language::Python, 3},
      {"tests/src/python/test_function_discovery.py", Language::Python, 3},
      {"tests/src/python/test_nested_definitions.py", Language::Python, 5},
      {"tests/src/python/test_bool_paren_comment.py", Language::Python, 1},
      {"tests/src/python/test_recursion.py", Language::Python, 10},
      {"tests/src/javascript/test_if.js", Language::JavaScript, 6},
      {"tests/src/javascript/test_switch_ternary.js", Language::JavaScript, 3},
      {"tests/src/javascript/test_ternary_nested.js", Language::JavaScript, 5},
      {"tests/src/javascript/test_bool_ops.js", Language::JavaScript, 9},
      {"tests/src/javascript/test_arrow.js", Language::JavaScript, 7},
      {"tests/src/javascript/test_headers.js", Language::JavaScript, 8},
      {"tests/src/javascript/test_bool_paren_comment.js", Language::JavaScript,
       1},
      {"tests/src/javascript/test_recursion.js", Language::JavaScript, 8},
      {"tests/src/javascript/test_recursion_bindings.js", Language::JavaScript,
       11},
      {"tests/src/javascript/test_module_bindings.js", Language::JavaScript,
       18},
      {"tests/src/typescript/test_if.ts", Language::TypeScript, 8},
      {"tests/src/typescript/test_expr_rules.ts", Language::TypeScript, 7},
      {"tests/src/typescript/test_recursion.ts", Language::TypeScript, 3},
      {"tests/src/typescript/test_recursion_bindings.ts", Language::TypeScript,
       2},
      {"tests/src/typescript/test_module_bindings.ts", Language::TypeScript, 5},
      {"tests/src/c/test_if.c", Language::C, 4},
      {"tests/src/c/test_ternary_nested.c", Language::C, 5},
      {"tests/src/c/test_bool_ops.c", Language::C, 9},
      {"tests/src/c/test_bool_paren_comment.c", Language::C, 1},
      {"tests/src/c/test_recursion.c", Language::C, 11},
      {"tests/src/c/test_unbraced_bodies.c", Language::C, 16},
      {"tests/src/c/test_switch_prelude.c", Language::C, 10},
      {"tests/src/cpp/test_if.cpp", Language::Cpp, 8},
      {"tests/src/cpp/test_operator.cpp", Language::Cpp, 3},
      {"tests/src/cpp/test_lambda.cpp", Language::Cpp, 6},
      {"tests/src/cpp/test_lambda_sites.cpp", Language::Cpp, 6},
      {"tests/src/cpp/test_lambda_statements.cpp", Language::Cpp, 6},
      {"tests/src/cpp/test_bool_ops.cpp", Language::Cpp, 4},
      {"tests/src/cpp/test_recursion.cpp", Language::Cpp, 3},
      {"tests/src/cpp/test_switch.cpp", Language::Cpp, 6},
      {"tests/src/cpp/test_ctor_dtor.cpp", Language::Cpp, 2},
      {"tests/src/cpp/test_method_out_of_class.cpp", Language::Cpp, 2},
      {"tests/src/cpp/test_template_method.cpp", Language::Cpp, 2},
      {"tests/src/cpp/test_template_out_of_class.cpp", Language::Cpp, 3},
      {"tests/src/cpp/test_template_free.cpp", Language::Cpp, 2},
      {"tests/src/cpp/test_for_range.cpp", Language::Cpp, 14},
      {"tests/src/cpp/test_unbraced_bodies.cpp", Language::Cpp, 7},
      {"tests/src/cpp/test_switch_prelude.cpp", Language::Cpp, 7},
      {"tests/src/python/test_ignore.py", Language::Python, 1},
      {"tests/src/javascript/test_ignore.js", Language::JavaScript, 1},
      {"tests/src/typescript/test_ignore.ts", Language::TypeScript, 1},
      {"tests/src/c/test_ignore.c", Language::C, 1},
      {"tests/src/cpp/test_ignore.cpp", Language::Cpp, 1},
      {"tests/src/rust/test_rules.rs", Language::Rust, 79},
      {"tests/src/rust/test_recursion.rs", Language::Rust, 14},
      {"tests/src/rust/test_ignore.rs", Language::Rust, 1},
      {"tests/src/rust/test_module.rs", Language::Rust, 4},
  };

  bool ok = true;
  for (const auto& [path, lang, exp] : file_totals) {
    unsigned int got = 0;
    try {
      got = compute_file_complexity_lang(path, lang);
    } catch (...) {
      std::cerr << "Exception while processing: " << path << "\n";
      ok = false;
      continue;
    }
    if (got != exp) {
      std::cerr << "Mismatch for " << path << ": expected " << exp << ", got "
                << got << "\n";
      ok = false;
    }
  }

  for (const auto& mc : module_cases()) {
    auto plain = analyze_file_full(mc.path, mc.lang, false);
    auto script = analyze_file_full(mc.path, mc.lang, true);
    if (plain.module_complexity != mc.plain_module ||
        script.module_complexity != mc.script_module) {
      std::cerr << "Module fixture " << mc.path << " expected "
                << mc.plain_module << "/" << mc.script_module << ", got "
                << plain.module_complexity << "/" << script.module_complexity
                << "\n";
      ok = false;
    }
    if (plain.complexity != mc.plain_total ||
        script.complexity != mc.script_total) {
      std::cerr << "Module fixture total " << mc.path << " expected "
                << mc.plain_total << "/" << mc.script_total << ", got "
                << plain.complexity << "/" << script.complexity << "\n";
      ok = false;
    }
    bool found_module = false;
    for (const auto& fn : script.functions) {
      if (fn.name != "<module>") continue;
      found_module = true;
      if (fn.row != 0 || fn.complexity != mc.script_module) {
        std::cerr << "Module row mismatch for " << mc.path << "\n";
        ok = false;
      }
    }
    if (!found_module) {
      std::cerr << "Missing module row for " << mc.path << "\n";
      ok = false;
    }
    for (const auto& [row, expected] : mc.script_lines) {
      const unsigned int got = module_row_cost(script.functions, row);
      if (got != expected) {
        std::cerr << "Module line cost " << mc.path << " row " << row
                  << " expected " << expected << ", got " << got << "\n";
        ok = false;
      }
    }
  }

  for (const auto& rc : rule_cases()) {
    std::map<std::string, unsigned int> seen;
    for (const auto& fn : analyze_file(rc.path, rc.lang)) {
      if (++seen[fn.name] != 1) {
        std::cerr << "Rule case " << rc.path << ": duplicate function "
                  << fn.name << "\n";
        ok = false;
        continue;
      }
      auto it = rc.functions.find(fn.name);
      if (it == rc.functions.end()) {
        std::cerr << "Rule case " << rc.path << ": unexpected function "
                  << fn.name << "\n";
        ok = false;
      } else if (it->second != fn.complexity) {
        std::cerr << "Rule case " << rc.path << ": " << fn.name << " expected "
                  << it->second << ", got " << fn.complexity << "\n";
        ok = false;
      }
    }
    for (const auto& name : rc.functions | std::views::keys) {
      if (!seen.contains(name)) {
        std::cerr << "Rule case " << rc.path << ": missing function " << name
                  << "\n";
        ok = false;
      }
    }
  }

  const auto try_nested =
    analyze_file("tests/src/python/test_try_nested.py", Language::Python);
  for (const auto& [row, exp] : std::map<unsigned int, unsigned int>{
         {16, 1},
         {20, 1},
       }) {
    unsigned int got = row_cost(try_nested, row);
    if (got != exp) {
      std::cerr << "Line cost mismatch for test_try_nested.py line " << row + 1
                << ": expected " << exp << ", got " << got << "\n";
      ok = false;
    }
  }

  const auto recursion =
    analyze_file("tests/src/python/test_recursion.py", Language::Python);
  for (const auto& [row, exp] : std::map<unsigned int, unsigned int>{
         {1, 1},
         {2, 0},
         {6, 1},
         {15, 1},
       }) {
    unsigned int got = row_cost(recursion, row);
    if (got != exp) {
      std::cerr << "Line cost mismatch for test_recursion.py line " << row + 1
                << ": expected " << exp << ", got " << got << "\n";
      ok = false;
    }
  }

  auto check_recursion = [&](const std::string& code, Language lang,
                             unsigned int exp) {
    unsigned int got = total(analyze_source(code, lang));
    if (got != exp) {
      std::cerr << "Recursion case mismatch: expected " << exp << ", got "
                << got << "\n"
                << code << "\n";
      ok = false;
    }
  };
  for (const auto& [code, exp] : recursion_cases())
    check_recursion(code, Language::Python, exp);
  for (const auto& [code, lang, exp] : c_recursion_cases())
    check_recursion(code, lang, exp);
  for (const auto& [code, exp] : rust_recursion_cases())
    check_recursion(code, Language::Rust, exp);
  const std::vector<std::pair<std::string, unsigned int>> rust_shadow_calls = {
    {"fn f(v: Option<i32>) {\n  if let Some(f) = v {\n    f();\n  }\n}\n", 2},
    {"fn f(v: i32) {\n  match v {\n    f => {\n      f();\n    }\n  }\n}\n", 3},
  };
  for (const auto& [code, row] : rust_shadow_calls) {
    const unsigned int got =
      row_cost(analyze_source(code, Language::Rust), row);
    if (got != 0) {
      std::cerr << "Rust shadowed call line cost expected 0, got " << got
                << "\n"
                << code << "\n";
      ok = false;
    }
  }
  const std::vector<std::pair<std::string, unsigned int>> range_for_calls = {
    {"int f(int n) {\n  for (auto f : xs) {\n    f(1);\n  }\n}\n", 0},
    {"int f(int n) {\n  for (auto [f, g] : m) {\n    f(1);\n  }\n}\n", 0},
    {"int f(int n) {\n  for (auto& [g, f] : m) {\n    f(1);\n  }\n}\n", 0},
    {"int f(int n) {\n  for (const auto& f : xs) {\n    f(1);\n  }\n}\n", 0},
    {"int f(int n) {\n  for (auto* f : xs) {}\n  f(1);\n}\n", 1},
    {"int f(int n) {\n  for (auto f :\n    f(1)) {}\n}\n", 1},
    {"int f(int n) {\n  for (auto g : xs) {\n    f(1);\n  }\n}\n", 1},
  };
  for (const auto& [code, exp] : range_for_calls) {
    unsigned int got = row_cost(analyze_source(code, Language::Cpp), 2);
    if (got != exp) {
      std::cerr << "Range-for recursion mismatch: expected " << exp << ", got "
                << got << "\n"
                << code << "\n";
      ok = false;
    }
  }

  {
    const std::size_t depth = 50000;
    auto repeat = [](const std::string& s, std::size_t n) {
      std::string out;
      out.reserve(s.size() * n);
      for (std::size_t i = 0; i < n; ++i) out += s;
      return out;
    };
    const std::vector<std::tuple<std::string, Language, unsigned int>> deep = {
      {"def f(a):\n    return a" + repeat("+a", depth) + "\n", Language::Python,
       0},
      {"def f(a):\n    return a" + repeat("()", depth) + "\n", Language::Python,
       0},
      {"def f(a):\n    return a" + repeat(" or a", depth) + "\n",
       Language::Python, 1},
      {"def f(a):\n    return " + repeat("[x for x in ", depth) + "a" +
         std::string(depth, ']') + "\n",
       Language::Python, 0},
      {"function f(a) {\n  return a" + repeat("+a", depth) + ";\n}\n",
       Language::JavaScript, 0},
      {"function f(a) {\n  return a" + repeat("()", depth) + ";\n}\n",
       Language::JavaScript, 0},
      {"function f(a) {\n  return a" + repeat(" || a", depth) + ";\n}\n",
       Language::JavaScript, 1},
      {"int f(int a) {\n  return a" + repeat("+a", depth) + ";\n}\n",
       Language::C, 0},
      {"int f(int a) {\n  return a" + repeat("()", depth) + ";\n}\n",
       Language::C, 0},
      {"int f(int a) {\n  return a" + repeat(" || a", depth) + ";\n}\n",
       Language::C, 1},
      {"def f(a):\n    return " + repeat("a or (a + (", depth) + "a" +
         repeat("))", depth) + "\n",
       Language::Python, static_cast<unsigned int>(depth)},
      {"function f(a) {\n  return " + repeat("a || (a + (", depth) + "a" +
         repeat("))", depth) + ";\n}\n",
       Language::JavaScript, static_cast<unsigned int>(depth)},
      {"int f(int a) {\n  return " + repeat("a || (a + (", depth) + "a" +
         repeat("))", depth) + ";\n}\n",
       Language::C, static_cast<unsigned int>(depth)},
    };
    for (const auto& [code, lang, expected] : deep) {
      if (total(analyze_source(code, lang)) != expected) {
        std::cerr << "Deep expression: wrong total for " << code.substr(0, 30)
                  << "\n";
        ok = false;
      }
    }
  }

  {
    const std::size_t count = 20000;
    std::string chain;
    for (std::size_t i = 0; i < count; ++i)
      chain += "def f" + std::to_string(i) + "():\n    return f" +
               std::to_string((i + 1) % count) + "()\n";
    if (total(analyze_source(chain, Language::Python)) != count) {
      std::cerr << "Recursion: 20000-def python cycle not fully detected\n";
      ok = false;
    }
  }

  {
    const std::size_t depth = 200000;
    std::string deep = "def f(a):\n    " + std::string(depth, '[') + "b" +
                       std::string(depth, ']') + " = a\n    match a:\n" +
                       "        case " + std::string(depth, '[') + "c" +
                       std::string(depth, ']') +
                       ":\n            pass\n    g = ";
    for (std::size_t i = 0; i < depth; ++i) deep += "lambda: ";
    deep += "a\n    return f(a)";
    for (int i = 0; i < 20000; ++i) deep += "+a";
    deep += '\n';
    TsParser parser(ts_parser_new());
    ts_parser_set_language(parser.get(),
                           language_info(Language::Python)->grammar(""));
    TsTree tree(ts_parser_parse_string(parser.get(), nullptr, deep.c_str(),
                                       static_cast<uint32_t>(deep.size())));
    if (PythonGSGBuilder()
          .recursive_defs(ts_tree_root_node(tree.get()), deep)
          .size() != 1) {
      std::cerr << "Recursion: call under a deep python expression missed\n";
      ok = false;
    }
  }

  {
    std::string deep = "function f(a, " + std::string(200000, '[') + "b" +
                       std::string(200000, ']') + ") {\n  return f(a)";
    for (int i = 0; i < 20000; ++i) deep += "+a";
    deep += ";\n}\n";
    TsParser parser(ts_parser_new());
    ts_parser_set_language(parser.get(),
                           language_info(Language::JavaScript)->grammar(""));
    TsTree tree(ts_parser_parse_string(parser.get(), nullptr, deep.c_str(),
                                       static_cast<uint32_t>(deep.size())));
    if (JavaScriptGSGBuilder()
          .recursive_defs(ts_tree_root_node(tree.get()), deep)
          .size() != 1) {
      std::cerr << "Recursion: call under a deep js expression missed\n";
      ok = false;
    }
  }

  {
    const std::size_t count = 20000;
    std::vector<uint32_t> starts(count);
    std::vector<std::vector<CallEdge>> edges(count);
    for (std::size_t i = 0; i < count; ++i) {
      starts[i] = static_cast<uint32_t>(i);
      edges[i].push_back({.callee = (i + 1) % count, .call = SourceLoc{}});
    }
    if (recursive_defs_from_graph(starts, edges).size() != count) {
      std::cerr << "Recursion: 20000-def cycle not fully detected\n";
      ok = false;
    }
    std::vector<std::vector<CallEdge>> chain = {
      {{.callee = 1, .call = SourceLoc{.row = 1}}},
      {{.callee = 2, .call = SourceLoc{.row = 2}}},
      {}};
    if (!recursive_defs_from_graph({0, 1, 2}, chain).empty()) {
      std::cerr << "Recursion: acyclic chain reported as recursive\n";
      ok = false;
    }
    std::vector<std::vector<CallEdge>> self = {
      {{.callee = 1, .call = SourceLoc{.row = 3}},
       {.callee = 0, .call = SourceLoc{.row = 4}}},
      {}};
    auto found = recursive_defs_from_graph({0, 1}, self);
    if (found.size() != 1 || found[0].call.row != 4) {
      std::cerr << "Recursion: self call not reported on its first call row\n";
      ok = false;
    }
  }

  {
    auto find_fn = [](const FileAnalysis& a,
                      const std::string& name) -> const FunctionComplexity* {
      for (const auto& fn : a.functions)
        if (fn.name == name) return &fn;
      return nullptr;
    };
    auto expect_module = [&](const std::string& code, Language lang,
                             unsigned int module, bool check_script,
                             const char* label) {
      auto a = analyze_source_full(code, lang, "", check_script);
      if (a.module_complexity != module) {
        std::cerr << "Module scope mismatch for " << label << ": expected "
                  << module << ", got " << a.module_complexity << "\n";
        ok = false;
      }
      if (check_script) {
        const auto* mod = find_fn(a, "<module>");
        if (mod == nullptr || mod->complexity != module || mod->row != 0) {
          std::cerr << "Missing or wrong <module> row for " << label << "\n";
          ok = false;
        }
      } else if (find_fn(a, "<module>") != nullptr) {
        std::cerr << "Unexpected <module> row for " << label << "\n";
        ok = false;
      }
    };

    const std::string py_module =
      "if a:\n    pass\n\ndef f(k=(x if a else b)):\n"
      "    if k:\n        return 1\n";
    expect_module(py_module, Language::Python, 2, false, "py module flow");
    expect_module(py_module, Language::Python, 2, true, "py module row");
    auto py_mod_full =
      analyze_source_full(py_module, Language::Python, "", true);
    if (py_mod_full.complexity != 3) {
      std::cerr << "Python module file total expected 3, got "
                << py_mod_full.complexity << "\n";
      ok = false;
    }
    expect_module("@deco(x if a else b)\ndef f():\n    pass\n",
                  Language::Python, 1, false, "py decorator header");
    const auto decorator_fns = analyze_source(
      "@deco\ndef f(x):\n    if x:\n        return 1\n    return 0\n",
      Language::Python);
    if (decorator_fns.size() != 1 || decorator_fns[0].name != "f" ||
        decorator_fns[0].complexity != 1 || decorator_fns[0].row != 0 ||
        row_cost(decorator_fns, 2) != 1) {
      std::cerr << "Python decorated function row mismatch\n";
      ok = false;
    }
    expect_module("class C(x if a else b):\n    pass\n", Language::Python, 1,
                  false, "py class base");
    const std::string py_class =
      "class C:\n"
      "    @deco(a if b else c)\n"
      "    def m(self, x=d if e else f):\n"
      "        if x:\n"
      "            return 1\n"
      "    y = g if h else i\n";
    expect_module(py_class, Language::Python, 2, false, "py class body off");
    expect_module(py_class, Language::Python, 3, true, "py class body on");
    expect_module("if a:\n    def f(x=b if c else d):\n        pass\n",
                  Language::Python, 3, false, "py header in module block");
    auto py_local = analyze_source_full(
      "def f():\n    class L:\n        y = a if b else c\n"
      "        def m(self):\n            if b:\n                pass\n"
      "    return L\n",
      Language::Python);
    const auto* local_f = find_fn(py_local, "f");
    if (local_f == nullptr || local_f->complexity != 3 ||
        py_local.module_complexity != 0) {
      std::cerr << "Python local class scope mismatch\n";
      ok = false;
    }

    const std::string py_class_conditional =
      "class C:\n"
      "    if X:\n"
      "        @deco(a if b else c)\n"
      "        def m(self):\n"
      "            pass\n";
    expect_module(py_class_conditional, Language::Python, 1, false,
                  "py conditional method header off");
    expect_module(py_class_conditional, Language::Python, 3, true,
                  "py conditional method header on");
    const std::string py_nested_class =
      "class C:\n"
      "    class D:\n"
      "        @deco(a if b else c)\n"
      "        def m(self):\n"
      "            pass\n";
    expect_module(py_nested_class, Language::Python, 1, false,
                  "py nested class method header off");
    expect_module(py_nested_class, Language::Python, 1, true,
                  "py nested class method header on");
    const std::string py_conditional_default =
      "class C:\n"
      "    if X:\n"
      "        def m(self, x=a if b else c):\n"
      "            pass\n";
    expect_module(py_conditional_default, Language::Python, 1, false,
                  "py conditional method default off");
    expect_module(py_conditional_default, Language::Python, 3, true,
                  "py conditional method default on");

    const std::string js_class_field_fn =
      "class C { h = (x = a ? b : c) => { if (x) return 1; }; }\n";
    const std::string js_wrapped_field_fn =
      "class C { h = ((x = a ? b : c) => { if (x) return 1; }); }\n";
    expect_module(js_wrapped_field_fn, Language::JavaScript, 1, false,
                  "js wrapped class field function header off");
    expect_module(js_wrapped_field_fn, Language::JavaScript, 1, true,
                  "js wrapped class field function header on");
    auto js_wrapped_full =
      analyze_source_full(js_wrapped_field_fn, Language::JavaScript, "", false);
    const auto* js_wrapped_h = find_fn(js_wrapped_full, "C::h");
    if (js_wrapped_h == nullptr || js_wrapped_h->complexity != 1 ||
        js_wrapped_full.complexity != 2) {
      std::cerr << "Wrapped JavaScript class field header mismatch\n";
      ok = false;
    }
    const std::string ts_decorator_comment =
      "class C {\n"
      "  @dec(a ? b : c)\n"
      "  // comment\n"
      "  m(x: number) { if (x) return 1; }\n"
      "}\n";
    expect_module(ts_decorator_comment, Language::TypeScript, 1, false,
                  "ts decorator comment off");
    expect_module(ts_decorator_comment, Language::TypeScript, 1, true,
                  "ts decorator comment on");
    expect_module("foo(() => { if (x) return 1; });\n", Language::JavaScript, 2,
                  false, "js anonymous callback");
    expect_module("class C { static { if (x) { } } }\n", Language::JavaScript,
                  0, false, "js static block off");
    expect_module("class C { static { if (x) { } } }\n", Language::JavaScript,
                  1, true, "js static block on");
    expect_module("foo({ a: () => { if (x) return 1; } });\n",
                  Language::JavaScript, 2, false,
                  "js object literal anonymous callback");
    const std::string ts_wrapped_field_fn =
      "class C { h = ((x: number = a ? b : c) => { if (x) return 1; }); }\n";
    expect_module(ts_wrapped_field_fn, Language::TypeScript, 1, false,
                  "ts wrapped class field function header off");
    expect_module(ts_wrapped_field_fn, Language::TypeScript, 1, true,
                  "ts wrapped class field function header on");
    expect_module(js_class_field_fn, Language::JavaScript, 1, false,
                  "js class field function header off");
    expect_module(js_class_field_fn, Language::JavaScript, 1, true,
                  "js class field function header on");
    auto js_field_full =
      analyze_source_full(js_class_field_fn, Language::JavaScript, "", false);
    const auto* js_h = find_fn(js_field_full, "C::h");
    if (js_h == nullptr || js_h->complexity != 1 ||
        js_field_full.complexity != 2) {
      std::cerr << "JavaScript class field function header mismatch\n";
      ok = false;
    }

    const std::string ts_issue =
      "function f(@dec(a ? b : c) x: number) { if (x) return 1; }\n"
      "class C {\n"
      "  @dec(a ? b : c)\n"
      "  m(x: number) { if (x) return 1; }\n"
      "  h = a && b;\n"
      "}\n";
    expect_module(ts_issue, Language::TypeScript, 2, false, "ts headers only");
    expect_module(ts_issue, Language::TypeScript, 3, true,
                  "ts class fields on");
    auto ts_full =
      analyze_source_full(ts_issue, Language::TypeScript, "", true);
    if (ts_full.complexity != 5) {
      std::cerr << "TypeScript module total expected 5, got "
                << ts_full.complexity << "\n";
      ok = false;
    }
    const std::string ts_class_header =
      "@clsDec(a ? b : c)\n"
      "class D extends Base(a ? b : c) {\n"
      "  @mdec(d ? e : f)\n"
      "  m(x: number = g ? h : i) { if (x) return 1; }\n"
      "  @fdec(j ? k : l)\n"
      "  h: number = m && n;\n"
      "}\n";
    expect_module(ts_class_header, Language::TypeScript, 4, false,
                  "ts class decorators");
    expect_module(ts_class_header, Language::TypeScript, 6, true,
                  "ts field decorator and value");
    expect_module(
      "namespace N {\n  const x = a && b;\n"
      "  function g(p: number = q ? r : s) { if (p) return 1; }\n}\n",
      Language::TypeScript, 2, false, "ts namespace module");

    expect_module("int g = a ? b : c && d;\n", Language::C, 2, false,
                  "c file initializer");
    expect_module("#pragma once\nint g = a && b;\n", Language::C, 1, false,
                  "c pragma once");
    expect_module("#ifndef G\n#define OTHER\nint g = a && b;\n#endif\n",
                  Language::C, 2, false,
                  "c non-guard preprocessor conditional");
    expect_module(
      "#ifndef G\n#define G\n#if INNER\nint g = a && b;\n#endif\n#endif\n",
      Language::C, 2, false, "c inner conditional inside include guard");
    const std::string cpp_nested_class_preproc =
      "struct S {\n"
      "#ifdef OUTER\n"
      "#ifdef INNER\n"
      "  int m(int y = a ? b : c) { if (y) return 1; return 0; }\n"
      "#endif\n"
      "#endif\n"
      "};\n";
    expect_module(cpp_nested_class_preproc, Language::Cpp, 1, false,
                  "cpp nested class preproc off");
    expect_module(cpp_nested_class_preproc, Language::Cpp, 1, true,
                  "cpp nested class preproc on");
    expect_module(
      "#ifdef OUTER\nint f(int x) { if (x) return 1; return 0; }\n"
      "#ifdef INNER\nint g = a && b;\n#endif\n#endif\n",
      Language::C, 2, false, "c mixed preprocessor function and module code");
    expect_module(
      "#ifdef OUTER\n"
      "int f(int x) { // cognity: ignore\n"
      "  if (x) return 1;\n"
      "  return 0;\n"
      "}\n"
      "#ifdef INNER\nint g = a && b;\n#endif\n#endif\n",
      Language::C, 4, false, "c ignored function preprocessor ownership");
    expect_module("int f(int x = a ? b : c) { if (x) return 1; }\n",
                  Language::Cpp, 1, false, "cpp default argument");
    const std::string cpp_class =
      "struct S {\n"
      "  int h = e ? f : g;\n"
      "  int m(int y = c ? d : e) { if (y) return 1; }\n"
      "};\n";
    expect_module(cpp_class, Language::Cpp, 1, false, "cpp class fields off");
    expect_module(cpp_class, Language::Cpp, 2, true, "cpp class fields on");
    const std::string cpp_nested_struct =
      "struct Outer {\n"
      "  struct Inner {\n"
      "    int x = a ? b : c;\n"
      "  };\n"
      "};\n";
    expect_module(cpp_nested_struct, Language::Cpp, 0, false,
                  "cpp nested struct declaration off");
    expect_module(cpp_nested_struct, Language::Cpp, 1, true,
                  "cpp nested struct declaration on");
    const std::string cpp_class_template =
      "struct S {\n"
      "  template <class T> static constexpr int h = a ? b : c;\n"
      "};\n";
    expect_module(cpp_class_template, Language::Cpp, 0, false,
                  "cpp class template field off");
    expect_module(cpp_class_template, Language::Cpp, 1, true,
                  "cpp class template field on");
    auto cpp_full = analyze_source_full(cpp_class, Language::Cpp, "", true);
    const auto* pm = find_fn(cpp_full, "S::m");
    if (pm == nullptr || pm->complexity != 1 || cpp_full.complexity != 3) {
      std::cerr << "C++ class scope mismatch\n";
      ok = false;
    }
  }

  {
    auto names = [](const std::string& code, Language lang) {
      std::vector<std::string> out;
      for (const auto& fn : analyze_source(code, lang)) out.push_back(fn.name);
      std::ranges::sort(out);
      return out;
    };
    auto expect_names = [&](const std::string& code, Language lang,
                            std::vector<std::string> expected,
                            const char* label) {
      std::ranges::sort(expected);
      if (names(code, lang) != expected) {
        std::cerr << "Ignore markers mismatch for " << label << "\n";
        ok = false;
      }
    };
    expect_names(
      "def a(x):  # cognity: ignore\n    if x:\n        return 1\n"
      "def b(x):  # complexipy: ignore because legacy\n    if x:\n"
      "        return 1\n"
      "def c(x):  # noqa: complexipy - reason\n    if x:\n        return 1\n"
      "# official: ignore\ndef d(x):\n    if x:\n        return 1\n"
      "def e(x):  # cognity: ignored\n    if x:\n        return 1\n",
      Language::Python, {"d", "e"}, "python marker variants");
    expect_names(
      "def f(\n    a,\n    b,  # cognity: ignore\n):\n    if a:\n"
      "        return 1\n"
      "def g(x):\n    # cognity: ignore\n    if x:\n        return 1\n"
      "s = \"# cognity: ignore\"\n"
      "@dec(\"cognity: ignore\")\ndef h(x):\n    if x:\n        return 1\n",
      Language::Python, {"g", "h"}, "python comment context");
    expect_names(
      "# cognity: ignore\n@deco\ndef f(\n    a,\n):\n    if a:\n"
      "        return 1\n"
      "def g(a):  # cognity: ignore[C001]\n    if a:\n        return 1\n"
      "def stale():  # cognity: ignore\n    pass\n",
      Language::Python, {"g"}, "python decorator rule list and stale");
    auto ignored_header = analyze_source_full(
      "# cognity: ignore\n@deco(a if b else c)\n"
      "def f(x=d if e else g):\n    if x:\n        return 1\n",
      Language::Python);
    if (!ignored_header.functions.empty() ||
        ignored_header.module_complexity != 2) {
      std::cerr << "Ignored function header module score changed\n";
      ok = false;
    }
    const std::string js_src =
      "// cognity: ignore\nfunction a(x) { if (x) return 1; }\n"
      "/* cognity: ignore */\nfunction b(x) { if (x) return 1; }\n"
      "function c(x) { // noqa: complexipy\n  if (x) return 1; }\n"
      "const s = \"// cognity: ignore\";\n"
      "function d(x) {\n  // cognity: ignore\n  if (x) return 1; }\n"
      "exports.e = (x) => {\n  /* complexipy: ignore */\n"
      "  if (x) return 1;\n};\n";
    expect_names(js_src, Language::JavaScript, {"d", "exports::e"},
                 "javascript marker forms");
    const std::string ts_src =
      "class C {\n"
      "  /* cognity: ignore */\n"
      "  @dec\n"
      "  m(a: number) { if (a) return 1; }\n"
      "  @dec(a ? b : c) // noqa: complexipy\n"
      "  n(a: number) { if (a) return 1; }\n"
      "  o(a: number) { if (a) return 1; }\n"
      "}\n";
    expect_names(ts_src, Language::TypeScript, {"C::o"},
                 "typescript method decorators");
    const std::string c_src =
      "// cognity: ignore\nint a(int x) { if (x) return 1; return 0; }\n"
      "/* complexipy: ignore */\nint b(\n  int x\n) {\n"
      "  if (x) return 1;\n  return 0;\n}\n"
      "int c(int x) { if (x) return 1; return 0; }\n";
    const std::string rust_src =
      "// cognity: ignore\nfn a(x: bool) { if x { } }\n"
      "/* complexipy: ignore */\nfn b(x: bool) { if x { } }\n"
      "fn c(x: bool) { // noqa: complexipy\n  if x { }\n}\n"
      "fn d(x: bool) {\n  // cognity: ignore\n  if x { }\n}\n"
      "/// cognity: ignore\nfn e(x: bool) { if x { } }\n";
    expect_names(rust_src, Language::Rust, {"d"}, "rust markers");
    expect_names(c_src, Language::C, {"c"}, "c markers");
    const std::string cpp_src =
      "// cognity: ignore\nint a(int x) { if (x) return 1; return 0; }\n"
      "struct S {\n  /* noqa: complexipy */\n"
      "  int m(int x) { if (x) return 1; return 0; }\n"
      "  int n(int x) { if (x) return 1; return 0; }\n"
      "};\n";
    expect_names(cpp_src, Language::Cpp, {"S::n"}, "cpp markers");
    auto bom_ignored = analyze_source_full(
      "\xEF\xBB\xBF"
      "# cognity: ignore\ndef f(x):\n    if x:\n        return 1\n",
      Language::Python);
    if (!bom_ignored.functions.empty()) {
      std::cerr << "Python BOM standalone ignore marker failed\n";
      ok = false;
    }
    auto py_ignored_method = analyze_source_full(
      "class C:\n"
      "    @deco(a if b else c)\n"
      "    def m(self, x=d if e else f):  # cognity: ignore\n"
      "        if x:\n"
      "            return 1\n",
      Language::Python);
    if (!py_ignored_method.functions.empty() ||
        py_ignored_method.module_complexity != 2) {
      std::cerr << "Ignored Python method header module score changed\n";
      ok = false;
    }
    auto js_ignored_header = analyze_source_full(
      "// cognity: ignore\n"
      "function a(x = b ? c : d) { if (x) return 1; }\n",
      Language::JavaScript);
    if (!js_ignored_header.functions.empty() ||
        js_ignored_header.module_complexity != 1) {
      std::cerr << "Ignored JavaScript function header module score changed\n";
      ok = false;
    }
    auto ts_ignored_header = analyze_source_full(
      "class C {\n"
      "  // cognity: ignore\n"
      "  @dec(a ? b : c)\n"
      "  m(x: number = d ? e : f) { if (x) return 1; }\n"
      "}\n",
      Language::TypeScript);
    if (!ts_ignored_header.functions.empty() ||
        ts_ignored_header.module_complexity != 2) {
      std::cerr << "Ignored TypeScript method header module score changed\n";
      ok = false;
    }
    auto cpp_ignored_header = analyze_source_full(
      "// cognity: ignore\n"
      "int a(int x = b ? c : d) { if (x) return 1; return 0; }\n",
      Language::Cpp);
    if (!cpp_ignored_header.functions.empty() ||
        cpp_ignored_header.module_complexity != 1) {
      std::cerr << "Ignored C++ function header module score changed\n";
      ok = false;
    }
    expect_names(
      "// cognity: ignore\nconst f =\n  (x) => {\n"
      "    if (x) return 1;\n  };\n"
      "const g = // cognity: ignore\n  (x) => {\n"
      "    if (x) return 1;\n  };\n"
      "// cognity: ignore\nconst\n  m = (x) => {\n"
      "    if (x) return 1;\n  };\n",
      Language::JavaScript, {}, "javascript multiline variable markers");
    expect_names(
      "class C {\n"
      "  // cognity: ignore\n"
      "  h =\n"
      "    (x: number) => {\n"
      "      if (x) return 1;\n"
      "    };\n"
      "  k = // cognity: ignore\n"
      "    (x: number) => {\n"
      "      if (x) return 1;\n"
      "    };\n"
      "}\n",
      Language::TypeScript, {}, "typescript multiline field markers");
    auto expect_ignored_recursion = [&](const std::string& code, Language lang,
                                        const char* label) {
      auto fns = analyze_source(code, lang);
      if (fns.size() != 1 || fns[0].name != "b" || fns[0].complexity != 1) {
        std::cerr << "Ignored recursion mismatch for " << label << "\n";
        ok = false;
      }
    };
    expect_ignored_recursion(
      "# cognity: ignore\ndef a(x):\n    return b(x)\n"
      "def b(x):\n    return a(x)\n",
      Language::Python, "python");
    expect_ignored_recursion(
      "// cognity: ignore\nfunction a(x) { return b(x); }\n"
      "function b(x) { return a(x); }\n",
      Language::JavaScript, "javascript");
    expect_ignored_recursion(
      "// cognity: ignore\nfunction a(x: number): number { return b(x); }\n"
      "function b(x: number): number { return a(x); }\n",
      Language::TypeScript, "typescript");
    const std::string c_ignored_recursion =
      "// cognity: ignore\nint a(int n) { return b(n); }\n"
      "int b(int n) { return a(n); }\n";
    expect_ignored_recursion(c_ignored_recursion, Language::C, "c");
    expect_ignored_recursion(c_ignored_recursion, Language::Cpp, "cpp");
    expect_ignored_recursion(
      "// cognity: ignore\nfn a(x: i32) { b(x); }\n"
      "fn b(x: i32) { a(x); }\n",
      Language::Rust, "rust");
  }

  {
    auto rejects = [&](const std::string& code, Language lang,
                       const char* label) {
      try {
        (void)analyze_source(code, lang);
        std::cerr << "Parse/encoding case was accepted: " << label << "\n";
        ok = false;
      } catch (const std::runtime_error&) {
        return;
      }
    };
    rejects("def f(:\n    pass\n", Language::Python, "python syntax error");
    rejects("function f( {\n", Language::JavaScript, "javascript syntax error");
    rejects("const x = ;\n", Language::TypeScript, "typescript syntax error");
    rejects("int f( {\n", Language::C, "c syntax error");
    rejects("int f( {\n", Language::Cpp, "cpp syntax error");
    rejects("fn f( {\n", Language::Rust, "rust syntax error");
    rejects("int f() { return 1 }\n", Language::C, "c missing node");
    std::string latin = "# -*- coding: latin-1 -*-\ndef caf";
    latin.push_back(static_cast<char>(0xE9));
    latin += "():\n    if a:\n        return 1\n";
    auto latin_fns = analyze_source(latin, Language::Python);
    if (latin_fns.size() != 1 || latin_fns[0].name != "caf\xC3\xA9" ||
        latin_fns[0].complexity != 1) {
      std::cerr << "Python latin-1 cookie decoding failed\n";
      ok = false;
    }

    const std::string bom =
      "\xEF\xBB\xBF"
      "def bom():\n    if a:\n        return 1\n";
    auto bom_fns = analyze_source(bom, Language::Python);
    if (bom_fns.size() != 1 || bom_fns[0].name != "bom" ||
        bom_fns[0].complexity != 1) {
      std::cerr << "Python UTF-8 BOM decoding failed\n";
      ok = false;
    }

    std::string invalid_utf8 = "def f():\n    x = \"";
    invalid_utf8.push_back(static_cast<char>(0xFF));
    invalid_utf8 += "\"\n";
    rejects(invalid_utf8, Language::Python, "python invalid UTF-8");
    rejects(invalid_utf8, Language::JavaScript, "javascript invalid UTF-8");
    rejects("# coding: utf-7\nx = 1\n", Language::Python, "utf-7 cookie");
    rejects("# coding: cp125-bogus\nx = 1\n", Language::Python,
            "unknown cp125 family codec");
    rejects("# coding: latin_bogus\nx = 1\n", Language::Python,
            "unknown latin family codec");
    rejects("# coding: cp125999\nx = 1\n", Language::Python,
            "out of range cp125 codec");
    rejects("# coding: windows_12599\nx = 1\n", Language::Python,
            "out of range windows_125 codec");
    rejects("# coding: iso8859_99\nx = 1\n", Language::Python,
            "out of range iso8859 codec");
    rejects("# coding: latin999\nx = 1\n", Language::Python,
            "out of range latin codec");
    rejects("# coding: cp1252_1987\nx = 1\n", Language::Python,
            "bogus cp125 year suffix");
    rejects("# coding: latin_2_1987\nx = 1\n", Language::Python,
            "bogus latin year suffix");
    rejects("# coding: iso_8859_2_9999\nx = 1\n", Language::Python,
            "bogus iso year suffix");
    rejects("# coding: utf.8\nx = 1\n", Language::Python,
            "dotted utf canonical name");
    rejects("# coding: latin.1\nx = 1\n", Language::Python,
            "dotted latin canonical name");
    rejects("# coding: utf.8.sig\nx = 1\n", Language::Python,
            "dotted utf sig canonical name");
    rejects("# coding: shift.jis\nx = 1\n", Language::Python,
            "dotted shift_jis canonical name");
    rejects("# coding: iso--latin--1\nx = 1\n", Language::Python,
            "double punctuation latin cookie");
    rejects("# coding: utf--8-foo\nx = 1\n", Language::Python,
            "double punctuation utf cookie");
    rejects("# coding: latin--1-bogus\nx = 1\n", Language::Python,
            "double punctuation latin prefix cookie");
    std::string cp1252_bad = "# coding: cp1252\nx = '";
    cp1252_bad.push_back(static_cast<char>(0x93));
    cp1252_bad += "'\n";
    rejects(cp1252_bad, Language::Python, "cp1252 non-ASCII byte");
    rejects(
      "\xEF\xBB\xBF"
      "# coding: latin-1\nx = 1\n",
      Language::Python, "BOM with latin-1 cookie");
    try {
      auto ascii_fns = analyze_source(
        "# coding: cp1252\ndef f():\n    if a:\n        return 1\n",
        Language::Python);
      if (ascii_fns.size() != 1 || ascii_fns[0].complexity != 1) {
        std::cerr << "ASCII-compatible cookie failed for ASCII source\n";
        ok = false;
      }
      std::string second_line_src =
        "#!/usr/bin/env python\n# coding: latin-1\ndef caf";
      second_line_src.push_back(static_cast<char>(0xE9));
      second_line_src += "():\n    if a:\n        return 1\n";
      auto second_line_fns = analyze_source(second_line_src, Language::Python);
      if (second_line_fns.size() != 1 ||
          second_line_fns[0].name != "caf\xC3\xA9" ||
          second_line_fns[0].complexity != 1) {
        std::cerr << "Second-line coding cookie failed\n";
        ok = false;
      }
      const std::vector<std::string> latin_aliases = {"iso8859", "csisolatin1",
                                                      "ibm819", "iso_ir_100"};
      for (const auto& alias : latin_aliases) {
        std::string src = "# coding: " + alias + "\ndef caf";
        src.push_back(static_cast<char>(0xE9));
        src += "():\n    if a:\n        return 1\n";
        auto latin_alias_fns = analyze_source(src, Language::Python);
        if (latin_alias_fns.size() != 1 ||
            latin_alias_fns[0].name != "caf\xC3\xA9" ||
            latin_alias_fns[0].complexity != 1) {
          std::cerr << "Valid latin alias was rejected: " << alias << "\n";
          ok = false;
        }
      }
      auto iso_alias_fns = analyze_source(
        "# coding: iso_8859_2_1987\ndef f():\n    if a:\n        return 1\n",
        Language::Python);
      if (iso_alias_fns.size() != 1 || iso_alias_fns[0].complexity != 1) {
        std::cerr << "Valid iso alias was rejected\n";
        ok = false;
      }
      auto utf8_unix_fns = analyze_source(
        "# coding: utf-8-unix\ndef f():\n    if a:\n        return 1\n",
        Language::Python);
      if (utf8_unix_fns.size() != 1 || utf8_unix_fns[0].complexity != 1) {
        std::cerr << "utf-8-unix coding cookie was rejected\n";
        ok = false;
      }
      std::string iso_latin_src = "# coding: iso-latin-1\ndef caf";
      iso_latin_src.push_back(static_cast<char>(0xE9));
      iso_latin_src += "():\n    if a:\n        return 1\n";
      auto iso_latin_fns = analyze_source(iso_latin_src, Language::Python);
      if (iso_latin_fns.size() != 1 || iso_latin_fns[0].name != "caf\xC3\xA9" ||
          iso_latin_fns[0].complexity != 1) {
        std::cerr << "iso-latin-1 coding cookie was rejected\n";
        ok = false;
      }
      const std::vector<std::string> codec_aliases = {
        "utf8_ucs2",  "utf--8",           "iso.8859.1",    "cp437",
        "ibm437",     "cspc8codepage437", "cp850",         "ibm850",
        "cp866",      "shift_jis_2004",   "shiftjis2004",  "sjis_2004",
        "s_jis_2004", "shift_jisx0213",   "shiftjisx0213", "sjisx0213",
        "s_jisx0213"};
      for (const auto& alias : codec_aliases) {
        std::string src = "# coding: " + alias + "\n";
        if (alias == "iso.8859.1") {
          src += "def caf";
          src.push_back(static_cast<char>(0xE9));
          src += "():\n    if a:\n        return 1\n";
        } else {
          src += "def f():\n    if a:\n        return 1\n";
        }
        auto alias_fns = analyze_source(src, Language::Python);
        if (alias_fns.size() != 1 || alias_fns[0].complexity != 1) {
          std::cerr << "Valid codec alias was rejected: " << alias << "\n";
          ok = false;
        }
      }
      auto nonascii_cookie_fns = analyze_source(
        "# caf\xC3\xA9 coding: latin-1\ndef caf\xC3\xA9():\n"
        "    if a:\n        return 1\n",
        Language::Python);
      if (nonascii_cookie_fns.size() != 1 ||
          nonascii_cookie_fns[0].name != "caf\xC3\xA9" ||
          nonascii_cookie_fns[0].complexity != 1) {
        std::cerr << "Non-ASCII cookie line was honored\n";
        ok = false;
      }
    } catch (const std::runtime_error&) {
      std::cerr << "Valid encoding case was rejected\n";
      ok = false;
    }

    auto parses = [&](const std::string& code, Language lang,
                      const char* label) {
      try {
        (void)analyze_source(code, lang);
      } catch (const std::runtime_error&) {
        std::cerr << "Valid syntax was rejected: " << label << "\n";
        ok = false;
      }
    };
    parses(
      "def f(x):\n    try:\n        pass\n    except* ValueError:\n"
      "        pass\n",
      Language::Python, "except*");
    auto except_star_score_fns = analyze_source(
      "def f(x):\n    try:\n        pass\n    except* ValueError:\n"
      "        pass\n",
      Language::Python);
    if (except_star_score_fns.size() != 1 ||
        except_star_score_fns[0].complexity != 1) {
      std::cerr << "except* source scored wrong\n";
      ok = false;
    }
    parses(
      "def f(x):\n    try:\n        pass\n"
      "    except* ValueError, TypeError:\n        pass\n",
      Language::Python, "PEP 758 except* list");
    parses(
      "def f(x):\n    try:\n        pass\n"
      "    except ValueError, TypeError, OSError:\n        pass\n",
      Language::Python, "PEP 758 except list");
    parses(
      "def f(x):\n    try:\n        pass\n"
      "    except *ValueError:\n        pass\n",
      Language::Python, "spaced except star");
    parses(
      "def f(x):\n    try:\n        pass\n"
      "    except *ValueError, TypeError:\n        pass\n",
      Language::Python, "spaced except star list");
    const auto p758_unparenthesized =
      total(analyze_source("def f():\n    try:\n        pass\n"
                           "    except A and B, C and D:\n        pass\n",
                           Language::Python));
    const auto p758_parenthesized =
      total(analyze_source("def f():\n    try:\n        pass\n"
                           "    except (A and B, C and D):\n        pass\n",
                           Language::Python));
    if (p758_unparenthesized != p758_parenthesized ||
        p758_unparenthesized != 3) {
      std::cerr << "PEP 758 list score parity failed\n";
      ok = false;
    }
    auto type_default_fns = analyze_source(
      "def f[T = int]():\n    if T:\n        return 1\n", Language::Python);
    if (type_default_fns.size() != 1 || type_default_fns[0].complexity != 1) {
      std::cerr << "PEP 696 type parameter default scored wrong\n";
      ok = false;
    }
    parses("class C[T = int]:\n    pass\n", Language::Python,
           "PEP 696 class type parameter default");
    parses("def f[T = \"\\\\\"]():\n    pass\n", Language::Python,
           "PEP 696 escaped backslash default");
    parses("def f[T = int,  # [\n]():\n    pass\n", Language::Python,
           "PEP 696 comment bracket in type params");
    parses("def f \\\n[T = int]():\n    pass\n", Language::Python,
           "PEP 696 continuation type default");
    parses("async def f[T = int]():\n    pass\n", Language::Python,
           "PEP 696 async def type default");
    parses("def f[T: A == B]():\n    pass\n", Language::Python,
           "PEP 696 comparison in bound");
    parses("def f[T: A != B]():\n    pass\n", Language::Python,
           "PEP 696 not-equal comparison in bound");
    parses("def f[T: A <= B]():\n    pass\n", Language::Python,
           "PEP 696 less-equal comparison in bound");
    parses("def f[T: A >= B]():\n    pass\n", Language::Python,
           "PEP 696 greater-equal comparison in bound");
    parses("def f[*Ts = *tuple[int, ...]]():\n    pass\n", Language::Python,
           "PEP 696 starred type parameter default");
    parses("def f[**P = [int, str]]():\n    pass\n", Language::Python,
           "PEP 696 param spec default");
    parses("def f[T = lambda x=1, y=(a and b): x]():\n    pass\n",
           Language::Python, "PEP 696 lambda default");
    parses("def f[T = lambda x, y=1: x]():\n    pass\n", Language::Python,
           "PEP 696 lambda comma default");
    parses("def f[T: A = B]():\n    pass\n", Language::Python,
           "PEP 696 bound and default");
    parses("def f[T: A = lambda x, y=1: x]():\n    pass\n", Language::Python,
           "PEP 696 bound and lambda default");
    rejects("def f[T: A = *int]():\n    pass\n", Language::Python,
            "bound starred type parameter default");
    rejects("def f[T = *int]():\n    pass\n", Language::Python,
            "starred default on type parameter");
    rejects("def f[**P = *int]():\n    pass\n", Language::Python,
            "starred default on param spec");
    rejects("def f[T = x := int]():\n    pass\n", Language::Python,
            "walrus type parameter default");
    rejects("def f[T = (yield x)]():\n    pass\n", Language::Python,
            "yield type parameter default");
    rejects("def f[*Ts = **int]():\n    pass\n", Language::Python,
            "double star type parameter default");
    auto type_param_bool_fns =
      analyze_source("def f[T = a and b]():\n    pass\n", Language::Python);
    auto type_param_bound_fns =
      analyze_source("def f[T: a and b]():\n    pass\n", Language::Python);
    if (type_param_bool_fns.size() != 1 ||
        type_param_bool_fns[0].complexity != 0 ||
        type_param_bound_fns.size() != 1 ||
        type_param_bound_fns[0].complexity != 0) {
      std::cerr << "Type parameter expression scored wrong\n";
      ok = false;
    }
    auto attribute_type_fns = analyze_source(
      "def f(item, types):\n"
      "    if item.type in [t for t in types if t != \"none\"]:\n"
      "        return 1\n",
      Language::Python);
    if (attribute_type_fns.size() != 1 ||
        attribute_type_fns[0].complexity != 1) {
      std::cerr << "Attribute type expression was corrupted\n";
      ok = false;
    }
    auto soft_type_fns = analyze_source(
      "def f(a, b):\n    x = type is [a == b]\n"
      "    if x:\n        return 1\n",
      Language::Python);
    if (soft_type_fns.size() != 1 || soft_type_fns[0].complexity != 1) {
      std::cerr << "Soft type expression was corrupted\n";
      ok = false;
    }
    const std::string c_bom =
      "\xEF\xBB\xBF"
      "int f(int x) { if (x) return 1; return 0; }\n";
    if (total(analyze_source(c_bom, Language::C)) != 1 ||
        total(analyze_source(c_bom, Language::Cpp)) != 1) {
      std::cerr << "BOM-prefixed C/C++ source was rejected\n";
      ok = false;
    }
    auto lazy_fns = analyze_source(
      "lazy import json\nlazy from os import path\n"
      "def f(x):\n    if x:\n        return 1\n",
      Language::Python);
    if (lazy_fns.size() != 1 || lazy_fns[0].name != "f" ||
        lazy_fns[0].complexity != 1 || lazy_fns[0].row != 2 ||
        row_cost(lazy_fns, 3) != 1) {
      std::cerr << "Lazy import source scored wrong\n";
      ok = false;
    }
    auto bom_lazy_fns = analyze_source(
      "\xEF\xBB\xBF"
      "lazy import os\ndef f(x):\n    if x:\n        return 1\n",
      Language::Python);
    if (bom_lazy_fns.size() != 1 || bom_lazy_fns[0].name != "f" ||
        bom_lazy_fns[0].complexity != 1 || bom_lazy_fns[0].row != 1) {
      std::cerr << "BOM lazy import source scored wrong\n";
      ok = false;
    }
    auto inline_lazy_fns = analyze_source(
      "if x: lazy import os\ndef f(x):\n    if x:\n        return 1\n",
      Language::Python);
    if (inline_lazy_fns.size() != 1 || inline_lazy_fns[0].complexity != 1) {
      std::cerr << "Inline lazy import source scored wrong\n";
      ok = false;
    }
    auto tstring_fns = analyze_source(
      "def f(x):\n    s = t\"{x if a else b}\"\n"
      "    if x:\n        return 1\n",
      Language::Python);
    if (tstring_fns.size() != 1 || tstring_fns[0].complexity != 2) {
      std::cerr << "Template string source scored wrong\n";
      ok = false;
    }
    auto nested_tstring_fns = analyze_source(
      "def f(x):\n    s = f\"{t'x'}\"\n"
      "    if x:\n        return 1\n",
      Language::Python);
    if (nested_tstring_fns.size() != 1 ||
        nested_tstring_fns[0].complexity != 1) {
      std::cerr << "Nested template string source scored wrong\n";
      ok = false;
    }
    auto bom_tstring_fns = analyze_source(
      "\xEF\xBB\xBF"
      "t\"x\"\ndef f(x):\n    if x:\n        return 1\n",
      Language::Python);
    if (bom_tstring_fns.size() != 1 || bom_tstring_fns[0].complexity != 1) {
      std::cerr << "BOM template string source scored wrong\n";
      ok = false;
    }
    auto bom_nested_tstring_fns = analyze_source(
      "\xEF\xBB\xBF"
      "f\"{t'x'}\"\ndef f(x):\n    if x:\n        return 1\n",
      Language::Python);
    if (bom_nested_tstring_fns.size() != 1 ||
        bom_nested_tstring_fns[0].complexity != 1) {
      std::cerr << "BOM nested template string source scored wrong\n";
      ok = false;
    }
    auto bom_fstring_unpack_fns = analyze_source(
      "\xEF\xBB\xBF"
      "def f(xss):\n    if xss:\n        return f\"{[*xs for xs in xss]}\"\n",
      Language::Python);
    if (bom_fstring_unpack_fns.size() != 1 ||
        bom_fstring_unpack_fns[0].complexity != 1) {
      std::cerr << "BOM f-string comprehension source scored wrong\n";
      ok = false;
    }
    auto backslash_lazy_fns = analyze_source(
      "lazy \\\nimport os\ndef f(x):\n    if x:\n        return 1\n",
      Language::Python);
    if (backslash_lazy_fns.size() != 1 ||
        backslash_lazy_fns[0].complexity != 1 ||
        backslash_lazy_fns[0].row != 2) {
      std::cerr << "Backslash lazy import source scored wrong\n";
      ok = false;
    }
    auto tight_backslash_lazy_fns = analyze_source(
      "lazy\\\nimport os\ndef f(x):\n    if x:\n        return 1\n",
      Language::Python);
    if (tight_backslash_lazy_fns.size() != 1 ||
        tight_backslash_lazy_fns[0].complexity != 1 ||
        tight_backslash_lazy_fns[0].row != 2) {
      std::cerr << "Tight backslash lazy import scored wrong\n";
      ok = false;
    }
    auto continuation_splat_fns = analyze_source(
      "def f(xss):\n    if xss:\n        return [\\\n"
      "*xs for xs in xss]\n",
      Language::Python);
    if (continuation_splat_fns.size() != 1 ||
        continuation_splat_fns[0].complexity != 1) {
      std::cerr << "Backslash continuation splat scored wrong\n";
      ok = false;
    }
    auto repeated_lazy_fns = analyze_source(
      "lazy \\\n\\\nimport os\ndef f(x):\n    if x:\n        return 1\n",
      Language::Python);
    if (repeated_lazy_fns.size() != 1 || repeated_lazy_fns[0].complexity != 1 ||
        repeated_lazy_fns[0].row != 3) {
      std::cerr << "Repeated continuation lazy import scored wrong\n";
      ok = false;
    }
    auto crlf_lazy_fns = analyze_source(
      "s = \"a\\\r\n[lazy import os]\"\r\nlazy import os\r\n"
      "def f(x):\r\n    if x:\r\n        return 1\r\n",
      Language::Python);
    if (crlf_lazy_fns.size() != 1 || crlf_lazy_fns[0].complexity != 1 ||
        crlf_lazy_fns[0].row != 3 || row_cost(crlf_lazy_fns, 4) != 1) {
      std::cerr << "CRLF lazy import source scored wrong\n";
      ok = false;
    }
    auto format_spec_splat_fns = analyze_source(
      "def f(xss):\n    if xss:\n"
      "        return f\"{[*xs for xs in xss]:#x}\"\n",
      Language::Python);
    if (format_spec_splat_fns.size() != 1 ||
        format_spec_splat_fns[0].complexity != 1) {
      std::cerr << "Format spec splat comprehension scored wrong\n";
      ok = false;
    }
    auto nested_format_splat_fns = analyze_source(
      "def f(xss, width):\n    if xss:\n"
      "        return f\"{[*xs for xs in xss]:{width}}\"\n",
      Language::Python);
    if (nested_format_splat_fns.size() != 1 ||
        nested_format_splat_fns[0].complexity != 1) {
      std::cerr << "Nested format spec splat comprehension scored wrong\n";
      ok = false;
    }
    auto non_simple_fstring_splat_fns = analyze_source(
      R"py(def f(xss):
    if xss:
        return f"{[*"p" + xs for xs in xss]}"
)py",
      Language::Python);
    if (non_simple_fstring_splat_fns.size() != 1 ||
        non_simple_fstring_splat_fns[0].complexity != 1) {
      std::cerr << "Non-simple f-string splat scored wrong\n";
      ok = false;
    }
    auto non_simple_tstring_splat_fns = analyze_source(
      R"py(def f(xss):
    if xss:
        return t"{[*"p" + xs for xs in xss]}"
)py",
      Language::Python);
    if (non_simple_tstring_splat_fns.size() != 1 ||
        non_simple_tstring_splat_fns[0].complexity != 1) {
      std::cerr << "Non-simple t-string splat scored wrong\n";
      ok = false;
    }
    auto slice_comment_fns = analyze_source(
      "def f(d):\n    s = f\"\"\"{(\n"
      "        d[1:2]  # }\n        + len(t'x')\n"
      "    )}\"\"\"\n    if s:\n        return 1\n",
      Language::Python);
    if (slice_comment_fns.size() != 1 || slice_comment_fns[0].complexity != 1) {
      std::cerr << "Slice comment f-string scored wrong\n";
      ok = false;
    }
    auto lambda_comment_fns = analyze_source(
      "def f(d):\n    s = f\"\"\"{(\n"
      "        (lambda x: x)(1)  # }\n        + d[1:2]\n"
      "    )}\"\"\"\n    if s:\n        return 1\n",
      Language::Python);
    if (lambda_comment_fns.size() != 1 ||
        lambda_comment_fns[0].complexity != 1) {
      std::cerr << "Lambda comment f-string scored wrong\n";
      ok = false;
    }
    auto walrus_comment_fns = analyze_source(
      "def f(d):\n    s = f\"\"\"{(\n"
      "        (x := 1)  # }\n        + d[1:2]\n"
      "    )}\"\"\"\n    if s:\n        return 1\n",
      Language::Python);
    if (walrus_comment_fns.size() != 1 ||
        walrus_comment_fns[0].complexity != 1) {
      std::cerr << "Walrus comment f-string scored wrong\n";
      ok = false;
    }
    auto backslash_brace_splat_fns = analyze_source(
      "def f(xss):\n    if xss:\n"
      "        return f\"\\{[*xs for xs in xss]}\"\n",
      Language::Python);
    if (backslash_brace_splat_fns.size() != 1 ||
        backslash_brace_splat_fns[0].complexity != 1) {
      std::cerr << "Backslash-brace splat f-string scored wrong\n";
      ok = false;
    }
    auto backslash_brace_tstring_fns = analyze_source(
      "def f():\n    s = f\"\\{t'x'}\"\n    if s:\n        return 1\n",
      Language::Python);
    if (backslash_brace_tstring_fns.size() != 1 ||
        backslash_brace_tstring_fns[0].complexity != 1) {
      std::cerr << "Backslash-brace template f-string scored wrong\n";
      ok = false;
    }
    auto quote_reuse_fns = analyze_source(
      "def f(d):\n    s = f\"{d[\"except\"]}\"\n"
      "    x = a and b, c and d\n    if s:\n        return x\n",
      Language::Python);
    if (quote_reuse_fns.size() != 1 || quote_reuse_fns[0].complexity != 3) {
      std::cerr << "f-string quote reuse source scored wrong\n";
      ok = false;
    }
    auto call_gen_splat_fns = analyze_source(
      "def f(y):\n    return g(*x for x in y)\n", Language::Python);
    if (call_gen_splat_fns.size() != 1 ||
        call_gen_splat_fns[0].complexity != 0) {
      std::cerr << "Call generator splat source scored wrong\n";
      ok = false;
    }
    auto commented_fstring_fns = analyze_source(
      "def f(xss):\n    s = f\"\"\"{(\n        # }\n"
      "        [*xs for xs in xss]\n    )}\"\"\"\n"
      "    if xss:\n        return 1\n",
      Language::Python);
    if (commented_fstring_fns.size() != 1 ||
        commented_fstring_fns[0].complexity != 1) {
      std::cerr << "Commented f-string comprehension scored wrong\n";
      ok = false;
    }
    auto commented_tstring_fns = analyze_source(
      "def f():\n    s = f\"\"\"{(\n        # }\n"
      "        t'x'\n    )}\"\"\"\n    if s:\n        return 1\n",
      Language::Python);
    if (commented_tstring_fns.size() != 1 ||
        commented_tstring_fns[0].complexity != 1) {
      std::cerr << "Commented nested template string scored wrong\n";
      ok = false;
    }
    auto lazy_name = analyze_source(
      "def f(xs):\n    lazy = 1\n    if lazy:\n        return xs\n",
      Language::Python);
    if (lazy_name.size() != 1 || lazy_name[0].complexity != 1) {
      std::cerr << "Lazy identifier source scored wrong\n";
      ok = false;
    }
    const std::vector<std::pair<std::string, std::string>> unpacked = {
      {"[*xs for xs in xss]", "[xs for xs in xss]"},
      {"[*\"p\" + xs for xs in xss if xs and xss]",
       "[\"p\" + xs for xs in xss if xs and xss]"},
      {"{*xs for xs in xss}", "{xs for xs in xss}"},
      {"{**xs for xs in xss}", "{xs for xs in xss}"},
      {"(*xs for xs in xss)", "(xs for xs in xss)"},
      {"(*(\"p\", xs) for xs in xss)", "((\"p\", xs) for xs in xss)"},
    };
    for (const auto& [u, plain] : unpacked) {
      auto wrap = [](const std::string& expr) {
        return "def f(xss):\n    if xss:\n        return " + expr + "\n";
      };
      try {
        auto a = total(analyze_source(wrap(u), Language::Python));
        auto b = total(analyze_source(wrap(plain), Language::Python));
        if (a != b) {
          std::cerr << "Unpacking comprehension mismatch for " << u << "\n";
          ok = false;
        }
      } catch (const std::runtime_error&) {
        std::cerr << "Unpacking comprehension rejected: " << u << "\n";
        ok = false;
      }
    }
    try {
      auto wrapped = total(analyze_source(
        "def f(xss):\n    if xss:\n        return f\"{[*xs for xs in xss]}\"\n",
        Language::Python));
      auto plain = total(analyze_source(
        "def f(xss):\n    if xss:\n        return f\"{[xs for xs in xss]}\"\n",
        Language::Python));
      if (wrapped != plain) {
        std::cerr << "Unpacking comprehension in f-string mismatch\n";
        ok = false;
      }
    } catch (const std::runtime_error&) {
      std::cerr << "Unpacking comprehension in f-string rejected\n";
      ok = false;
    }
  }

  {
    auto same_scores = [&](const std::string& raw, const char* label) {
      const LanguageInfo* info = language_info(Language::Python);
      TsParser parser(ts_parser_new());
      ts_parser_set_language(parser.get(), info->grammar("same_scores.py"));
      FileAnalysis via_raw = analyze_file_complexity(
        raw, parser.get(), Language::Python, false, false, false, 15);
      SourceDecoding decoding = decode_source_pair(raw, Language::Python);
      if (decoding.decoded.size() != decoding.normalized.size()) {
        std::cerr << "Decoded and normalized sizes diverge: " << label << "\n";
        ok = false;
      }
      FileAnalysis via_decoded = analyze_normalized_complexity(
        decoding.normalized, parser.get(), Language::Python, false, false,
        false, 15);
      bool same = via_raw.complexity == via_decoded.complexity &&
                  via_raw.module_complexity == via_decoded.module_complexity &&
                  via_raw.functions.size() == via_decoded.functions.size();
      for (size_t i = 0; same && i < via_raw.functions.size(); ++i) {
        const auto& a = via_raw.functions[i];
        const auto& b = via_decoded.functions[i];
        same = a.name == b.name && a.complexity == b.complexity &&
               a.row == b.row && a.end_row == b.end_row &&
               a.start_col == b.start_col && a.end_col == b.end_col;
      }
      if (!same || via_raw.complexity != 1 || via_raw.functions.size() != 1 ||
          via_raw.functions[0].complexity != 1) {
        std::cerr << "Decoded entry point diverged from raw analysis: " << label
                  << "\n";
        ok = false;
      }
    };
    same_scores("def f(x):\n    if x:\n        return 1\n", "plain python");
    same_scores("lazy import os\ndef f(x):\n    if x:\n        return 1\n",
                "lazy import normalization");
    same_scores(
      "def f(xss):\n    if xss:\n        return f\"{[*xs for xs in xss]}\"\n",
      "f-string unpacking normalization");
    std::string latin_cookie = "# -*- coding: latin-1 -*-\ndef caf";
    latin_cookie.push_back(static_cast<char>(0xE9));
    latin_cookie += "():\n    if a:\n        return 1\n";
    same_scores(latin_cookie, "latin-1 coding cookie");
    same_scores(
      "\xEF\xBB\xBF"
      "lazy import os\ndef f(x):\n    if x:\n        return 1\n",
      "utf-8 bom python");
  }

  if (!test_markers()) ok = false;
  bool size_guard_ok =
    source_fits_parser(std::numeric_limits<std::uint32_t>::max());
  if constexpr (sizeof(std::size_t) > sizeof(std::uint32_t)) {
    size_guard_ok =
      size_guard_ok &&
      !source_fits_parser(
        static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()) +
        1);
  }
  if (!size_guard_ok) {
    std::cerr << "Parser size guard is wrong\n";
    ok = false;
  }

  if (!run_config_tests()) ok = false;
  if (!run_cache_tests()) ok = false;
  if (!run_cli_tests()) ok = false;
  if (!run_fix_file_tests()) ok = false;
  if (!test_path_utils()) ok = false;

  const std::vector<std::pair<std::string_view, Language>> tokens = {
    {"py", Language::Python},
    {"python", Language::Python},
    {"PY", Language::Python},
    {"c", Language::C},
    {"cpp", Language::Cpp},
    {"c++", Language::Cpp},
    {"C++", Language::Cpp},
    {"cc", Language::Cpp},
    {"cxx", Language::Cpp},
    {"js", Language::JavaScript},
    {"javascript", Language::JavaScript},
    {"ts", Language::TypeScript},
    {"typescript", Language::TypeScript},
    {"tsx", Language::TypeScript},
    {"rs", Language::Rust},
    {"rust", Language::Rust},
    {"java", Language::Unknown},
  };
  for (const auto& [tok, exp] : tokens) {
    if (language_from_token(tok) != exp) {
      std::cerr << "Registry: token '" << tok << "' maps wrong\n";
      ok = false;
    }
  }
  const std::vector<std::pair<std::string_view, Language>> paths = {
    {"a.py", Language::Python},      {"a.c", Language::C},
    {"a.cpp", Language::Cpp},        {"a.cc", Language::Cpp},
    {"a.cxx", Language::Cpp},        {"a.js", Language::JavaScript},
    {"a.mjs", Language::JavaScript}, {"a.cjs", Language::JavaScript},
    {"a.ts", Language::TypeScript},  {"a.tsx", Language::TypeScript},
    {"a.rs", Language::Rust},        {"a.java", Language::Unknown},
  };
  for (const auto& [path, exp] : paths) {
    if (language_from_path(path) != exp) {
      std::cerr << "Registry: path '" << path << "' maps wrong\n";
      ok = false;
    }
  }
  const auto language_name = [](Language value) -> std::string {
    if (value == Language::Unknown) return "Unknown";
    if (value == Language::Count) return "Count";
    if (const LanguageInfo* info = language_info(value);
        info != nullptr && !info->tokens.empty())
      return std::string(info->tokens.front());
    return "language #" + std::to_string(static_cast<int>(value));
  };
  for (const auto invalid :
       {Language::Unknown, Language::Count, static_cast<Language>(99)}) {
    if (language_info(invalid) != nullptr) {
      std::cerr << "Registry: " << language_name(invalid) << " has an entry\n";
      ok = false;
    }
    if (!language_comment_types(invalid).empty()) {
      std::cerr << "Registry: " << language_name(invalid)
                << " has comment types\n";
      ok = false;
    }
  }
  // Language::Unknown is 0 (include/gsg.h); registry entries are contiguous
  // from 1, enforced by registry_is_complete() in src/languages.cpp.
  for (int i = 1; i < static_cast<int>(Language::Count); ++i) {
    const auto lang = static_cast<Language>(i);
    const LanguageInfo* info = language_info(lang);
    if (info == nullptr || info->id != lang) {
      std::cerr << "Registry: language_info returns the wrong entry for slot "
                << i << "\n";
      ok = false;
      continue;
    }
    const auto registry_types = language_comment_types(lang);
    const auto builder_types = info->make_builder()->comment_types();
    std::vector<std::string_view> sorted_registry(registry_types.begin(),
                                                  registry_types.end());
    std::vector<std::string_view> sorted_builder(builder_types.begin(),
                                                 builder_types.end());
    std::ranges::sort(sorted_registry);
    std::ranges::sort(sorted_builder);
    // A duplicate comment type on one side only counts as a mismatch.
    if (sorted_registry != sorted_builder) {
      std::cerr << "Registry: comment_types does not match the builder for "
                << language_name(lang) << "\n";
      ok = false;
    }
  }
  if (!test_output()) ok = false;
  if (!test_sourcing()) ok = false;
  if (blake2b_128_hex("src||tests") != "c7f7a0c9374f38debd3947990e36306c") {
    std::cerr << "Cache key BLAKE2b-128 mismatch\n";
    ok = false;
  }

  for (const auto& cc : coverage_cases())
    if (!check_coverage(cc)) ok = false;
  if (!check_constructs()) ok = false;

  if (ok) {
    std::cout << "All complexity tests passed." << std::endl;
    return 0;
  }
  return 1;
}
