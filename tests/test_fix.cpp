#include "test_harness.h"

#include "../include/file_operations.h"

bool run_fix_file_tests() {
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
    check(insert_report.patched.starts_with(kUtf8Bom) &&
            insert_report.patched.find(kUtf8Bom, kUtf8Bom.size()) ==
              std::string::npos,
          "BOM insertion fix should keep a single leading BOM");
  }

  return ok;
}
