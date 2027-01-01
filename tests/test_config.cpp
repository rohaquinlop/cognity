#include "test_harness.h"

bool run_config_tests() {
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
