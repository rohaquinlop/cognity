#include "test_harness.h"

std::vector<RuleCase> rule_cases() {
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

std::vector<ModuleCase> module_cases() {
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

std::vector<CoverageCase> coverage_cases() {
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

std::vector<ConstructCase> construct_cases() {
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

bool check_constructs() {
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

bool check_coverage(const CoverageCase& cc) {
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
