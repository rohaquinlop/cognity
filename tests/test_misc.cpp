#include "test_harness.h"

bool test_path_utils() {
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

bool test_markers() {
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
