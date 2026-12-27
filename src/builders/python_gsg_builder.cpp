#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../include/builders/python_gsg_builder.h"

using std::string;
using std::string_view;

static inline string node_type(TSNode n) {
  return string(ts_node_grammar_type(n));
}

string_view PythonGSGBuilder::get_identifier(TSNode node,
                                             const string& source) {
  TSNode name = ts_node_child_by_field_name(node, "name", 4);
  return slice(source, name);
}

void PythonGSGBuilder::collect_defaults(TSNode parameters, const string& source,
                                        GSGNode& into) {
  if (ts_node_is_null(parameters)) return;
  uint32_t n = ts_node_named_child_count(parameters);
  for (uint32_t i = 0; i < n; ++i) {
    TSNode p = ts_node_named_child(parameters, i);
    string pt = node_type(p);
    if (pt == "default_parameter" || pt == "typed_default_parameter")
      collect_expr(ts_node_child_by_field_name(p, "value", 5), source, into);
  }
}

void PythonGSGBuilder::collect_definition_header(TSNode decorated, TSNode def,
                                                 const string& source,
                                                 GSGNode& into) {
  if (!ts_node_is_null(decorated)) {
    uint32_t n = ts_node_named_child_count(decorated);
    for (uint32_t i = 0; i < n; ++i) {
      TSNode d = ts_node_named_child(decorated, i);
      if (node_type(d) == "decorator") collect_expr(d, source, into);
    }
  }
  if (node_type(def) == "class_definition")
    collect_expr(ts_node_child_by_field_name(def, "superclasses", 12), source,
                 into);
  else
    collect_defaults(ts_node_child_by_field_name(def, "parameters", 10), source,
                     into);
}

PythonGSGBuilder::PythonGSGBuilder()
    : ExprBuilderBase(ExprSpec{.paren_types = {"parenthesized_expression"},
                               .bool_types = {"boolean_operator"},
                               .and_ops = {"and"},
                               .or_ops = {"or"}}) {}

bool PythonGSGBuilder::collect_special(TSNode node, const string& source,
                                       GSGNode& into, bool /*is_root*/) {
  string t = node_type(node);
  if (t == "lambda") {
    GSGNode fn = expr_node(GSGNodeKind::Function, node);
    GSGNode defaults = expr_node(GSGNodeKind::Header, node);
    collect_defaults(ts_node_child_by_field_name(node, "parameters", 10),
                     source, defaults);
    if (defaults.addl_cost || !defaults.children.empty())
      fn.children.emplace_back(std::move(defaults));
    collect_expr(ts_node_child_by_field_name(node, "body", 4), source, fn);
    into.children.emplace_back(std::move(fn));
    return true;
  }
  if (t == "conditional_expression") {
    GSGNode tern;
    tern.kind = GSGNodeKind::Ternary;
    tern.loc = loc(node);
    int part = 0;
    uint32_t m = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < m; ++i) {
      TSNode ch = ts_node_named_child(node, i);
      if (ts_node_is_extra(ch)) continue;
      if (part++ == 1)
        push_header(tern, ch, source);
      else
        collect_expr(ch, source, tern);
    }
    into.children.emplace_back(std::move(tern));
    return true;
  }
  return false;
}

GSGNode PythonGSGBuilder::expr_node(GSGNodeKind kind, TSNode loc_node) {
  GSGNode e;
  e.kind = kind;
  e.loc = loc(loc_node);
  return e;
}

void PythonGSGBuilder::push_else(TSNode else_clause, const string& source,
                                 std::vector<GSGNode>& out) {
  if (ts_node_is_null(else_clause)) return;
  GSGNode el = expr_node(GSGNodeKind::Else, else_clause);
  build_block_children(clause_body(else_clause), source, el.children);
  out.emplace_back(std::move(el));
}

TSNode PythonGSGBuilder::clause_body(TSNode clause) {
  TSNode body = ts_node_child_by_field_name(clause, "body", 4);
  if (!ts_node_is_null(body)) return body;
  uint32_t n = ts_node_named_child_count(clause);
  for (uint32_t i = 0; i < n; ++i) {
    TSNode cand = ts_node_named_child(clause, i);
    if (node_type(cand) == "block") return cand;
  }
  return body;
}

std::vector<GSGNode> PythonGSGBuilder::build_functions(TSNode root,
                                                       const string& source) {
  std::vector<GSGNode> funcs;
  IgnoreScanner scanner(root, source);
  collect_functions(root, source, "", funcs, scanner);
  ignore_hits_ = scanner.hits();
  return funcs;
}

GSGNode PythonGSGBuilder::build_module(TSNode root, const string& source,
                                       bool check_script) {
  module_mode_ = true;
  module_check_script_ = check_script;
  GSGNode module;
  module.kind = GSGNodeKind::Module;
  module.loc = loc(root);
  build_block_children(root, source, module.children);
  module_mode_ = false;
  return module;
}

void PythonGSGBuilder::collect_functions(TSNode node, const string& source,
                                         const string& qual,
                                         std::vector<GSGNode>& out,
                                         IgnoreScanner& scanner,
                                         TSNode decorated) {
  static const std::vector<string_view> suites = {
    "module",          "block",         "if_statement",   "for_statement",
    "while_statement", "try_statement", "with_statement", "match_statement",
    "elif_clause",     "else_clause",   "except_clause",  "except_group_clause",
    "finally_clause",  "case_clause"};
  string t = node_type(node);
  if (t == "decorated_definition") {
    TSNode def = ts_node_child_by_field_name(node, "definition", 10);
    if (!ts_node_is_null(def)) {
      if (node_type(def) == "function_definition")
        collect_functions(def, source, qual, out, scanner, node);
      else
        collect_functions(def, source, qual, out, scanner);
    }
    return;
  }
  if (t == "function_definition") {
    const bool is_decorated = !ts_node_is_null(decorated);
    const unsigned override_row = is_decorated
                                    ? ts_node_start_point(decorated).row
                                    : std::numeric_limits<unsigned>::max();
    if (scanner.is_ignored(node, override_row)) return;
    GSGNode f = build_function(node, source);
    if (is_decorated) f.loc = loc(decorated);
    if (!qual.empty()) f.name = qual + "::" + f.name;
    out.emplace_back(std::move(f));
    return;
  }
  if (t == "class_definition") {
    string name(get_identifier(node, source));
    string q = qual.empty() ? name : qual + "::" + name;
    collect_functions(ts_node_child_by_field_name(node, "body", 4), source, q,
                      out, scanner);
    return;
  }
  if (std::ranges::find(suites, t) == suites.end()) return;
  uint32_t n = ts_node_named_child_count(node);
  for (uint32_t i = 0; i < n; ++i)
    collect_functions(ts_node_named_child(node, i), source, qual, out, scanner);
}

GSGNode PythonGSGBuilder::build_function(TSNode node, const string& source) {
  GSGNode f;
  f.kind = GSGNodeKind::Function;
  f.name = std::string(get_identifier(node, source));
  f.loc = loc(node);
  build_function_body(node, source, f.children);
  return f;
}

static std::vector<TSNode> statements_of(TSNode block) {
  std::vector<TSNode> out;
  if (ts_node_is_null(block)) return out;
  uint32_t n = ts_node_named_child_count(block);
  for (uint32_t i = 0; i < n; ++i) {
    TSNode ch = ts_node_named_child(block, i);
    if (!ts_node_is_extra(ch)) out.push_back(ch);
  }
  return out;
}

static bool is_docstring(TSNode stmt) {
  if (node_type(stmt) != "expression_statement" ||
      ts_node_named_child_count(stmt) != 1)
    return false;
  string t = node_type(ts_node_named_child(stmt, 0));
  return t == "string" || t == "concatenated_string";
}

static TSNode definition_of(TSNode stmt) {
  if (node_type(stmt) == "decorated_definition")
    return ts_node_child_by_field_name(stmt, "definition", 10);
  return stmt;
}

bool PythonGSGBuilder::returns_inner(TSNode ret, string_view inner,
                                     const string& source) {
  auto is_inner = [&](TSNode e) {
    return !ts_node_is_null(e) && node_type(e) == "identifier" &&
           slice(source, e) == inner;
  };
  std::vector<TSNode> parts = statements_of(ret);
  if (parts.size() != 1) return false;
  TSNode value = parts[0];
  if (node_type(value) != "call") return is_inner(value);
  if (is_inner(ts_node_child_by_field_name(value, "function", 8))) return false;
  TSNode args = ts_node_child_by_field_name(value, "arguments", 9);
  if (ts_node_is_null(args) || node_type(args) != "argument_list") return false;
  for (TSNode a : statements_of(args)) {
    if (node_type(a) == "keyword_argument"
          ? is_inner(ts_node_child_by_field_name(a, "value", 5))
          : is_inner(a))
      return true;
  }
  return false;
}

void PythonGSGBuilder::build_function_body(TSNode def, const string& source,
                                           std::vector<GSGNode>& out) {
  TSNode body = ts_node_child_by_field_name(def, "body", 4);
  std::vector<TSNode> stmts = statements_of(body);
  size_t first = (!stmts.empty() && is_docstring(stmts[0])) ? 1 : 0;
  if (stmts.size() == first + 2 &&
      node_type(stmts[first + 1]) == "return_statement") {
    TSNode inner = definition_of(stmts[first]);
    if (!ts_node_is_null(inner) && node_type(inner) == "function_definition" &&
        returns_inner(stmts[first + 1], get_identifier(inner, source),
                      source)) {
      GSGNode header = expr_node(GSGNodeKind::Expr, stmts[first]);
      collect_definition_header(
        ts_node_eq(inner, stmts[first]) ? TSNode{} : stmts[first], inner,
        source, header);
      if (header.addl_cost || !header.children.empty())
        out.emplace_back(std::move(header));
      build_function_body(inner, source, out);
      push_expr(out, stmts[first + 1], stmts[first + 1], source);
      return;
    }
  }
  build_block_children(body, source, out);
}

void PythonGSGBuilder::append_method_headers(TSNode body, const string& source,
                                             std::vector<GSGNode>& out) {
  auto emit_header = [&](TSNode stmt, TSNode def) {
    GSGNode header = expr_node(GSGNodeKind::Header, stmt);
    collect_definition_header(ts_node_eq(def, stmt) ? TSNode{} : stmt, def,
                              source, header);
    if (!header.addl_cost && header.children.empty()) return;
    GSGNode fn = expr_node(GSGNodeKind::Function, def);
    fn.children.emplace_back(std::move(header));
    out.emplace_back(std::move(fn));
  };
  auto visit = [&](auto&& self, TSNode node) -> void {
    if (ts_node_is_null(node)) return;
    string ty = node_type(node);
    if (ty == "decorated_definition") {
      TSNode def = ts_node_child_by_field_name(node, "definition", 10);
      if (ts_node_is_null(def)) return;
      string dty = node_type(def);
      if (dty == "function_definition") {
        emit_header(node, def);
        return;
      }
      if (dty == "class_definition") {
        emit_header(node, def);
        self(self, ts_node_child_by_field_name(def, "body", 4));
        return;
      }
      return;
    }
    if (ty == "function_definition") {
      emit_header(node, node);
      return;
    }
    if (ty == "class_definition") {
      emit_header(node, node);
      self(self, ts_node_child_by_field_name(node, "body", 4));
      return;
    }
    if (ty == "expression_statement" || ty == "assignment" ||
        ty == "augmented_assignment" || ty == "return_statement" ||
        ty == "import_statement" || ty == "import_from_statement" ||
        ty == "pass_statement" || ty == "raise_statement" ||
        ty == "assert_statement" || ty == "delete_statement")
      return;
    uint32_t n = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < n; ++i) self(self, ts_node_named_child(node, i));
  };
  visit(visit, body);
}

void PythonGSGBuilder::build_definition(TSNode stmt, const string& source,
                                        std::vector<GSGNode>& out) {
  TSNode def = definition_of(stmt);
  if (ts_node_is_null(def)) return;
  bool is_class = node_type(def) == "class_definition";
  if (!is_class && node_type(def) != "function_definition") return;
  GSGNode header = expr_node(GSGNodeKind::Header, stmt);
  collect_definition_header(ts_node_eq(def, stmt) ? TSNode{} : stmt, def,
                            source, header);
  const bool has_header = header.addl_cost || !header.children.empty();
  if (module_mode_) {
    if (is_class) {
      GSGNode g = expr_node(GSGNodeKind::Class, def);
      if (has_header) g.children.emplace_back(std::move(header));
      TSNode body = ts_node_child_by_field_name(def, "body", 4);
      if (module_check_script_)
        build_block_children(body, source, g.children);
      else
        append_method_headers(body, source, g.children);
      out.emplace_back(std::move(g));
    } else if (has_header) {
      GSGNode fn = expr_node(GSGNodeKind::Function, def);
      fn.children.emplace_back(std::move(header));
      out.emplace_back(std::move(fn));
    }
    return;
  }
  if (has_header) out.emplace_back(std::move(header));
  GSGNode g =
    expr_node(is_class ? GSGNodeKind::Class : GSGNodeKind::Function, def);
  if (is_class)
    build_block_children(ts_node_child_by_field_name(def, "body", 4), source,
                         g.children);
  else
    build_function_body(def, source, g.children);
  out.emplace_back(std::move(g));
}

void PythonGSGBuilder::build_try(TSNode node, const string& source,
                                 std::vector<GSGNode>& out) {
  GSGNode tr = expr_node(GSGNodeKind::Try, node);
  TSNode body = ts_node_child_by_field_name(node, "body", 4);
  if (!ts_node_is_null(body)) build_block_children(body, source, tr.children);
  out.emplace_back(std::move(tr));

  uint32_t m = ts_node_named_child_count(node);
  for (uint32_t j = 0; j < m; ++j) {
    TSNode ch = ts_node_named_child(node, j);
    string cht = node_type(ch);
    if (cht == "except_clause") {
      GSGNode ex = expr_node(GSGNodeKind::Except, ch);
      TSNode exbody = clause_body(ch);
      uint32_t en = ts_node_named_child_count(ch);
      for (uint32_t k = 0; k < en; ++k) {
        TSNode part = ts_node_named_child(ch, k);
        if (!ts_node_eq(part, exbody) && !ts_node_is_extra(part))
          push_header(ex, part, source);
      }
      build_block_children(exbody, source, ex.children);
      out.emplace_back(std::move(ex));
    } else if (cht == "else_clause") {
      push_else(ch, source, out);
    } else if (cht == "finally_clause") {
      GSGNode fin = expr_node(GSGNodeKind::Finally, ch);
      build_block_children(clause_body(ch), source, fin.children);
      out.emplace_back(std::move(fin));
    }
  }
}

void PythonGSGBuilder::build_match(TSNode node, const string& source,
                                   std::vector<GSGNode>& out) {
  GSGNode sw = expr_node(GSGNodeKind::Switch, node);
  TSNode body = ts_node_child_by_field_name(node, "body", 4);
  uint32_t sn = ts_node_named_child_count(node);
  for (uint32_t i = 0; i < sn; ++i) {
    TSNode ch = ts_node_named_child(node, i);
    if (!ts_node_eq(ch, body) && !ts_node_is_extra(ch))
      push_header(sw, ch, source);
  }
  uint32_t n = ts_node_is_null(body) ? 0 : ts_node_named_child_count(body);
  for (uint32_t i = 0; i < n; ++i) {
    TSNode cc = ts_node_named_child(body, i);
    if (node_type(cc) != "case_clause") continue;
    GSGNode cs = expr_node(GSGNodeKind::Case, cc);
    push_header(cs, ts_node_child_by_field_name(cc, "guard", 5), source);
    build_block_children(ts_node_child_by_field_name(cc, "consequence", 11),
                         source, cs.children);
    sw.children.emplace_back(std::move(cs));
  }
  out.emplace_back(std::move(sw));
}

void PythonGSGBuilder::collect_assignment(TSNode node, const string& source,
                                          GSGNode& into) {
  collect_expr(ts_node_child_by_field_name(node, "left", 4), source, into);
  TSNode right = ts_node_child_by_field_name(node, "right", 5);
  if (!ts_node_is_null(right) && node_type(right) == "assignment")
    collect_assignment(right, source, into);
  else
    collect_expr(right, source, into);
}

void PythonGSGBuilder::build_expression_statement(TSNode stmt,
                                                  const string& source,
                                                  std::vector<GSGNode>& out) {
  GSGNode e = expr_node(GSGNodeKind::Expr, stmt);
  uint32_t n = ts_node_named_child_count(stmt);
  for (uint32_t i = 0; i < n; ++i) {
    TSNode sub = ts_node_named_child(stmt, i);
    if (node_type(sub) == "assignment")
      collect_assignment(sub, source, e);
    else
      collect_expr(sub, source, e);
  }
  if (e.addl_cost || !e.children.empty()) out.emplace_back(std::move(e));
}

void PythonGSGBuilder::build_block_children(TSNode block, const string& source,
                                            std::vector<GSGNode>& out) {
  if (ts_node_is_null(block)) return;
  uint32_t n = ts_node_named_child_count(block);
  for (uint32_t i = 0; i < n; ++i) {
    TSNode stmt = ts_node_named_child(block, i);
    string t = node_type(stmt);
    if (t == "for_statement" || t == "while_statement")
      build_loop(stmt, source, out);
    else if (t == "if_statement")
      build_if(stmt, source, out);
    else if (t == "match_statement")
      build_match(stmt, source, out);
    else if (t == "try_statement")
      build_try(stmt, source, out);
    else if (t == "return_statement" || t == "raise_statement" ||
             t == "assert_statement" || t == "delete_statement")
      push_expr(out, stmt, stmt, source);
    else if (t == "with_statement") {
      GSGNode w = expr_node(GSGNodeKind::With, stmt);
      uint32_t m = ts_node_named_child_count(stmt);
      for (uint32_t j = 0; j < m; ++j) {
        TSNode ch = ts_node_named_child(stmt, j);
        if (node_type(ch) == "with_clause") push_header(w, ch, source);
      }
      build_block_children(ts_node_child_by_field_name(stmt, "body", 4), source,
                           w.children);
      out.emplace_back(std::move(w));
    } else if (t == "expression_statement") {
      build_expression_statement(stmt, source, out);
    } else if (t == "function_definition" || t == "class_definition" ||
               t == "decorated_definition") {
      build_definition(stmt, source, out);
    }
  }
}

void PythonGSGBuilder::build_loop(TSNode node, const string& source,
                                  std::vector<GSGNode>& out) {
  GSGNode g = expr_node(
    node_type(node) == "for_statement" ? GSGNodeKind::For : GSGNodeKind::While,
    node);
  for (string_view f : {"condition", "left", "right"})
    push_header(g, ts_node_child_by_field_name(node, f.data(), f.size()),
                source);
  build_block_children(ts_node_child_by_field_name(node, "body", 4), source,
                       g.children);
  out.emplace_back(std::move(g));
  push_else(ts_node_child_by_field_name(node, "alternative", 11), source, out);
}

void PythonGSGBuilder::build_if(TSNode node, const string& source,
                                std::vector<GSGNode>& out) {
  GSGNode g = expr_node(GSGNodeKind::If, node);
  push_header(g, ts_node_child_by_field_name(node, "condition", 9), source);
  build_block_children(ts_node_child_by_field_name(node, "consequence", 11),
                       source, g.children);
  out.emplace_back(std::move(g));

  int n = ts_node_named_child_count(node);
  for (int i = 0; i < n; ++i) {
    TSNode ch = ts_node_named_child(node, i);
    string t = node_type(ch);
    if (t == "elif_clause") {
      GSGNode eif = expr_node(GSGNodeKind::ElseIf, ch);
      push_header(eif, ts_node_child_by_field_name(ch, "condition", 9), source);
      build_block_children(ts_node_child_by_field_name(ch, "consequence", 11),
                           source, eif.children);
      out.emplace_back(std::move(eif));
    } else if (t == "else_clause") {
      push_else(ch, source, out);
    }
  }
}
