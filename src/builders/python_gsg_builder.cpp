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

static GSGNode make_expr_node(GSGNodeKind kind, TSNode loc_node) {
  GSGNode e;
  e.kind = kind;
  e.loc = ExprBuilderBase::loc(loc_node);
  return e;
}

static TSNode definition_source_node(TSNode def, TSNode stmt) {
  return ts_node_eq(def, stmt) ? TSNode{} : stmt;
}

GSGNode PythonGSGBuilder::expr_node(GSGNodeKind kind, TSNode loc_node) {
  return make_expr_node(kind, loc_node);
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
                                                       const string& source,
                                                       bool include_ignored) {
  std::vector<GSGNode> funcs;
  IgnoreScanner scanner(root, source, comment_types());
  include_ignored_functions_ = include_ignored;
  collect_functions(root, source, "", funcs, scanner);
  include_ignored_functions_ = false;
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

enum class FunctionNodeKind : uint8_t {
  Other,
  Decorated,
  Function,
  Class,
  Suite
};

static FunctionNodeKind function_node_kind(TSNode node) {
  const string t = node_type(node);
  if (t == "decorated_definition") return FunctionNodeKind::Decorated;
  if (t == "function_definition") return FunctionNodeKind::Function;
  if (t == "class_definition") return FunctionNodeKind::Class;
  static const std::vector<string_view> suites = {
    "module",          "block",         "if_statement",   "for_statement",
    "while_statement", "try_statement", "with_statement", "match_statement",
    "elif_clause",     "else_clause",   "except_clause",  "except_group_clause",
    "finally_clause",  "case_clause"};
  if (std::ranges::find(suites, t) == suites.end())
    return FunctionNodeKind::Other;
  return FunctionNodeKind::Suite;
}

template <typename Recurse>
static void collect_decorated_functions(TSNode node, Recurse&& recurse) {
  const TSNode def = ts_node_child_by_field_name(node, "definition", 10);
  if (ts_node_is_null(def)) return;
  const TSNode inherited =
    node_type(def) == "function_definition" ? node : TSNode{};
  recurse(def, inherited);
}

static unsigned decorated_override_row(TSNode decorated) {
  if (ts_node_is_null(decorated)) return std::numeric_limits<unsigned>::max();
  return ts_node_start_point(decorated).row;
}

static void finalize_collected_function(GSGNode& f, TSNode decorated,
                                        const string& qual) {
  if (!ts_node_is_null(decorated)) f.loc = ExprBuilderBase::loc(decorated);
  if (!qual.empty()) f.name = qual + "::" + f.name;
}

static string qualified_child(const string& qual, const string& name) {
  return qual.empty() ? name : qual + "::" + name;
}

void PythonGSGBuilder::collect_functions(TSNode node, const string& source,
                                         const string& qual,
                                         std::vector<GSGNode>& out,
                                         IgnoreScanner& scanner,
                                         TSNode decorated) {
  const FunctionNodeKind kind = function_node_kind(node);
  if (kind == FunctionNodeKind::Decorated) {
    collect_decorated_functions(node, [&](TSNode def, TSNode inherited) {
      collect_functions(def, source, qual, out, scanner, inherited);
    });
    return;
  }
  if (kind == FunctionNodeKind::Function) {
    const bool ignored =
      scanner.is_ignored(node, decorated_override_row(decorated));
    if (ignored && !include_ignored_functions_) return;
    GSGNode f = build_function(node, source);
    finalize_collected_function(f, decorated, qual);
    f.ignored = ignored;
    out.emplace_back(std::move(f));
    return;
  }
  if (kind == FunctionNodeKind::Class) {
    const string name(get_identifier(node, source));
    collect_functions(ts_node_child_by_field_name(node, "body", 4), source,
                      qualified_child(qual, name), out, scanner);
    return;
  }
  if (kind != FunctionNodeKind::Suite) return;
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

static bool is_non_header_statement(string_view ty) {
  static const std::vector<string_view> types = {
    "expression_statement", "assignment",       "augmented_assignment",
    "return_statement",     "import_statement", "import_from_statement",
    "pass_statement",       "raise_statement",  "assert_statement",
    "delete_statement"};
  return std::ranges::find(types, ty) != types.end();
}

template <typename Emit>
static void visit_method_headers(TSNode node, Emit& emit);

template <typename Emit>
static void visit_decorated_header(TSNode node, Emit& emit) {
  const TSNode def = ts_node_child_by_field_name(node, "definition", 10);
  if (ts_node_is_null(def)) return;
  const string dty = node_type(def);
  if (dty == "function_definition") {
    emit(node, def);
    return;
  }
  if (dty == "class_definition") {
    emit(node, def);
    visit_method_headers(ts_node_child_by_field_name(def, "body", 4), emit);
  }
}

template <typename Emit>
static void visit_method_headers(TSNode node, Emit& emit) {
  if (ts_node_is_null(node)) return;
  const string ty = node_type(node);
  if (ty == "decorated_definition") {
    visit_decorated_header(node, emit);
    return;
  }
  if (ty == "function_definition") {
    emit(node, node);
    return;
  }
  if (ty == "class_definition") {
    emit(node, node);
    visit_method_headers(ts_node_child_by_field_name(node, "body", 4), emit);
    return;
  }
  if (is_non_header_statement(ty)) return;
  uint32_t n = ts_node_named_child_count(node);
  for (uint32_t i = 0; i < n; ++i)
    visit_method_headers(ts_node_named_child(node, i), emit);
}

void PythonGSGBuilder::append_method_headers(TSNode body, const string& source,
                                             std::vector<GSGNode>& out) {
  auto emit_header = [&](TSNode stmt, TSNode def) {
    GSGNode header = expr_node(GSGNodeKind::Header, stmt);
    collect_definition_header(definition_source_node(def, stmt), def, source,
                              header);
    if (!header.addl_cost && header.children.empty()) return;
    GSGNode fn = expr_node(GSGNodeKind::Function, def);
    fn.children.emplace_back(std::move(header));
    out.emplace_back(std::move(fn));
  };
  visit_method_headers(body, emit_header);
}

template <typename BuildBlock, typename AppendHeaders>
static void emit_module_definition(TSNode def, bool is_class, GSGNode header,
                                   bool has_header, bool check_script,
                                   BuildBlock&& build_block,
                                   AppendHeaders&& append_headers,
                                   std::vector<GSGNode>& out) {
  if (is_class) {
    GSGNode g = make_expr_node(GSGNodeKind::Class, def);
    if (has_header) g.children.emplace_back(std::move(header));
    const TSNode body = ts_node_child_by_field_name(def, "body", 4);
    if (check_script)
      build_block(body, g.children);
    else
      append_headers(body, g.children);
    out.emplace_back(std::move(g));
    return;
  }
  if (!has_header) return;
  GSGNode fn = make_expr_node(GSGNodeKind::Function, def);
  fn.children.emplace_back(std::move(header));
  out.emplace_back(std::move(fn));
}

template <typename BuildClassBody, typename BuildFunctionBody>
static void emit_body_definition(TSNode def, bool is_class, GSGNode header,
                                 bool has_header,
                                 BuildClassBody&& build_class_body,
                                 BuildFunctionBody&& build_function_body,
                                 std::vector<GSGNode>& out) {
  if (has_header) out.emplace_back(std::move(header));
  GSGNode g =
    make_expr_node(is_class ? GSGNodeKind::Class : GSGNodeKind::Function, def);
  if (is_class)
    build_class_body(ts_node_child_by_field_name(def, "body", 4), g.children);
  else
    build_function_body(def, g.children);
  out.emplace_back(std::move(g));
}

void PythonGSGBuilder::build_definition(TSNode stmt, const string& source,
                                        std::vector<GSGNode>& out) {
  const TSNode def = definition_of(stmt);
  if (ts_node_is_null(def)) return;
  const bool is_class = node_type(def) == "class_definition";
  if (!is_class && node_type(def) != "function_definition") return;
  GSGNode header = expr_node(GSGNodeKind::Header, stmt);
  collect_definition_header(definition_source_node(def, stmt), def, source,
                            header);
  const bool has_header = header.addl_cost || !header.children.empty();
  if (module_mode_) {
    emit_module_definition(
      def, is_class, std::move(header), has_header, module_check_script_,
      [&](TSNode body, std::vector<GSGNode>& children) {
        build_block_children(body, source, children);
      },
      [&](TSNode body, std::vector<GSGNode>& children) {
        append_method_headers(body, source, children);
      },
      out);
    return;
  }
  emit_body_definition(
    def, is_class, std::move(header), has_header,
    [&](TSNode body, std::vector<GSGNode>& children) {
      build_block_children(body, source, children);
    },
    [&](TSNode body, std::vector<GSGNode>& children) {
      build_function_body(body, source, children);
    },
    out);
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

enum class PythonStatementKind : uint8_t {
  Other,
  Loop,
  If,
  Match,
  Try,
  ReturnLike,
  With,
  Expression,
  Definition
};

static PythonStatementKind python_statement_kind(TSNode stmt) {
  const string t = node_type(stmt);
  if (t == "for_statement" || t == "while_statement")
    return PythonStatementKind::Loop;
  if (t == "if_statement") return PythonStatementKind::If;
  if (t == "match_statement") return PythonStatementKind::Match;
  if (t == "try_statement") return PythonStatementKind::Try;
  if (t == "return_statement" || t == "raise_statement" ||
      t == "assert_statement" || t == "delete_statement")
    return PythonStatementKind::ReturnLike;
  if (t == "with_statement") return PythonStatementKind::With;
  if (t == "expression_statement") return PythonStatementKind::Expression;
  if (t == "function_definition" || t == "class_definition" ||
      t == "decorated_definition")
    return PythonStatementKind::Definition;
  return PythonStatementKind::Other;
}

template <typename Handle>
static void visit_block_statements(TSNode block, Handle&& handle) {
  if (ts_node_is_null(block)) return;
  uint32_t n = ts_node_named_child_count(block);
  for (uint32_t i = 0; i < n; ++i) handle(ts_node_named_child(block, i));
}

template <typename PushHeader, typename BuildBody>
static GSGNode build_with_node(TSNode stmt, PushHeader&& push_header,
                               BuildBody&& build_body) {
  GSGNode w = make_expr_node(GSGNodeKind::With, stmt);
  uint32_t m = ts_node_named_child_count(stmt);
  for (uint32_t j = 0; j < m; ++j) {
    TSNode ch = ts_node_named_child(stmt, j);
    if (node_type(ch) == "with_clause") push_header(w, ch);
  }
  build_body(ts_node_child_by_field_name(stmt, "body", 4), w.children);
  return w;
}

void PythonGSGBuilder::build_block_children(TSNode block, const string& source,
                                            std::vector<GSGNode>& out) {
  auto handle = [&](TSNode stmt) {
    switch (python_statement_kind(stmt)) {
      case PythonStatementKind::Loop:
        build_loop(stmt, source, out);
        break;
      case PythonStatementKind::If:
        build_if(stmt, source, out);
        break;
      case PythonStatementKind::Match:
        build_match(stmt, source, out);
        break;
      case PythonStatementKind::Try:
        build_try(stmt, source, out);
        break;
      case PythonStatementKind::ReturnLike:
        push_expr(out, stmt, stmt, source);
        break;
      case PythonStatementKind::With:
        out.emplace_back(build_with_node(
          stmt,
          [&](GSGNode& header_node, TSNode child) {
            push_header(header_node, child, source);
          },
          [&](TSNode body, std::vector<GSGNode>& children) {
            build_block_children(body, source, children);
          }));
        break;
      case PythonStatementKind::Expression:
        build_expression_statement(stmt, source, out);
        break;
      case PythonStatementKind::Definition:
        build_definition(stmt, source, out);
        break;
      case PythonStatementKind::Other:
        break;
    }
  };
  visit_block_statements(block, handle);
}

void PythonGSGBuilder::build_loop(TSNode node, const string& source,
                                  std::vector<GSGNode>& out) {
  GSGNode g = expr_node(
    node_type(node) == "for_statement" ? GSGNodeKind::For : GSGNodeKind::While,
    node);
  for (string_view f : {"condition", "left", "right"})
    push_header(g,
                ts_node_child_by_field_name(node, f.data(),
                                            static_cast<uint32_t>(f.size())),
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
