#include "test_harness.h"

bool test_sourcing() {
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
