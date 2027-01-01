#include "test_harness.h"

bool run_cache_tests() {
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
