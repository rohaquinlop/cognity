#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../include/builders/javascript_gsg_builder.h"

using std::string;
using std::string_view;

static inline string t(TSNode n) { return string(ts_node_grammar_type(n)); }

string_view JavaScriptGSGBuilder::name_of(TSNode n, const string& src) {
  TSNode name = ts_node_child_by_field_name(n, "name", 4);
  if (!ts_node_is_null(name)) return slice(src, name);
  int m = ts_node_named_child_count(n);
  for (int i = 0; i < m; ++i) {
    TSNode ch = ts_node_named_child(n, i);
    if (t(ch) == "identifier" || t(ch) == "property_identifier")
      return slice(src, ch);
  }
  return string_view{};
}

static bool js_is_function_decl(const string& ty) {
  return ty == "function_declaration" ||
         ty == "generator_function_declaration" || ty == "method_definition";
}

static bool js_is_function_expr(TSNode n) {
  if (ts_node_is_null(n)) return false;
  string ty = t(n);
  return ty == "arrow_function" || ty == "function_expression" ||
         ty == "generator_function";
}

static bool js_is_class(TSNode n) {
  if (ts_node_is_null(n)) return false;
  string ty = t(n);
  return ty == "class_declaration" || ty == "abstract_class_declaration" ||
         ty == "class";
}

static bool js_is_function_declaration(const string& ty) {
  return ty == "function_declaration" || ty == "generator_function_declaration";
}

static bool js_is_declaration_statement(const string& ty) {
  return ty == "variable_declaration" || ty == "lexical_declaration" ||
         ty == "function_declaration" ||
         ty == "generator_function_declaration" || ty == "class_declaration" ||
         ty == "abstract_class_declaration" || ty == "interface_declaration" ||
         ty == "type_alias_declaration" || ty == "enum_declaration" ||
         ty == "ambient_declaration" || ty == "function_signature" ||
         ty == "import_alias" || ty == "internal_module" || ty == "module";
}

static bool js_is_named_function_value(TSNode n) {
  TSNode cur = n;
  while (true) {
    TSNode parent = ts_node_parent(cur);
    if (ts_node_is_null(parent)) return false;
    string ty = t(parent);
    if (ty == "parenthesized_expression" || ty == "pair" || ty == "object") {
      cur = parent;
      continue;
    }
    return ty == "variable_declarator" || ty == "assignment_expression" ||
           ty == "field_definition" || ty == "public_field_definition" ||
           ty == "export_statement";
  }
}

GSGNode JavaScriptGSGBuilder::build_function_expr(TSNode n, const string& src) {
  GSGNode fn;
  fn.kind = GSGNodeKind::Function;
  fn.loc = loc(n);
  const bool saved = flatten_nested_functions_;
  flatten_nested_functions_ = false;
  TSNode body = ts_node_child_by_field_name(n, "body", 4);
  if (!ts_node_is_null(body) && t(body) == "statement_block")
    build_block_children(body, src, fn.children);
  else
    push_expr(fn.children, n, body, src);
  flatten_nested_functions_ = saved;
  return fn;
}

bool JavaScriptGSGBuilder::is_declarative_function(TSNode n) const {
  if (ts_node_is_null(n) || !js_is_function_declaration(t(n))) return false;
  TSNode body = ts_node_child_by_field_name(n, "body", 4);
  if (ts_node_is_null(body) || t(body) != "statement_block") return false;
  uint32_t m = ts_node_named_child_count(body);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode s = ts_node_named_child(body, i);
    string ty = t(s);
    if (ty == "comment" || ty == "empty_statement") continue;
    if (js_is_declaration_statement(ty)) continue;
    return false;
  }
  return true;
}

void JavaScriptGSGBuilder::collect_defaults(TSNode params, const string& src,
                                            GSGNode& into) {
  uint32_t m = ts_node_is_null(params) ? 0 : ts_node_named_child_count(params);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode p = ts_node_named_child(params, i);
    string pt = t(p);
    if (pt == "assignment_pattern")
      collect_expr(ts_node_child_by_field_name(p, "right", 5), src, into);
    else if (pt == "required_parameter" || pt == "optional_parameter") {
      uint32_t pn = ts_node_named_child_count(p);
      for (uint32_t j = 0; j < pn; ++j) {
        TSNode ch = ts_node_named_child(p, j);
        if (t(ch) == "decorator") collect_expr(ch, src, into);
      }
      collect_expr(ts_node_child_by_field_name(p, "value", 5), src, into);
    }
  }
}

void JavaScriptGSGBuilder::collect_decorators(TSNode n, const string& src,
                                              GSGNode& into) {
  if (ts_node_is_null(n)) return;
  uint32_t m = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode ch = ts_node_named_child(n, i);
    if (t(ch) == "decorator") collect_expr(ch, src, into);
  }
}

void JavaScriptGSGBuilder::collect_function_header(
  TSNode n, const string& src, const std::vector<TSNode>& decorators,
  GSGNode& into) {
  into.loc = loc(n);
  for (TSNode d : decorators)
    if (!ts_node_is_null(d)) collect_expr(d, src, into);
  collect_decorators(n, src, into);
  collect_defaults(ts_node_child_by_field_name(n, "parameters", 10), src, into);
}

void JavaScriptGSGBuilder::emit_function_header(std::vector<GSGNode>& out,
                                                GSGNode header,
                                                TSNode loc_node) {
  if (!header.addl_cost && header.children.empty()) return;
  GSGNode fn;
  fn.kind = GSGNodeKind::Function;
  fn.loc = loc(loc_node);
  fn.children.emplace_back(std::move(header));
  out.emplace_back(std::move(fn));
}

std::vector<GSGNode> JavaScriptGSGBuilder::build_functions(
  TSNode root, const string& src, bool include_ignored) {
  std::vector<GSGNode> funcs;
  IgnoreScanner scanner(root, src, comment_types());
  scanner_ = &scanner;
  include_ignored_functions_ = include_ignored;
  collect_children(root, src, "", funcs);
  include_ignored_functions_ = false;
  scanner_ = nullptr;
  ignore_hits_ = scanner.hits();
  return funcs;
}

GSGNode JavaScriptGSGBuilder::build_module(TSNode root, const string& src,
                                           bool check_script) {
  module_mode_ = true;
  module_check_script_ = check_script;
  GSGNode module;
  module.kind = GSGNodeKind::Module;
  module.loc = loc(root);
  build_block_children(root, src, module.children);
  module_mode_ = false;
  return module;
}

static TSNode js_field(TSNode n, string_view f) {
  return ts_node_child_by_field_name(n, f.data(),
                                     static_cast<uint32_t>(f.size()));
}

static string js_qualify(const string& qual, string_view name) {
  if (qual.empty()) return string(name);
  return qual + "::" + string(name);
}

static string js_dotted(string_view s) {
  string out;
  for (char c : s) {
    if (c == '.')
      out += "::";
    else if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
      out += c;
  }
  return out;
}

static string_view js_text(const string& src, TSNode n) {
  if (ts_node_is_null(n)) return {};
  const uint32_t a = ts_node_start_byte(n);
  return string_view(src).substr(a, ts_node_end_byte(n) - a);
}

static constexpr std::array<string_view, 3> kJsUnitChildren = {
  "statement_block", "else_clause", "switch_body"};

static constexpr std::array<string_view, 9> kJsUnitBody = {
  "catch_clause",      "finally_clause",  "for_statement",
  "for_in_statement",  "while_statement", "do_statement",
  "labeled_statement", "with_statement",  "switch_statement"};

static bool js_is_member_chain(TSNode n) {
  while (!ts_node_is_null(n) && t(n) == "member_expression")
    n = js_field(n, "object");
  return !ts_node_is_null(n) && (t(n) == "identifier" || t(n) == "this");
}

namespace {

struct JsBuildApi {
  JavaScriptGSGBuilder* self;
  bool* flatten;
  bool module_mode;
  bool module_check_script;
  GSGNode (*build_function_fn)(JavaScriptGSGBuilder*, TSNode, const string&);
  GSGNode (*build_function_expr_fn)(JavaScriptGSGBuilder*, TSNode,
                                    const string&);
  void (*collect_function_header_fn)(JavaScriptGSGBuilder*, TSNode,
                                     const string&, const std::vector<TSNode>&,
                                     GSGNode&);
  void (*collect_decorators_fn)(JavaScriptGSGBuilder*, TSNode, const string&,
                                GSGNode&);
  void (*emit_function_header_fn)(JavaScriptGSGBuilder*, std::vector<GSGNode>&,
                                  GSGNode, TSNode);
  std::string_view (*name_of_fn)(TSNode, const string&);
  void (*collect_expr_fn)(JavaScriptGSGBuilder*, TSNode, const string&,
                          GSGNode&);
  void (*push_expr_fn)(JavaScriptGSGBuilder*, std::vector<GSGNode>&, TSNode,
                       TSNode, const string&);
  TSNode (*unwrap_parens_fn)(JavaScriptGSGBuilder*, TSNode);
  void (*build_block_children_fn)(JavaScriptGSGBuilder*, TSNode, const string&,
                                  std::vector<GSGNode>&);
  void (*build_statement_fn)(JavaScriptGSGBuilder*, TSNode, const string&,
                             std::vector<GSGNode>&);

  [[nodiscard]] GSGNode build_function_node(TSNode n, const string& src) const {
    return build_function_fn(self, n, src);
  }
  [[nodiscard]] GSGNode build_function_expr_node(TSNode n,
                                                 const string& src) const {
    return build_function_expr_fn(self, n, src);
  }
  void collect_function_header(TSNode n, const string& src,
                               const std::vector<TSNode>& decorators,
                               GSGNode& into) const {
    collect_function_header_fn(self, n, src, decorators, into);
  }
  void collect_decorators(TSNode n, const string& src, GSGNode& into) const {
    collect_decorators_fn(self, n, src, into);
  }
  void emit_function_header(std::vector<GSGNode>& out, GSGNode header,
                            TSNode loc_node) const {
    emit_function_header_fn(self, out, std::move(header), loc_node);
  }
  [[nodiscard]] std::string_view name_of(TSNode n, const string& src) const {
    return name_of_fn(n, src);
  }
  void collect_expr(TSNode n, const string& src, GSGNode& into) const {
    collect_expr_fn(self, n, src, into);
  }
  void push_expr(std::vector<GSGNode>& out, TSNode loc_node, TSNode expr,
                 const string& src) const {
    push_expr_fn(self, out, loc_node, expr, src);
  }
  [[nodiscard]] TSNode unwrap_parens(TSNode n) const {
    return unwrap_parens_fn(self, n);
  }
  void build_block_children(TSNode n, const string& src,
                            std::vector<GSGNode>& out) const {
    build_block_children_fn(self, n, src, out);
  }
  void build_statement(TSNode s, const string& src,
                       std::vector<GSGNode>& out) const {
    build_statement_fn(self, s, src, out);
  }
};

struct JsCollectApi {
  JavaScriptGSGBuilder* self;
  IgnoreScanner* scanner;
  bool include_ignored;
  GSGNode (*build_function_fn)(JavaScriptGSGBuilder*, TSNode, const string&);
  GSGNode (*build_function_expr_fn)(JavaScriptGSGBuilder*, TSNode,
                                    const string&);
  TSNode (*unwrap_parens_fn)(JavaScriptGSGBuilder*, TSNode);

  [[nodiscard]] GSGNode build_function_node(TSNode n, const string& src) const {
    return build_function_fn(self, n, src);
  }
  [[nodiscard]] GSGNode build_function_expr_node(TSNode n,
                                                 const string& src) const {
    return build_function_expr_fn(self, n, src);
  }
  [[nodiscard]] TSNode unwrap_parens(TSNode n) const {
    return unwrap_parens_fn(self, n);
  }
};

void collect_children_impl(const JsCollectApi& api, TSNode n, const string& src,
                           const string& qual, std::vector<GSGNode>& funcs);
void collect_units_impl(const JsCollectApi& api, TSNode n, const string& src,
                        const string& qual, std::vector<GSGNode>& funcs,
                        unsigned decorator_row);
void collect_value_impl(const JsCollectApi& api, TSNode v, const string& src,
                        const string& name, std::vector<GSGNode>& funcs,
                        unsigned start_row_override);
void collect_container_impl(const JsCollectApi& api, TSNode n,
                            const string& src, const string& qual,
                            std::vector<GSGNode>& funcs);

unsigned min_child_decorator_row(TSNode n) {
  unsigned row = std::numeric_limits<unsigned>::max();
  uint32_t cn = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < cn; ++i) {
    TSNode ch = ts_node_named_child(n, i);
    if (t(ch) == "decorator") row = std::min(row, ts_node_start_point(ch).row);
  }
  return row;
}

void collect_variable_declarator(const JsCollectApi& api, TSNode decl,
                                 const string& src, const string& qual,
                                 std::vector<GSGNode>& funcs,
                                 unsigned declaration_row,
                                 unsigned decorator_row) {
  TSNode name = js_field(decl, "name");
  if (ts_node_is_null(name) || t(name) != "identifier") return;
  const unsigned value_row =
    std::min({declaration_row, ts_node_start_point(decl).row, decorator_row});
  collect_value_impl(api, js_field(decl, "value"), src,
                     js_qualify(qual, ExprBuilderBase::slice(src, name)), funcs,
                     value_row);
}

bool collect_unit_function(const JsCollectApi& api, TSNode n, const string& src,
                           const string& qual, std::vector<GSGNode>& funcs,
                           unsigned decorator_row, const string& ty) {
  if (!js_is_function_declaration(ty)) return false;
  const bool ignored =
    api.scanner != nullptr && api.scanner->is_ignored(n, decorator_row);
  if (ignored && !api.include_ignored) return true;
  GSGNode fn = api.build_function_node(n, src);
  fn.name = js_qualify(qual, fn.name.empty() ? "default" : fn.name);
  fn.ignored = ignored;
  funcs.emplace_back(std::move(fn));
  return true;
}

bool collect_unit_class(const JsCollectApi& api, TSNode n, const string& src,
                        const string& qual, std::vector<GSGNode>& funcs,
                        const string& ty) {
  if (ty != "class_declaration" && ty != "abstract_class_declaration")
    return false;
  string_view name = js_text(src, js_field(n, "name"));
  collect_container_impl(
    api, n, src, js_qualify(qual, name.empty() ? "default" : name), funcs);
  return true;
}

void collect_unit_export(const JsCollectApi& api, TSNode n, const string& src,
                         const string& qual, std::vector<GSGNode>& funcs) {
  unsigned export_decorator = min_child_decorator_row(n);
  const unsigned export_row = ts_node_start_point(n).row;
  const unsigned value_row = std::min(export_row, export_decorator);
  collect_units_impl(api, js_field(n, "declaration"), src, qual, funcs,
                     export_decorator);
  collect_value_impl(api, js_field(n, "value"), src,
                     js_qualify(qual, "default"), funcs, value_row);
}

bool collect_unit_variable(const JsCollectApi& api, TSNode n, const string& src,
                           const string& qual, std::vector<GSGNode>& funcs,
                           unsigned decorator_row, const string& ty) {
  if (ty != "lexical_declaration" && ty != "variable_declaration") return false;
  const unsigned declaration_row = ts_node_start_point(n).row;
  uint32_t m = ts_node_named_child_count(n);
  for (uint32_t j = 0; j < m; ++j) {
    TSNode decl = ts_node_named_child(n, j);
    if (t(decl) != "variable_declarator") continue;
    collect_variable_declarator(api, decl, src, qual, funcs, declaration_row,
                                decorator_row);
  }
  return true;
}

bool collect_unit_module(const JsCollectApi& api, TSNode n, const string& src,
                         const string& qual, std::vector<GSGNode>& funcs,
                         const string& ty) {
  if (ty != "internal_module" && ty != "module") return false;
  TSNode name = js_field(n, "name");
  if (ts_node_is_null(name) || t(name) == "string") return true;
  collect_children_impl(
    api, js_field(n, "body"), src,
    js_qualify(qual, js_dotted(ExprBuilderBase::slice(src, name))), funcs);
  return true;
}

bool collect_unit_expression(const JsCollectApi& api, TSNode n,
                             const string& src, const string& qual,
                             std::vector<GSGNode>& funcs,
                             unsigned decorator_row, const string& ty) {
  if (ty != "expression_statement") return false;
  TSNode e = api.unwrap_parens(ts_node_named_child(n, 0));
  if (ts_node_is_null(e)) return true;
  if (t(e) == "internal_module") {
    collect_units_impl(api, e, src, qual, funcs,
                       std::numeric_limits<unsigned>::max());
    return true;
  }
  if (t(e) != "assignment_expression") return true;
  TSNode left = js_field(e, "left");
  if (!js_is_member_chain(left)) return true;
  const unsigned expr_row = ts_node_start_point(e).row;
  const unsigned value_row = std::min(expr_row, decorator_row);
  collect_value_impl(
    api, js_field(e, "right"), src,
    js_qualify(qual, js_dotted(ExprBuilderBase::slice(src, left))), funcs,
    value_row);
  return true;
}

bool collect_unit_control(const JsCollectApi& api, TSNode n, const string& src,
                          const string& qual, std::vector<GSGNode>& funcs,
                          const string& ty) {
  const unsigned max_row = std::numeric_limits<unsigned>::max();
  if (std::ranges::find(kJsUnitChildren, ty) != kJsUnitChildren.end()) {
    collect_children_impl(api, n, src, qual, funcs);
    return true;
  }
  if (std::ranges::find(kJsUnitBody, ty) != kJsUnitBody.end()) {
    collect_units_impl(api, js_field(n, "body"), src, qual, funcs, max_row);
    return true;
  }
  if (ty == "if_statement") {
    collect_units_impl(api, js_field(n, "consequence"), src, qual, funcs,
                       max_row);
    collect_units_impl(api, js_field(n, "alternative"), src, qual, funcs,
                       max_row);
    return true;
  }
  if (ty == "try_statement") {
    collect_units_impl(api, js_field(n, "body"), src, qual, funcs, max_row);
    collect_units_impl(api, js_field(n, "handler"), src, qual, funcs, max_row);
    collect_units_impl(api, js_field(n, "finalizer"), src, qual, funcs,
                       max_row);
    return true;
  }
  if (ty == "switch_case" || ty == "switch_default") {
    TSNode value = js_field(n, "value");
    uint32_t m = ts_node_named_child_count(n);
    for (uint32_t j = 0; j < m; ++j) {
      TSNode ch = ts_node_named_child(n, j);
      if (!ts_node_eq(ch, value))
        collect_units_impl(api, ch, src, qual, funcs, max_row);
    }
    return true;
  }
  return false;
}

void collect_units_impl(const JsCollectApi& api, TSNode n, const string& src,
                        const string& qual, std::vector<GSGNode>& funcs,
                        unsigned decorator_row) {
  if (ts_node_is_null(n)) return;
  string ty = t(n);
  if (collect_unit_function(api, n, src, qual, funcs, decorator_row, ty))
    return;
  if (collect_unit_class(api, n, src, qual, funcs, ty)) return;
  if (ty == "export_statement") {
    collect_unit_export(api, n, src, qual, funcs);
    return;
  }
  if (collect_unit_variable(api, n, src, qual, funcs, decorator_row, ty))
    return;
  if (collect_unit_module(api, n, src, qual, funcs, ty)) return;
  if (collect_unit_expression(api, n, src, qual, funcs, decorator_row, ty))
    return;
  collect_unit_control(api, n, src, qual, funcs, ty);
}

void collect_children_impl(const JsCollectApi& api, TSNode n, const string& src,
                           const string& qual, std::vector<GSGNode>& funcs) {
  if (ts_node_is_null(n)) return;
  uint32_t m = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i)
    collect_units_impl(api, ts_node_named_child(n, i), src, qual, funcs,
                       std::numeric_limits<unsigned>::max());
}

void collect_value_impl(const JsCollectApi& api, TSNode v, const string& src,
                        const string& name, std::vector<GSGNode>& funcs,
                        unsigned start_row_override) {
  v = api.unwrap_parens(v);
  if (ts_node_is_null(v)) return;
  if (js_is_function_expr(v)) {
    const bool ignored =
      api.scanner != nullptr && api.scanner->is_ignored(v, start_row_override);
    if (ignored && !api.include_ignored) return;
    GSGNode fn = api.build_function_expr_node(v, src);
    fn.name = name;
    fn.ignored = ignored;
    funcs.emplace_back(std::move(fn));
  } else if (t(v) == "class" || t(v) == "object") {
    collect_container_impl(api, v, src, name, funcs);
  }
}

unsigned field_decorator_row(TSNode mem, unsigned pending) {
  unsigned dec = pending;
  uint32_t fn = ts_node_named_child_count(mem);
  for (uint32_t j = 0; j < fn; ++j) {
    TSNode ch = ts_node_named_child(mem, j);
    if (t(ch) == "decorator") dec = std::min(dec, ts_node_start_point(ch).row);
  }
  return dec;
}

void collect_container_method(const JsCollectApi& api, TSNode mem,
                              const string& src, const string& qual,
                              std::vector<GSGNode>& funcs,
                              unsigned& pending_decorator) {
  if (ts_node_is_null(js_field(mem, "body"))) {
    pending_decorator = std::numeric_limits<unsigned>::max();
    return;
  }
  const bool ignored =
    api.scanner != nullptr && api.scanner->is_ignored(mem, pending_decorator);
  pending_decorator = std::numeric_limits<unsigned>::max();
  if (ignored && !api.include_ignored) return;
  GSGNode fn = api.build_function_node(mem, src);
  fn.name = js_qualify(qual, js_text(src, js_field(mem, "name")));
  fn.ignored = ignored;
  funcs.emplace_back(std::move(fn));
}

void collect_container_field(const JsCollectApi& api, TSNode mem,
                             const string& src, const string& qual,
                             std::vector<GSGNode>& funcs,
                             unsigned& pending_decorator,
                             string_view name_field) {
  unsigned dec = field_decorator_row(mem, pending_decorator);
  const unsigned field_row = ts_node_start_point(mem).row;
  pending_decorator = std::numeric_limits<unsigned>::max();
  collect_value_impl(api, js_field(mem, "value"), src,
                     js_qualify(qual, js_text(src, js_field(mem, name_field))),
                     funcs, std::min(field_row, dec));
}

void collect_container_pair(const JsCollectApi& api, TSNode mem,
                            const string& src, const string& qual,
                            std::vector<GSGNode>& funcs,
                            unsigned& pending_decorator) {
  const unsigned pair_row = ts_node_start_point(mem).row;
  pending_decorator = std::numeric_limits<unsigned>::max();
  collect_value_impl(api, js_field(mem, "value"), src,
                     js_qualify(qual, js_text(src, js_field(mem, "key"))),
                     funcs, pair_row);
}

void collect_container_member(const JsCollectApi& api, TSNode mem,
                              const string& src, const string& qual,
                              std::vector<GSGNode>& funcs,
                              unsigned& pending_decorator) {
  string ty = t(mem);
  if (ty == "decorator") {
    pending_decorator =
      std::min(pending_decorator, ts_node_start_point(mem).row);
    return;
  }
  if (ty == "comment") return;
  if (ty == "method_definition") {
    collect_container_method(api, mem, src, qual, funcs, pending_decorator);
    return;
  }
  if (ty == "field_definition") {
    collect_container_field(api, mem, src, qual, funcs, pending_decorator,
                            "property");
    return;
  }
  if (ty == "public_field_definition") {
    collect_container_field(api, mem, src, qual, funcs, pending_decorator,
                            "name");
    return;
  }
  if (ty == "pair") {
    collect_container_pair(api, mem, src, qual, funcs, pending_decorator);
    return;
  }
  pending_decorator = std::numeric_limits<unsigned>::max();
}

void collect_container_impl(const JsCollectApi& api, TSNode n,
                            const string& src, const string& qual,
                            std::vector<GSGNode>& funcs) {
  TSNode body = t(n) == "object" ? n : js_field(n, "body");
  if (ts_node_is_null(body)) return;
  uint32_t m = ts_node_named_child_count(body);
  unsigned pending_decorator = std::numeric_limits<unsigned>::max();
  for (uint32_t i = 0; i < m; ++i)
    collect_container_member(api, ts_node_named_child(body, i), src, qual,
                             funcs, pending_decorator);
}

void append_function_body(const JsBuildApi& api, GSGNode fn,
                          std::vector<GSGNode>& out) {
  if (*api.flatten) {
    for (auto& ch : fn.children) out.emplace_back(std::move(ch));
  } else {
    out.emplace_back(std::move(fn));
  }
}

void append_header_node(const JsBuildApi& api, TSNode n, const string& src,
                        GSGNode& into) {
  GSGNode header;
  header.kind = GSGNodeKind::Header;
  api.collect_function_header(n, src, {}, header);
  if (header.addl_cost || !header.children.empty())
    into.children.emplace_back(std::move(header));
}

void collect_class_header(const JsBuildApi& api, TSNode n, const string& src,
                          GSGNode& cls) {
  GSGNode header;
  header.kind = GSGNodeKind::Header;
  header.loc = ExprBuilderBase::loc(n);
  api.collect_decorators(n, src, header);
  uint32_t cn = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < cn; ++i) {
    TSNode ch = ts_node_named_child(n, i);
    if (t(ch) == "class_heritage") api.collect_expr(ch, src, header);
  }
  if (header.addl_cost || !header.children.empty())
    cls.children.emplace_back(std::move(header));
}

void build_class_method_member(const JsBuildApi& api, TSNode mem,
                               const string& src, std::vector<TSNode>& pending,
                               GSGNode& cls, bool module_mode) {
  GSGNode mh;
  mh.kind = GSGNodeKind::Header;
  mh.loc = ExprBuilderBase::loc(mem);
  api.collect_function_header(mem, src, pending, mh);
  pending.clear();
  api.emit_function_header(cls.children, std::move(mh), mem);
  if (module_mode) return;
  TSNode mbody = js_field(mem, "body");
  if (ts_node_is_null(mbody)) return;
  GSGNode fn = api.build_function_node(mem, src);
  append_function_body(api, std::move(fn), cls.children);
}

void collect_module_class_field_header(const JsBuildApi& api, TSNode mem,
                                       TSNode value, const string& src,
                                       std::vector<TSNode>& pending,
                                       GSGNode& cls) {
  TSNode unwrapped = api.unwrap_parens(value);
  if (!ts_node_is_null(unwrapped) && js_is_function_expr(unwrapped)) {
    GSGNode mh;
    mh.kind = GSGNodeKind::Header;
    mh.loc = ExprBuilderBase::loc(unwrapped);
    api.collect_function_header(unwrapped, src, pending, mh);
    pending.clear();
    api.emit_function_header(cls.children, std::move(mh), mem);
  } else {
    pending.clear();
  }
}

void append_class_field_expr(const JsBuildApi& api, TSNode mem, TSNode value,
                             const string& src, std::vector<TSNode>& pending,
                             GSGNode& cls) {
  GSGNode field;
  field.kind = GSGNodeKind::Expr;
  field.loc = ExprBuilderBase::loc(mem);
  for (TSNode d : pending) api.collect_expr(d, src, field);
  pending.clear();
  uint32_t fn = ts_node_named_child_count(mem);
  for (uint32_t j = 0; j < fn; ++j) {
    TSNode ch = ts_node_named_child(mem, j);
    if (t(ch) == "decorator") api.collect_expr(ch, src, field);
  }
  api.collect_expr(value, src, field);
  if (field.addl_cost || !field.children.empty())
    cls.children.emplace_back(std::move(field));
}

void build_class_field_member(const JsBuildApi& api, TSNode mem,
                              const string& src, std::vector<TSNode>& pending,
                              GSGNode& cls, bool module_mode,
                              bool check_script) {
  TSNode value = js_field(mem, "value");
  if (module_mode && !check_script) {
    collect_module_class_field_header(api, mem, value, src, pending, cls);
    return;
  }
  append_class_field_expr(api, mem, value, src, pending, cls);
}

void build_class_static_block_member(const JsBuildApi& api, TSNode mem,
                                     const string& src,
                                     std::vector<TSNode>& pending, GSGNode& cls,
                                     bool module_mode, bool check_script) {
  if (module_mode && !check_script) {
    pending.clear();
    return;
  }
  pending.clear();
  TSNode inner = js_field(mem, "body");
  if (ts_node_is_null(inner) && ts_node_named_child_count(mem) > 0)
    inner = ts_node_named_child(mem, 0);
  api.build_block_children(inner, src, cls.children);
}

void build_class_other_member(const JsBuildApi& api, TSNode mem,
                              const string& src, std::vector<TSNode>& pending,
                              GSGNode& cls, bool module_mode,
                              bool check_script) {
  if (module_mode && !check_script) {
    pending.clear();
    return;
  }
  pending.clear();
  api.build_statement(mem, src, cls.children);
}

void build_class_member(const JsBuildApi& api, TSNode mem, const string& src,
                        std::vector<TSNode>& pending, GSGNode& cls,
                        bool module_mode, bool check_script) {
  string ty = t(mem);
  if (ty == "decorator") {
    pending.push_back(mem);
    return;
  }
  if (ty == "comment") return;
  if (ty == "method_definition" || ty == "method_signature" ||
      ty == "abstract_method_signature") {
    build_class_method_member(api, mem, src, pending, cls, module_mode);
    return;
  }
  if (ty == "field_definition" || ty == "public_field_definition") {
    build_class_field_member(api, mem, src, pending, cls, module_mode,
                             check_script);
    return;
  }
  if (ty == "class_static_block") {
    build_class_static_block_member(api, mem, src, pending, cls, module_mode,
                                    check_script);
    return;
  }
  build_class_other_member(api, mem, src, pending, cls, module_mode,
                           check_script);
}

GSGNode build_class_node_impl(const JsBuildApi& api, TSNode n,
                              const string& src, bool module_mode,
                              bool check_script) {
  GSGNode cls;
  cls.kind = GSGNodeKind::Class;
  cls.loc = ExprBuilderBase::loc(n);
  cls.name = string(api.name_of(n, src));
  collect_class_header(api, n, src, cls);
  TSNode body = js_field(n, "body");
  uint32_t m = ts_node_is_null(body) ? 0 : ts_node_named_child_count(body);
  std::vector<TSNode> pending;
  for (uint32_t i = 0; i < m; ++i)
    build_class_member(api, ts_node_named_child(body, i), src, pending, cls,
                       module_mode, check_script);
  return cls;
}

void collect_export_decorators(TSNode n, std::vector<TSNode>& decorators) {
  uint32_t cn = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < cn; ++i) {
    TSNode ch = ts_node_named_child(n, i);
    if (t(ch) == "decorator") decorators.push_back(ch);
  }
}

void prepend_export_decorators(const JsBuildApi& api, TSNode decl,
                               const string& src,
                               const std::vector<TSNode>& decorators,
                               GSGNode& cls) {
  GSGNode extra;
  extra.kind = GSGNodeKind::Header;
  extra.loc = ExprBuilderBase::loc(decl);
  for (TSNode d : decorators) api.collect_expr(d, src, extra);
  if (extra.addl_cost || !extra.children.empty())
    cls.children.insert(cls.children.begin(), std::move(extra));
}

void handle_export_declaration(const JsBuildApi& api, TSNode decl,
                               const string& src,
                               const std::vector<TSNode>& decorators,
                               std::vector<GSGNode>& out) {
  string dty = t(decl);
  if (dty == "function_declaration" ||
      dty == "generator_function_declaration") {
    GSGNode h;
    h.kind = GSGNodeKind::Header;
    api.collect_function_header(decl, src, decorators, h);
    api.emit_function_header(out, std::move(h), decl);
    return;
  }
  if (js_is_class(decl)) {
    GSGNode cls = build_class_node_impl(api, decl, src, api.module_mode,
                                        api.module_check_script);
    if (!decorators.empty())
      prepend_export_decorators(api, decl, src, decorators, cls);
    out.emplace_back(std::move(cls));
    return;
  }
  api.build_statement(decl, src, out);
}

bool handle_module_export_impl(const JsBuildApi& api, TSNode n,
                               const string& src, std::vector<GSGNode>& out) {
  std::vector<TSNode> decorators;
  collect_export_decorators(n, decorators);
  TSNode decl = js_field(n, "declaration");
  if (!ts_node_is_null(decl))
    handle_export_declaration(api, decl, src, decorators, out);
  TSNode value = js_field(n, "value");
  if (!ts_node_is_null(value)) api.push_expr(out, value, value, src);
  return true;
}

bool collect_function_expr_like(const JsBuildApi& api, TSNode n,
                                const string& src, GSGNode& into) {
  if (!js_is_function_expr(n)) return false;
  append_header_node(api, n, src, into);
  if (!api.module_mode || !js_is_named_function_value(n)) {
    GSGNode fn = api.build_function_expr_node(n, src);
    append_function_body(api, std::move(fn), into.children);
  }
  return true;
}

bool collect_class_like(const JsBuildApi& api, TSNode n, const string& src,
                        GSGNode& into) {
  if (!js_is_class(n)) return false;
  into.children.emplace_back(build_class_node_impl(api, n, src, api.module_mode,
                                                   api.module_check_script));
  return true;
}

bool collect_decl_like(const JsBuildApi& api, TSNode n, const string& src,
                       GSGNode& into) {
  if (!js_is_function_decl(t(n))) return false;
  append_header_node(api, n, src, into);
  if (!api.module_mode) {
    GSGNode fn = api.build_function_node(n, src);
    append_function_body(api, std::move(fn), into.children);
  }
  return true;
}

bool collect_function_like_impl(const JsBuildApi& api, TSNode n,
                                const string& src, GSGNode& into) {
  if (collect_function_expr_like(api, n, src, into)) return true;
  if (collect_class_like(api, n, src, into)) return true;
  return collect_decl_like(api, n, src, into);
}

bool build_module_known_statement(const JsBuildApi& api, TSNode s,
                                  const string& src, std::vector<GSGNode>& out,
                                  const string& ty) {
  if (!api.module_mode) return false;
  if (ty == "function_declaration" || ty == "generator_function_declaration") {
    GSGNode header;
    header.kind = GSGNodeKind::Header;
    api.collect_function_header(s, src, {}, header);
    api.emit_function_header(out, std::move(header), s);
    return true;
  }
  if (js_is_class(s)) {
    out.emplace_back(
      build_class_node_impl(api, s, src, true, api.module_check_script));
    return true;
  }
  if (ty == "export_statement")
    return handle_module_export_impl(api, s, src, out);
  if (ty == "internal_module" || ty == "module") {
    TSNode body = js_field(s, "body");
    if (!ts_node_is_null(body)) api.build_block_children(body, src, out);
    return true;
  }
  return false;
}

bool build_function_declaration_statement(const JsBuildApi& api, TSNode s,
                                          const string& src,
                                          std::vector<GSGNode>& out,
                                          const string& ty) {
  if (!js_is_function_decl(ty)) return false;
  GSGNode header;
  header.kind = GSGNodeKind::Header;
  api.collect_function_header(s, src, {}, header);
  api.emit_function_header(out, std::move(header), s);
  if (!api.module_mode) {
    GSGNode fn = api.build_function_node(s, src);
    append_function_body(api, std::move(fn), out);
  }
  return true;
}

bool build_return_statement(const JsBuildApi& api, TSNode s, const string& src,
                            std::vector<GSGNode>& out, const string& ty) {
  if (ty != "return_statement") return false;
  TSNode arg = js_field(s, "argument");
  if (ts_node_is_null(arg) && ts_node_named_child_count(s) > 0)
    arg = ts_node_named_child(s, 0);
  if (!ts_node_is_null(arg)) api.push_expr(out, s, arg, src);
  return true;
}

bool build_throw_statement(const JsBuildApi& api, TSNode s, const string& src,
                           std::vector<GSGNode>& out, const string& ty) {
  if (ty != "throw_statement") return false;
  TSNode arg = js_field(s, "argument");
  if (!ts_node_is_null(arg)) api.push_expr(out, s, arg, src);
  return true;
}

bool build_known_statement_impl(const JsBuildApi& api, TSNode s,
                                const string& src, std::vector<GSGNode>& out) {
  string ty = t(s);
  if (build_module_known_statement(api, s, src, out, ty)) return true;
  if (build_function_declaration_statement(api, s, src, out, ty)) return true;
  if (build_return_statement(api, s, src, out, ty)) return true;
  return build_throw_statement(api, s, src, out, ty);
}

}  // namespace

GSGNode JavaScriptGSGBuilder::build_class_node(TSNode n, const string& src,
                                               bool module_mode,
                                               bool check_script) {
  JsBuildApi api{
    .self = this,
    .flatten = &flatten_nested_functions_,
    .module_mode = module_mode_,
    .module_check_script = module_check_script_,
    .build_function_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source) {
        return self->build_function(node, source);
      },
    .build_function_expr_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source) {
        return self->build_function_expr(node, source);
      },
    .collect_function_header_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source,
         const std::vector<TSNode>& decorators, GSGNode& into) {
        self->collect_function_header(node, source, decorators, into);
      },
    .collect_decorators_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source,
         GSGNode& into) { self->collect_decorators(node, source, into); },
    .emit_function_header_fn =
      [](JavaScriptGSGBuilder* self, std::vector<GSGNode>& out, GSGNode header,
         TSNode loc_node) {
        self->emit_function_header(out, std::move(header), loc_node);
      },
    .name_of_fn = &JavaScriptGSGBuilder::name_of,
    .collect_expr_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source,
         GSGNode& into) { self->collect_expr(node, source, into); },
    .push_expr_fn =
      [](JavaScriptGSGBuilder* self, std::vector<GSGNode>& out, TSNode loc_node,
         TSNode expr, const string& source) {
        self->push_expr(out, loc_node, expr, source);
      },
    .unwrap_parens_fn = [](JavaScriptGSGBuilder* self,
                           TSNode node) { return self->unwrap_parens(node); },
    .build_block_children_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source,
         std::vector<GSGNode>& out) {
        self->build_block_children(node, source, out);
      },
    .build_statement_fn =
      [](JavaScriptGSGBuilder* self, TSNode stmt, const string& source,
         std::vector<GSGNode>& out) {
        self->build_statement(stmt, source, out);
      }};
  return build_class_node_impl(api, n, src, module_mode, check_script);
}

bool JavaScriptGSGBuilder::handle_module_export(TSNode n, const string& src,
                                                std::vector<GSGNode>& out) {
  JsBuildApi api{
    .self = this,
    .flatten = &flatten_nested_functions_,
    .module_mode = module_mode_,
    .module_check_script = module_check_script_,
    .build_function_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source) {
        return self->build_function(node, source);
      },
    .build_function_expr_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source) {
        return self->build_function_expr(node, source);
      },
    .collect_function_header_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source,
         const std::vector<TSNode>& decorators, GSGNode& into) {
        self->collect_function_header(node, source, decorators, into);
      },
    .collect_decorators_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source,
         GSGNode& into) { self->collect_decorators(node, source, into); },
    .emit_function_header_fn =
      [](JavaScriptGSGBuilder* self, std::vector<GSGNode>& result,
         GSGNode header, TSNode loc_node) {
        self->emit_function_header(result, std::move(header), loc_node);
      },
    .name_of_fn = &JavaScriptGSGBuilder::name_of,
    .collect_expr_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source,
         GSGNode& into) { self->collect_expr(node, source, into); },
    .push_expr_fn =
      [](JavaScriptGSGBuilder* self, std::vector<GSGNode>& result,
         TSNode loc_node, TSNode expr, const string& source) {
        self->push_expr(result, loc_node, expr, source);
      },
    .unwrap_parens_fn = [](JavaScriptGSGBuilder* self,
                           TSNode node) { return self->unwrap_parens(node); },
    .build_block_children_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source,
         std::vector<GSGNode>& result) {
        self->build_block_children(node, source, result);
      },
    .build_statement_fn =
      [](JavaScriptGSGBuilder* self, TSNode stmt, const string& source,
         std::vector<GSGNode>& result) {
        self->build_statement(stmt, source, result);
      }};
  return handle_module_export_impl(api, n, src, out);
}

void JavaScriptGSGBuilder::collect_children(TSNode n, const string& src,
                                            const string& qual,
                                            std::vector<GSGNode>& funcs) {
  JsCollectApi api{
    .self = this,
    .scanner = scanner_,
    .include_ignored = include_ignored_functions_,
    .build_function_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source) {
        return self->build_function(node, source);
      },
    .build_function_expr_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source) {
        return self->build_function_expr(node, source);
      },
    .unwrap_parens_fn = [](JavaScriptGSGBuilder* self,
                           TSNode node) { return self->unwrap_parens(node); }};
  collect_children_impl(api, n, src, qual, funcs);
}

void JavaScriptGSGBuilder::collect_units(TSNode n, const string& src,
                                         const string& qual,
                                         std::vector<GSGNode>& funcs,
                                         unsigned decorator_row) {
  JsCollectApi api{
    .self = this,
    .scanner = scanner_,
    .include_ignored = include_ignored_functions_,
    .build_function_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source) {
        return self->build_function(node, source);
      },
    .build_function_expr_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source) {
        return self->build_function_expr(node, source);
      },
    .unwrap_parens_fn = [](JavaScriptGSGBuilder* self,
                           TSNode node) { return self->unwrap_parens(node); }};
  collect_units_impl(api, n, src, qual, funcs, decorator_row);
}

void JavaScriptGSGBuilder::collect_value(TSNode v, const string& src,
                                         const string& name,
                                         std::vector<GSGNode>& funcs,
                                         unsigned start_row_override) {
  JsCollectApi api{
    .self = this,
    .scanner = scanner_,
    .include_ignored = include_ignored_functions_,
    .build_function_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source) {
        return self->build_function(node, source);
      },
    .build_function_expr_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source) {
        return self->build_function_expr(node, source);
      },
    .unwrap_parens_fn = [](JavaScriptGSGBuilder* self,
                           TSNode node) { return self->unwrap_parens(node); }};
  collect_value_impl(api, v, src, name, funcs, start_row_override);
}

void JavaScriptGSGBuilder::collect_container(TSNode n, const string& src,
                                             const string& qual,
                                             std::vector<GSGNode>& funcs) {
  JsCollectApi api{
    .self = this,
    .scanner = scanner_,
    .include_ignored = include_ignored_functions_,
    .build_function_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source) {
        return self->build_function(node, source);
      },
    .build_function_expr_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source) {
        return self->build_function_expr(node, source);
      },
    .unwrap_parens_fn = [](JavaScriptGSGBuilder* self,
                           TSNode node) { return self->unwrap_parens(node); }};
  collect_container_impl(api, n, src, qual, funcs);
}

GSGNode JavaScriptGSGBuilder::build_function(TSNode n, const string& src) {
  GSGNode g;
  g.kind = GSGNodeKind::Function;
  g.name = string(name_of(n, src));
  g.loc = loc(n);
  const bool saved = flatten_nested_functions_;
  flatten_nested_functions_ = is_declarative_function(n);
  build_block_children(ts_node_child_by_field_name(n, "body", 4), src,
                       g.children);
  flatten_nested_functions_ = saved;
  return g;
}

JavaScriptGSGBuilder::JavaScriptGSGBuilder()
    : StmtBuilderBase(
        ExprSpec{.paren_types = {"parenthesized_expression"},
                 .bool_types = {"binary_expression"},
                 .and_ops = {"&&"},
                 .or_ops = {"||"}},
        StmtSpec{.block_types = {"statement_block"},
                 .if_types = {"if_statement"},
                 .while_types = {"while_statement"},
                 .do_types = {"do_statement"},
                 .for_types = {"for_statement", "for_in_statement"},
                 .for_header_fields = {"initializer", "condition", "increment",
                                       "left", "right"},
                 .switch_types = {"switch_statement"},
                 .switch_header_field = "value",
                 .case_types = {"switch_case", "switch_default"},
                 .try_types = {"try_statement"},
                 .catch_types = {"catch_clause"},
                 .finally_types = {"finally_clause"},
                 .ternary_types = {"ternary_expression"},
                 .jumps = {{"break_statement", "label"},
                           {"continue_statement", "label"}}}) {}

bool JavaScriptGSGBuilder::collect_function_like(TSNode n, const string& src,
                                                 GSGNode& into) {
  JsBuildApi api{
    .self = this,
    .flatten = &flatten_nested_functions_,
    .module_mode = module_mode_,
    .module_check_script = module_check_script_,
    .build_function_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source) {
        return self->build_function(node, source);
      },
    .build_function_expr_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source) {
        return self->build_function_expr(node, source);
      },
    .collect_function_header_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source,
         const std::vector<TSNode>& decorators, GSGNode& dest) {
        self->collect_function_header(node, source, decorators, dest);
      },
    .collect_decorators_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source,
         GSGNode& dest) { self->collect_decorators(node, source, dest); },
    .emit_function_header_fn =
      [](JavaScriptGSGBuilder* self, std::vector<GSGNode>& result,
         GSGNode header, TSNode loc_node) {
        self->emit_function_header(result, std::move(header), loc_node);
      },
    .name_of_fn = &JavaScriptGSGBuilder::name_of,
    .collect_expr_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source,
         GSGNode& dest) { self->collect_expr(node, source, dest); },
    .push_expr_fn =
      [](JavaScriptGSGBuilder* self, std::vector<GSGNode>& result,
         TSNode loc_node, TSNode expr, const string& source) {
        self->push_expr(result, loc_node, expr, source);
      },
    .unwrap_parens_fn = [](JavaScriptGSGBuilder* self,
                           TSNode node) { return self->unwrap_parens(node); },
    .build_block_children_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source,
         std::vector<GSGNode>& result) {
        self->build_block_children(node, source, result);
      },
    .build_statement_fn =
      [](JavaScriptGSGBuilder* self, TSNode stmt, const string& source,
         std::vector<GSGNode>& result) {
        self->build_statement(stmt, source, result);
      }};
  return collect_function_like_impl(api, n, src, into);
}

bool JavaScriptGSGBuilder::build_known_statement(TSNode s, const string& src,
                                                 std::vector<GSGNode>& out) {
  JsBuildApi api{
    .self = this,
    .flatten = &flatten_nested_functions_,
    .module_mode = module_mode_,
    .module_check_script = module_check_script_,
    .build_function_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source) {
        return self->build_function(node, source);
      },
    .build_function_expr_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source) {
        return self->build_function_expr(node, source);
      },
    .collect_function_header_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source,
         const std::vector<TSNode>& decorators, GSGNode& dest) {
        self->collect_function_header(node, source, decorators, dest);
      },
    .collect_decorators_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source,
         GSGNode& dest) { self->collect_decorators(node, source, dest); },
    .emit_function_header_fn =
      [](JavaScriptGSGBuilder* self, std::vector<GSGNode>& result,
         GSGNode header, TSNode loc_node) {
        self->emit_function_header(result, std::move(header), loc_node);
      },
    .name_of_fn = &JavaScriptGSGBuilder::name_of,
    .collect_expr_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source,
         GSGNode& dest) { self->collect_expr(node, source, dest); },
    .push_expr_fn =
      [](JavaScriptGSGBuilder* self, std::vector<GSGNode>& result,
         TSNode loc_node, TSNode expr, const string& source) {
        self->push_expr(result, loc_node, expr, source);
      },
    .unwrap_parens_fn = [](JavaScriptGSGBuilder* self,
                           TSNode node) { return self->unwrap_parens(node); },
    .build_block_children_fn =
      [](JavaScriptGSGBuilder* self, TSNode node, const string& source,
         std::vector<GSGNode>& result) {
        self->build_block_children(node, source, result);
      },
    .build_statement_fn =
      [](JavaScriptGSGBuilder* self, TSNode stmt, const string& source,
         std::vector<GSGNode>& result) {
        self->build_statement(stmt, source, result);
      }};
  if (build_known_statement_impl(api, s, src, out)) return true;
  return StmtBuilderBase::build_known_statement(s, src, out);
}
