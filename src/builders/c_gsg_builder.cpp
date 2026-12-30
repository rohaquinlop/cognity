#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../include/builders/c_gsg_builder.h"

using std::string;
using std::string_view;

static inline string t(TSNode n) { return string(ts_node_grammar_type(n)); }

static string_view node_text(const string& src, TSNode n) {
  return string_view(src).substr(ts_node_start_byte(n),
                                 ts_node_end_byte(n) - ts_node_start_byte(n));
}

static string compact_text(string_view text) {
  string out;
  out.reserve(text.size());
  for (char c : text)
    if (c != ' ' && c != '\t' && c != '\n' && c != '\r' && c != '\f' &&
        c != '\v')
      out.push_back(c);
  return out;
}

static bool is_identifier_text(string_view text) {
  if (text.empty()) return false;
  for (size_t i = 0; i < text.size(); ++i) {
    const auto c = static_cast<unsigned char>(text[i]);
    const bool alpha =
      (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c >= 0x80;
    const bool digit = c >= '0' && c <= '9';
    if (i == 0 ? !alpha : !(alpha || digit)) return false;
  }
  return true;
}

static string defined_guard_name(TSNode condition, const string& src) {
  if (t(condition) != "unary_expression") return {};
  TSNode op = ts_node_child_by_field_name(condition, "operator", 8);
  if (ts_node_is_null(op) || node_text(src, op) != "!") return {};
  TSNode arg = ts_node_child_by_field_name(condition, "argument", 8);
  if (ts_node_is_null(arg) || t(arg) != "preproc_defined") return {};
  if (ts_node_named_child_count(arg) != 1) return {};
  TSNode id = ts_node_named_child(arg, 0);
  if (t(id) != "identifier") return {};
  string name(node_text(src, id));
  if (!is_identifier_text(name)) return {};
  return name;
}

static bool single_meaningful_child(TSNode root, TSNode& first) {
  TSNode last{};
  uint32_t meaningful = 0;
  uint32_t n = ts_node_named_child_count(root);
  for (uint32_t i = 0; i < n; ++i) {
    TSNode ch = ts_node_named_child(root, i);
    string ty = t(ch);
    if (ty == "comment" || ty == "preproc_call") continue;
    if (meaningful == 0) first = ch;
    last = ch;
    ++meaningful;
  }
  return meaningful == 1 && ts_node_eq(first, last);
}

static string guard_name_for(TSNode guard, const string& ty, TSNode condition,
                             TSNode name_node, const string& src) {
  if (ty == "preproc_ifdef") {
    if (ts_node_is_null(name_node)) return {};
    string_view prefix =
      node_text(src, guard)
        .substr(0, ts_node_start_byte(name_node) - ts_node_start_byte(guard));
    if (compact_text(prefix) != "#ifndef") return {};
    return string(node_text(src, name_node));
  }
  if (ty != "preproc_if" || ts_node_is_null(condition)) return {};
  return defined_guard_name(condition, src);
}

static bool guard_has_matching_def(TSNode guard, TSNode condition,
                                   TSNode name_node, const string& guard_name,
                                   const string& src) {
  uint32_t m = ts_node_named_child_count(guard);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode ch = ts_node_named_child(guard, i);
    string cty = t(ch);
    if (cty == "comment" || ts_node_eq(ch, condition) ||
        ts_node_eq(ch, name_node))
      continue;
    if (cty != "preproc_def") return false;
    TSNode def_name = ts_node_child_by_field_name(ch, "name", 4);
    return !ts_node_is_null(def_name) && node_text(src, def_name) == guard_name;
  }
  return false;
}

static TSNode find_module_guard(TSNode root, const string& src) {
  TSNode guard{};
  if (!single_meaningful_child(root, guard)) return TSNode{};
  string ty = t(guard);
  if (ty != "preproc_ifdef" && ty != "preproc_if") return TSNode{};
  TSNode alternative = ts_node_child_by_field_name(guard, "alternative", 11);
  if (!ts_node_is_null(alternative)) return TSNode{};
  TSNode condition = ts_node_child_by_field_name(guard, "condition", 9);
  TSNode name_node = ts_node_child_by_field_name(guard, "name", 4);
  string guard_name = guard_name_for(guard, ty, condition, name_node, src);
  if (guard_name.empty()) return TSNode{};
  if (!guard_has_matching_def(guard, condition, name_node, guard_name, src))
    return TSNode{};
  return guard;
}

static bool is_module_statement_type(const string& ty) {
  return ty == "if_statement" || ty == "for_statement" ||
         ty == "for_range_loop" || ty == "while_statement" ||
         ty == "do_statement" || ty == "switch_statement" ||
         ty == "try_statement" || ty == "compound_statement" ||
         ty == "expression_statement" || ty == "return_statement" ||
         ty == "break_statement" || ty == "continue_statement" ||
         ty == "goto_statement" || ty == "labeled_statement" ||
         ty == "attributed_statement" || ty == "seh_try_statement" ||
         ty == "seh_leave_statement";
}

static string compute_ancestor_qual(TSNode n, const string& src) {
  std::vector<string> parts;
  TSNode cur = ts_node_parent(n);
  while (!ts_node_is_null(cur)) {
    string ty = t(cur);
    if (ty == "class_specifier" || ty == "struct_specifier" ||
        ty == "union_specifier") {
      TSNode nm = ts_node_child_by_field_name(cur, "name", 4);
      if (!ts_node_is_null(nm))
        parts.push_back(string(string_view(src).substr(
          ts_node_start_byte(nm),
          ts_node_end_byte(nm) - ts_node_start_byte(nm))));
    } else if (ty == "namespace_definition") {
      TSNode nm = ts_node_child_by_field_name(cur, "name", 4);
      if (!ts_node_is_null(nm))
        parts.push_back(string(string_view(src).substr(
          ts_node_start_byte(nm),
          ts_node_end_byte(nm) - ts_node_start_byte(nm))));
    }
    cur = ts_node_parent(cur);
  }
  if (parts.empty()) return string{};
  std::reverse(parts.begin(), parts.end());
  string out;
  for (size_t i = 0; i < parts.size(); ++i) {
    if (i) out += "::";
    out += parts[i];
  }
  return out;
}

static bool is_aggregate_type_name(string_view ty) {
  return ty == "class_specifier" || ty == "struct_specifier" ||
         ty == "union_specifier";
}

static bool is_preproc_header_child(TSNode ch, TSNode cond, TSNode name,
                                    TSNode alt) {
  return ts_node_eq(ch, cond) || ts_node_eq(ch, name) || ts_node_eq(ch, alt);
}

static string merge_qualifier(const string& qual, const string& aq) {
  if (qual.empty() || aq.starts_with(qual + "::")) return aq;
  if (aq.empty() || aq == qual || qual.starts_with(aq + "::")) return qual;
  return qual + "::" + aq;
}

static string qualify_name(const string& qual, TSNode name_node,
                           const string& src) {
  string q = qual;
  if (!ts_node_is_null(name_node)) {
    string cn(node_text(src, name_node));
    if (!q.empty()) q += "::";
    q += cn;
  }
  return q;
}

static TSNode template_class_name(TSNode ch, uint32_t ti) {
  if (ti == 0) return TSNode{};
  TSNode prev = ts_node_named_child(ch, ti - 1);
  if (ts_node_is_null(prev) || t(prev) != "identifier") return TSNode{};
  return prev;
}

static bool is_template_scope_type(string_view ty) {
  return ty == "declaration" || ty == "class_specifier" ||
         ty == "struct_specifier" || ty == "namespace_definition" ||
         ty == "template_declaration" || ty == "preproc_if" ||
         ty == "preproc_ifdef";
}

static bool not_ignored(IgnoreScanner* scanner, TSNode n, unsigned row) {
  return scanner == nullptr || !scanner->is_ignored(n, row);
}

enum class TemplateChildKind : uint8_t { Function, FieldList, Scope, Ignore };

static TemplateChildKind template_child_kind(string_view ty) {
  if (ty == "function_definition") return TemplateChildKind::Function;
  if (ty == "field_declaration_list") return TemplateChildKind::FieldList;
  if (is_template_scope_type(ty)) return TemplateChildKind::Scope;
  return TemplateChildKind::Ignore;
}

enum class FunctionChildKind : uint8_t {
  Function,
  Preproc,
  Template,
  Aggregate,
  Namespace,
  Other
};

static FunctionChildKind function_child_kind(string_view ty) {
  if (ty == "function_definition") return FunctionChildKind::Function;
  if (ty == "preproc_if" || ty == "preproc_ifdef")
    return FunctionChildKind::Preproc;
  if (ty == "template_declaration") return FunctionChildKind::Template;
  if (is_aggregate_type_name(ty)) return FunctionChildKind::Aggregate;
  if (ty == "namespace_definition") return FunctionChildKind::Namespace;
  return FunctionChildKind::Other;
}

static std::vector<TSNode> preproc_body_children(TSNode n) {
  TSNode cond = ts_node_child_by_field_name(n, "condition", 9);
  TSNode name = ts_node_child_by_field_name(n, "name", 4);
  TSNode alt = ts_node_child_by_field_name(n, "alternative", 11);
  std::vector<TSNode> children;
  uint32_t m = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode ch = ts_node_named_child(n, i);
    if (!is_preproc_header_child(ch, cond, name, alt)) children.push_back(ch);
  }
  return children;
}

struct PreprocBranch {
  TSNode node;
  GSGNodeKind kind;
};

static GSGNodeKind preproc_branch_kind(TSNode branch) {
  return t(branch) == "preproc_else" ? GSGNodeKind::Else : GSGNodeKind::ElseIf;
}

static std::vector<PreprocBranch> preproc_branches(TSNode n) {
  std::vector<PreprocBranch> branches;
  TSNode cur = n;
  GSGNodeKind kind = GSGNodeKind::If;
  while (!ts_node_is_null(cur)) {
    branches.push_back(PreprocBranch{.node = cur, .kind = kind});
    TSNode alt = ts_node_child_by_field_name(cur, "alternative", 11);
    if (ts_node_is_null(alt)) break;
    cur = alt;
    kind = preproc_branch_kind(cur);
  }
  return branches;
}

template <typename PushHeader>
static std::vector<GSGNode> build_preproc_chain(
  const std::vector<PreprocBranch>& branches, std::size_t active,
  std::vector<GSGNode>& fn_children, PushHeader push_header) {
  std::vector<GSGNode> chain;
  chain.reserve(branches.size());
  for (std::size_t j = 0; j < branches.size(); ++j) {
    GSGNode g;
    g.kind = branches[j].kind;
    g.loc = ExprBuilderBase::loc(branches[j].node);
    TSNode branch_cond =
      ts_node_child_by_field_name(branches[j].node, "condition", 9);
    push_header(g, branch_cond);
    if (j == active) {
      for (auto& child : fn_children) g.children.emplace_back(std::move(child));
    }
    chain.emplace_back(std::move(g));
  }
  return chain;
}

template <typename EmitFunction, typename CollectScope, typename CollectChild>
static void collect_template_functions(
  TSNode ch, const string& src, const string& qual, IgnoreScanner* scanner,
  bool include_ignored, EmitFunction emit_function, CollectScope collect_scope,
  CollectChild collect_child) {
  uint32_t tn = ts_node_named_child_count(ch);
  for (uint32_t ti = 0; ti < tn; ++ti) {
    TSNode inner = ts_node_named_child(ch, ti);
    switch (template_child_kind(t(inner))) {
      case TemplateChildKind::Function: {
        const bool ignored =
          !not_ignored(scanner, inner, ts_node_start_point(ch).row);
        if (!ignored || include_ignored) emit_function(inner, qual, ignored);
        break;
      }
      case TemplateChildKind::FieldList: {
        string q = qualify_name(qual, template_class_name(ch, ti), src);
        collect_scope(inner, q);
        break;
      }
      case TemplateChildKind::Scope:
        collect_child(inner, qual);
        break;
      case TemplateChildKind::Ignore:
        break;
    }
  }
}

enum class ClassMemberKind : uint8_t {
  Function,
  Declaration,
  Aggregate,
  Preproc,
  Module,
  Ignore
};

static ClassMemberKind class_member_kind(string_view ty) {
  if (ty == "function_definition") return ClassMemberKind::Function;
  if (ty == "declaration" || ty == "field_declaration")
    return ClassMemberKind::Declaration;
  if (is_aggregate_type_name(ty)) return ClassMemberKind::Aggregate;
  if (ty == "preproc_if" || ty == "preproc_ifdef")
    return ClassMemberKind::Preproc;
  if (ty == "template_declaration" || ty == "namespace_definition" ||
      ty == "linkage_specification")
    return ClassMemberKind::Module;
  return ClassMemberKind::Ignore;
}

enum class ModuleNodeKind : uint8_t {
  Function,
  Declaration,
  Aggregate,
  Namespace,
  Preproc,
  Lambda,
  Statement,
  Other
};

static ModuleNodeKind module_node_kind(const string& ty) {
  if (ty == "function_definition") return ModuleNodeKind::Function;
  if (ty == "declaration" || ty == "field_declaration")
    return ModuleNodeKind::Declaration;
  if (is_aggregate_type_name(ty)) return ModuleNodeKind::Aggregate;
  if (ty == "namespace_definition") return ModuleNodeKind::Namespace;
  if (ty == "preproc_if" || ty == "preproc_ifdef")
    return ModuleNodeKind::Preproc;
  if (ty == "lambda_expression") return ModuleNodeKind::Lambda;
  if (is_module_statement_type(ty)) return ModuleNodeKind::Statement;
  return ModuleNodeKind::Other;
}

struct FunctionBodyInfo {
  TSNode body{};
  TSNode initializers{};
};

static TSNode find_first_named_child_of_type(TSNode n, const string& ty) {
  uint32_t m = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode ch = ts_node_named_child(n, i);
    if (t(ch) == ty) return ch;
  }
  return TSNode{};
}

static FunctionBodyInfo find_function_body(TSNode n) {
  FunctionBodyInfo info;
  info.body = ts_node_child_by_field_name(n, "body", 4);
  if (ts_node_is_null(info.body))
    info.body = find_first_named_child_of_type(n, "try_statement");
  info.initializers =
    find_first_named_child_of_type(n, "field_initializer_list");
  if (ts_node_is_null(info.initializers) && !ts_node_is_null(info.body) &&
      t(info.body) == "try_statement")
    info.initializers =
      find_first_named_child_of_type(info.body, "field_initializer_list");
  return info;
}

std::vector<GSGNode> CLikeGSGBuilder::build_functions(TSNode root,
                                                      const string& src,
                                                      bool include_ignored) {
  std::vector<GSGNode> funcs;
  module_guard_ = find_module_guard(root, src);
  IgnoreScanner scanner(root, src, comment_types());
  scanner_ = &scanner;
  include_ignored_functions_ = include_ignored;
  collect_functions_in_scope(root, src, /*qual*/ "", funcs);
  include_ignored_functions_ = false;
  scanner_ = nullptr;
  ignore_hits_ = scanner.hits();
  module_guard_ = TSNode{};
  return funcs;
}

std::vector<GSGNode> CLikeGSGBuilder::build_functions_with_ignored(
  TSNode root, const string& src, bool include_ignored) {
  std::vector<GSGNode> funcs;
  module_guard_ = find_module_guard(root, src);
  if (include_ignored) {
    scanner_ = nullptr;
    ignore_hits_.clear();
    collect_functions_in_scope(root, src, /*qual*/ "", funcs);
    module_guard_ = TSNode{};
    return funcs;
  }
  IgnoreScanner scanner(root, src, comment_types());
  scanner_ = &scanner;
  collect_functions_in_scope(root, src, /*qual*/ "", funcs);
  scanner_ = nullptr;
  ignore_hits_ = scanner.hits();
  module_guard_ = TSNode{};
  return funcs;
}

bool CLikeGSGBuilder::has_scored_function(TSNode n) {
  if (ts_node_is_null(n)) return false;
  string ty = t(n);
  if (ty == "function_definition")
    return scanner_ == nullptr || !scanner_->is_ignored(n, UINT32_MAX);
  if (ty == "template_declaration") {
    uint32_t m = ts_node_named_child_count(n);
    for (uint32_t i = 0; i < m; ++i) {
      TSNode ch = ts_node_named_child(n, i);
      if (t(ch) == "function_definition")
        return scanner_ == nullptr ||
               !scanner_->is_ignored(ch, ts_node_start_point(n).row);
    }
  }
  uint32_t m = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i)
    if (has_scored_function(ts_node_named_child(n, i))) return true;
  return false;
}

GSGNode CLikeGSGBuilder::build_module(TSNode root, const string& src,
                                      bool check_script) {
  GSGNode module;
  module.kind = GSGNodeKind::Module;
  module.loc = loc(root);
  module_guard_ = find_module_guard(root, src);
  IgnoreScanner scanner(root, src, comment_types());
  scanner_ = &scanner;
  build_module_nodes(root, src, module.children, check_script);
  scanner_ = nullptr;
  module_guard_ = TSNode{};
  return module;
}

void CLikeGSGBuilder::collect_default_args(TSNode n, const string& src,
                                           GSGNode& header) {
  if (ts_node_is_null(n)) return;
  string ty = t(n);
  if (ty == "optional_parameter_declaration") {
    TSNode def = ts_node_child_by_field_name(n, "default_value", 13);
    collect_expr(def, src, header);
    return;
  }
  if (ty == "init_declarator") {
    collect_default_args(ts_node_child_by_field_name(n, "declarator", 10), src,
                         header);
    return;
  }
  if (ty == "lambda_expression" || ty == "conditional_expression" ||
      ty == "binary_expression" || ty == "call_expression")
    return;
  uint32_t m = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i)
    collect_default_args(ts_node_named_child(n, i), src, header);
}

void CLikeGSGBuilder::emit_default_header(TSNode n, const string& src,
                                          std::vector<GSGNode>& out) {
  if (ts_node_is_null(n)) return;
  GSGNode header;
  header.kind = GSGNodeKind::Header;
  header.loc = loc(n);
  collect_default_args(n, src, header);
  if (!header.addl_cost && header.children.empty()) return;
  GSGNode fn;
  fn.kind = GSGNodeKind::Function;
  fn.loc = loc(n);
  fn.children.emplace_back(std::move(header));
  out.emplace_back(std::move(fn));
}

void CLikeGSGBuilder::collect_decl_values(TSNode n, const string& src,
                                          std::vector<GSGNode>& out) {
  if (ts_node_is_null(n)) return;
  string ty = t(n);
  if (ty == "init_declarator") {
    TSNode value = ts_node_child_by_field_name(n, "value", 5);
    if (!ts_node_is_null(value)) {
      GSGNode e;
      e.kind = GSGNodeKind::Expr;
      e.loc = loc(value);
      collect_expr(value, src, e);
      if (e.addl_cost || !e.children.empty()) out.emplace_back(std::move(e));
    }
    collect_decl_values(ts_node_child_by_field_name(n, "declarator", 10), src,
                        out);
    return;
  }
  if (ty == "lambda_expression" || ty == "conditional_expression" ||
      ty == "binary_expression" || ty == "call_expression")
    return;
  uint32_t m = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i)
    collect_decl_values(ts_node_named_child(n, i), src, out);
}

void CLikeGSGBuilder::process_module_declaration(TSNode decl, const string& src,
                                                 std::vector<GSGNode>& out,
                                                 bool include_values,
                                                 bool check_script) {
  TSNode declarator = ts_node_child_by_field_name(decl, "declarator", 10);
  emit_default_header(declarator, src, out);
  if (include_values) {
    collect_decl_values(declarator, src, out);
    TSNode val = ts_node_child_by_field_name(decl, "value", 5);
    if (!ts_node_is_null(val)) push_expr(out, val, val, src);
  }
  uint32_t m = ts_node_named_child_count(decl);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode ch = ts_node_named_child(decl, i);
    if (is_aggregate_type_name(t(ch))) {
      out.emplace_back(build_module_class(ch, src, check_script));
      continue;
    }
    if (!include_values || ts_node_eq(ch, declarator)) continue;
    push_expr(out, ch, ch, src);
  }
}

GSGNode CLikeGSGBuilder::build_module_class(TSNode n, const string& src,
                                            bool check_script) {
  GSGNode cls;
  cls.kind = GSGNodeKind::Class;
  cls.loc = loc(n);
  GSGNode header;
  header.kind = GSGNodeKind::Header;
  header.loc = loc(n);
  uint32_t cn = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < cn; ++i) {
    TSNode ch = ts_node_named_child(n, i);
    if (t(ch) == "base_class_clause") collect_expr(ch, src, header);
  }
  if (header.addl_cost || !header.children.empty())
    cls.children.emplace_back(std::move(header));
  TSNode body = ts_node_child_by_field_name(n, "body", 4);
  uint32_t m = ts_node_is_null(body) ? 0 : ts_node_named_child_count(body);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode mem = ts_node_named_child(body, i);
    switch (class_member_kind(t(mem))) {
      case ClassMemberKind::Function: {
        TSNode decl = ts_node_child_by_field_name(mem, "declarator", 10);
        emit_default_header(decl, src, cls.children);
        break;
      }
      case ClassMemberKind::Declaration:
        process_module_declaration(mem, src, cls.children, check_script,
                                   check_script);
        break;
      case ClassMemberKind::Aggregate:
        cls.children.emplace_back(build_module_class(mem, src, check_script));
        break;
      case ClassMemberKind::Preproc:
        build_module_preproc(mem, src, cls.children, GSGNodeKind::If,
                             check_script,
                             /*include_values=*/check_script,
                             /*score_condition=*/check_script);
        break;
      case ClassMemberKind::Module:
        build_module_nodes(mem, src, cls.children, check_script,
                           /*include_values=*/check_script,
                           /*score_condition=*/check_script);
        break;
      case ClassMemberKind::Ignore:
        break;
    }
  }
  return cls;
}

void CLikeGSGBuilder::build_module_preproc(TSNode n, const string& src,
                                           std::vector<GSGNode>& out,
                                           GSGNodeKind kind, bool check_script,
                                           bool include_values,
                                           bool score_condition,
                                           bool suppress_chain) {
  TSNode cond = ts_node_child_by_field_name(n, "condition", 9);
  TSNode name = ts_node_child_by_field_name(n, "name", 4);
  TSNode alt = ts_node_child_by_field_name(n, "alternative", 11);
  const bool owned = suppress_chain || has_scored_function(n);
  const bool emit = score_condition && !owned;
  std::vector<GSGNode>* target = &out;
  GSGNode g;
  if (emit) {
    g.kind = kind;
    g.loc = loc(n);
    push_header(g, cond, src);
    target = &g.children;
  }
  uint32_t m = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode ch = ts_node_named_child(n, i);
    if (ts_node_eq(ch, cond) || ts_node_eq(ch, name) || ts_node_eq(ch, alt))
      continue;
    build_module_nodes(ch, src, *target, check_script, include_values,
                       score_condition);
  }
  if (emit) out.emplace_back(std::move(g));
  if (ts_node_is_null(alt)) return;
  build_module_preproc(
    alt, src, out,
    t(alt) == "preproc_else" ? GSGNodeKind::Else : GSGNodeKind::ElseIf,
    check_script, include_values, score_condition, owned);
}

void CLikeGSGBuilder::build_module_nodes(TSNode n, const string& src,
                                         std::vector<GSGNode>& out,
                                         bool check_script, bool include_values,
                                         bool score_condition) {
  string ty = t(n);
  switch (module_node_kind(ty)) {
    case ModuleNodeKind::Function: {
      TSNode decl = ts_node_child_by_field_name(n, "declarator", 10);
      emit_default_header(decl, src, out);
      return;
    }
    case ModuleNodeKind::Declaration:
      process_module_declaration(n, src, out, include_values, check_script);
      return;
    case ModuleNodeKind::Aggregate:
      out.emplace_back(build_module_class(n, src, check_script));
      return;
    case ModuleNodeKind::Namespace: {
      TSNode body = ts_node_child_by_field_name(n, "body", 4);
      if (!ts_node_is_null(body))
        build_module_nodes(body, src, out, check_script, include_values,
                           score_condition);
      return;
    }
    case ModuleNodeKind::Preproc: {
      if (ts_node_eq(n, module_guard_)) {
        for (TSNode ch : preproc_body_children(n))
          build_module_nodes(ch, src, out, check_script, include_values,
                             score_condition);
        return;
      }
      build_module_preproc(n, src, out, GSGNodeKind::If, check_script,
                           include_values, score_condition);
      return;
    }
    case ModuleNodeKind::Lambda:
      return;
    case ModuleNodeKind::Statement:
      build_statement(n, src, out);
      return;
    case ModuleNodeKind::Other:
      break;
  }
  uint32_t m = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i)
    build_module_nodes(ts_node_named_child(n, i), src, out, check_script,
                       include_values, score_condition);
}

void CLikeGSGBuilder::collect_functions_in_scope(TSNode n, const string& src,
                                                 const string& qual,
                                                 std::vector<GSGNode>& out) {
  int m = ts_node_named_child_count(n);
  for (int i = 0; i < m; ++i)
    collect_function_child(ts_node_named_child(n, i), src, qual, out);
}

void CLikeGSGBuilder::collect_function_child(TSNode ch, const string& src,
                                             const string& qual,
                                             std::vector<GSGNode>& out) {
  switch (function_child_kind(t(ch))) {
    case FunctionChildKind::Function: {
      const bool ignored = !not_ignored(scanner_, ch, UINT32_MAX);
      if (ignored && !include_ignored_functions_) return;
      string merged = merge_qualifier(qual, compute_ancestor_qual(ch, src));
      GSGNode fn = build_function(ch, src, merged);
      fn.ignored = ignored;
      out.emplace_back(std::move(fn));
      return;
    }
    case FunctionChildKind::Preproc: {
      if (!ts_node_is_null(module_guard_) && ts_node_eq(ch, module_guard_)) {
        for (TSNode child : preproc_body_children(ch))
          collect_function_child(child, src, qual, out);
        return;
      }
      collect_preproc_functions(ch, src, qual, out);
      return;
    }
    case FunctionChildKind::Template: {
      collect_template_functions(
        ch, src, qual, scanner_, include_ignored_functions_,
        [&](TSNode fn, const string& q, bool ignored) {
          GSGNode g = build_function(fn, src, q);
          g.ignored = ignored;
          out.emplace_back(std::move(g));
        },
        [&](TSNode scope, const string& q) {
          collect_functions_in_scope(scope, src, q, out);
        },
        [&](TSNode child, const string& q) {
          collect_function_child(child, src, q, out);
        });
      return;
    }
    case FunctionChildKind::Aggregate: {
      TSNode nm = ts_node_child_by_field_name(ch, "name", 4);
      string q = qualify_name(qual, nm, src);
      TSNode body = ts_node_child_by_field_name(ch, "body", 4);
      if (!ts_node_is_null(body)) collect_functions_in_scope(body, src, q, out);
      return;
    }
    case FunctionChildKind::Namespace: {
      TSNode nm = ts_node_child_by_field_name(ch, "name", 4);
      string q = qualify_name(qual, nm, src);
      TSNode body = ts_node_child_by_field_name(ch, "body", 4);
      if (!ts_node_is_null(body)) collect_functions_in_scope(body, src, q, out);
      return;
    }
    case FunctionChildKind::Other:
      break;
  }
  collect_functions_in_scope(ch, src, qual, out);
}

void CLikeGSGBuilder::collect_preproc_functions(TSNode n, const string& src,
                                                const string& qual,
                                                std::vector<GSGNode>& out) {
  const auto branches = preproc_branches(n);
  auto add_header = [&](GSGNode& g, TSNode cond) { push_header(g, cond, src); };
  for (std::size_t k = 0; k < branches.size(); ++k) {
    std::vector<GSGNode> fns;
    for (TSNode ch : preproc_body_children(branches[k].node))
      collect_function_child(ch, src, qual, fns);
    for (auto& fn : fns) {
      auto chain = build_preproc_chain(branches, k, fn.children, add_header);
      fn.children = std::move(chain);
      out.emplace_back(std::move(fn));
    }
  }
}

static void trim_decl_name(string& s) {
  size_t a = s.find_first_not_of(" \t\n");
  size_t b = s.find_last_not_of(" \t\n");
  if (a == string::npos)
    s.clear();
  else
    s = s.substr(a, b - a + 1);
}

static string declarator_prefix_name(TSNode decl, const string& src) {
  string_view full = node_text(src, decl);
  size_t p = full.find('(');
  if (p == string::npos) return {};
  string pre(full.substr(0, p));
  trim_decl_name(pre);
  while (!pre.empty() && (pre[0] == '*' || pre[0] == '&' || pre[0] == '('))
    pre.erase(pre.begin());
  trim_decl_name(pre);
  return pre;
}

string CLikeGSGBuilder::function_name_from_declarator(TSNode decl,
                                                      const string& src) {
  string prefix = declarator_prefix_name(decl, src);
  if (!prefix.empty()) return prefix;
  int n = ts_node_named_child_count(decl);
  for (int i = 0; i < n; ++i) {
    TSNode ch = ts_node_named_child(decl, i);
    string ty = t(ch);
    if (ty == "identifier" || ty == "field_identifier")
      return string(slice(src, ch));
    string nested = function_name_from_declarator(ch, src);
    if (!nested.empty()) return nested;
  }
  return string{};
}

void CLikeGSGBuilder::collect_constructor_initializers(
  TSNode list, const string& src, std::vector<GSGNode>& out) {
  if (ts_node_is_null(list)) return;
  uint32_t m = ts_node_named_child_count(list);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode ch = ts_node_named_child(list, i);
    if (t(ch) != "field_initializer") continue;
    TSNode value{};
    uint32_t cm = ts_node_named_child_count(ch);
    for (uint32_t j = 0; j < cm; ++j) {
      TSNode part = ts_node_named_child(ch, j);
      string pt = t(part);
      if (pt == "argument_list" || pt == "initializer_list") value = part;
    }
    push_expr(out, ts_node_is_null(value) ? ch : value, ch, src);
  }
}

GSGNode CLikeGSGBuilder::build_function(TSNode n, const string& src) {
  GSGNode g;
  g.kind = GSGNodeKind::Function;
  g.loc = loc(n);
  TSNode decl = ts_node_child_by_field_name(n, "declarator", 10);
  if (!ts_node_is_null(decl)) g.name = function_name_from_declarator(decl, src);
  const FunctionBodyInfo info = find_function_body(n);
  collect_constructor_initializers(info.initializers, src, g.children);
  if (!ts_node_is_null(info.body) && t(info.body) == "try_statement")
    build_statement(info.body, src, g.children);
  else
    build_block_children(info.body, src, g.children);
  return g;
}

GSGNode CLikeGSGBuilder::build_function(TSNode n, const string& src,
                                        const string& qual) {
  GSGNode g = build_function(n, src);
  if (!qual.empty() && !g.name.empty()) {
    string prefix = qual + "::";
    if (g.name.rfind(prefix, 0) != 0) g.name = prefix + g.name;
  }
  return g;
}

void CLikeGSGBuilder::build_preproc(TSNode n, const string& src,
                                    std::vector<GSGNode>& out,
                                    GSGNodeKind kind) {
  GSGNode g;
  g.kind = kind;
  g.loc = loc(n);
  TSNode cond = ts_node_child_by_field_name(n, "condition", 9);
  TSNode name = ts_node_child_by_field_name(n, "name", 4);
  TSNode alt = ts_node_child_by_field_name(n, "alternative", 11);
  push_header(g, cond, src);
  uint32_t m = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode ch = ts_node_named_child(n, i);
    if (!ts_node_eq(ch, cond) && !ts_node_eq(ch, name) && !ts_node_eq(ch, alt))
      build_statement(ch, src, g.children);
  }
  out.emplace_back(std::move(g));
  if (ts_node_is_null(alt)) return;
  build_preproc(
    alt, src, out,
    t(alt) == "preproc_else" ? GSGNodeKind::Else : GSGNodeKind::ElseIf);
}

GSGNode CLikeGSGBuilder::build_lambda(TSNode n, const string& src) {
  GSGNode g;
  g.kind = GSGNodeKind::Function;
  g.loc = loc(n);
  g.name = "lambda @ " + std::to_string(g.loc.row) + ":" +
           std::to_string(g.loc.start_col);
  TSNode body = ts_node_child_by_field_name(n, "body", 4);
  if (!ts_node_is_null(body)) {
    build_block_children(body, src, g.children);
  }
  return g;
}

CLikeGSGBuilder::CLikeGSGBuilder(bool cpp)
    : StmtBuilderBase(
        ExprSpec{
          .paren_types = {"parenthesized_expression",
                          "preproc_parenthesized_expression"},
          .bool_types = {"binary_expression", "preproc_binary_expression"},
          .and_ops = {"&&", "and"},
          .or_ops = {"||", "or"}},
        StmtSpec{
          .block_types = {"compound_statement"},
          .if_types = {"if_statement"},
          .while_types = {"while_statement"},
          .do_types = {"do_statement"},
          .for_types = {"for_statement", "for_range_loop"},
          .for_header_fields = {"initializer", "condition", "update", "right"},
          .switch_types = {"switch_statement"},
          .switch_header_field = "condition",
          .case_types = {"case_statement", "default_statement"},
          .try_types = {"try_statement", "seh_try_statement"},
          .catch_types = {"catch_clause", "seh_except_clause"},
          .finally_types = {"seh_finally_clause"},
          .ternary_types = {"conditional_expression"},
          .jumps = {{"goto_statement", ""}, {"seh_leave_statement", ""}}}),
      cpp_(cpp) {}

bool CLikeGSGBuilder::collect_function_like(TSNode n, const string& src,
                                            GSGNode& into) {
  string ty = t(n);
  if (ty == "lambda_expression") {
    into.children.emplace_back(build_lambda(n, src));
    return true;
  }
  if (ty == "function_definition") {
    GSGNode header;
    header.kind = GSGNodeKind::Header;
    header.loc = loc(n);
    collect_default_args(ts_node_child_by_field_name(n, "declarator", 10), src,
                         header);
    if (header.addl_cost || !header.children.empty())
      into.children.emplace_back(std::move(header));
    into.children.emplace_back(build_function(n, src));
    return true;
  }
  return false;
}

bool CLikeGSGBuilder::build_known_statement(TSNode s, const string& src,
                                            std::vector<GSGNode>& out) {
  string ty = t(s);
  if (ty != "preproc_if" && ty != "preproc_ifdef")
    return StmtBuilderBase::build_known_statement(s, src, out);
  build_preproc(s, src, out, GSGNodeKind::If);
  return true;
}
