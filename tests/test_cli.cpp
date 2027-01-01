#include "test_harness.h"

bool run_cli_tests() {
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
