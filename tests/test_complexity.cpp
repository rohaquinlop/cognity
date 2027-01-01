#include "test_harness.h"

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
      std::string(kUtf8Bom) +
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
      std::string(kUtf8Bom) + "def bom():\n    if a:\n        return 1\n";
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
    rejects(std::string(kUtf8Bom) + "# coding: latin-1\nx = 1\n",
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
      std::string(kUtf8Bom) + "int f(int x) { if (x) return 1; return 0; }\n";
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
      std::string(kUtf8Bom) +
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
    auto bom_tstring_fns =
      analyze_source(std::string(kUtf8Bom) +
                       "t\"x\"\ndef f(x):\n    if x:\n        return 1\n",
                     Language::Python);
    if (bom_tstring_fns.size() != 1 || bom_tstring_fns[0].complexity != 1) {
      std::cerr << "BOM template string source scored wrong\n";
      ok = false;
    }
    auto bom_nested_tstring_fns =
      analyze_source(std::string(kUtf8Bom) +
                       "f\"{t'x'}\"\ndef f(x):\n    if x:\n        return 1\n",
                     Language::Python);
    if (bom_nested_tstring_fns.size() != 1 ||
        bom_nested_tstring_fns[0].complexity != 1) {
      std::cerr << "BOM nested template string source scored wrong\n";
      ok = false;
    }
    auto bom_fstring_unpack_fns = analyze_source(
      std::string(kUtf8Bom) +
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
    same_scores(std::string(kUtf8Bom) +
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
