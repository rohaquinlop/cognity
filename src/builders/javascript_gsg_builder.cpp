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
         ty == "type_alias_declaration" || ty == "enum_declaration";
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
    if (ty == "expression_statement") {
      TSNode expr{};
      uint32_t sn = ts_node_named_child_count(s);
      for (uint32_t j = 0; j < sn; ++j) {
        TSNode ch = ts_node_named_child(s, j);
        if (t(ch) == "comment") continue;
        expr = ch;
        break;
      }
      if (ts_node_is_null(expr) || t(expr) != "assignment_expression")
        return false;
      TSNode right =
        unwrap_parens(ts_node_child_by_field_name(expr, "right", 5));
      if (ts_node_is_null(right)) return false;
      if (!js_is_function_expr(right) && !js_is_class(right)) return false;
      continue;
    }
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

std::vector<GSGNode> JavaScriptGSGBuilder::build_functions(TSNode root,
                                                           const string& src) {
  std::vector<GSGNode> funcs;
  IgnoreScanner scanner(root, src);
  scanner_ = &scanner;
  collect_children(root, src, "", funcs);
  scanner_ = nullptr;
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

GSGNode JavaScriptGSGBuilder::build_class_node(TSNode n, const string& src,
                                               bool module_mode,
                                               bool check_script) {
  GSGNode cls;
  cls.kind = GSGNodeKind::Class;
  cls.loc = loc(n);
  cls.name = string(name_of(n, src));
  GSGNode header;
  header.kind = GSGNodeKind::Header;
  header.loc = loc(n);
  collect_decorators(n, src, header);
  uint32_t cn = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < cn; ++i) {
    TSNode ch = ts_node_named_child(n, i);
    if (t(ch) == "class_heritage") collect_expr(ch, src, header);
  }
  if (header.addl_cost || !header.children.empty())
    cls.children.emplace_back(std::move(header));

  TSNode body = ts_node_child_by_field_name(n, "body", 4);
  uint32_t m = ts_node_is_null(body) ? 0 : ts_node_named_child_count(body);
  std::vector<TSNode> pending;
  for (uint32_t i = 0; i < m; ++i) {
    TSNode mem = ts_node_named_child(body, i);
    string ty = t(mem);
    if (ty == "decorator") {
      pending.push_back(mem);
      continue;
    }
    if (ty == "comment") continue;
    if (ty == "method_definition" || ty == "method_signature" ||
        ty == "abstract_method_signature") {
      GSGNode mh;
      mh.kind = GSGNodeKind::Header;
      mh.loc = loc(mem);
      collect_function_header(mem, src, pending, mh);
      pending.clear();
      emit_function_header(cls.children, std::move(mh), mem);
      if (!module_mode) {
        TSNode mbody = ts_node_child_by_field_name(mem, "body", 4);
        if (!ts_node_is_null(mbody)) {
          GSGNode fn = build_function(mem, src);
          if (flatten_nested_functions_) {
            for (auto& ch : fn.children)
              cls.children.emplace_back(std::move(ch));
          } else {
            cls.children.emplace_back(std::move(fn));
          }
        }
      }
      continue;
    }
    if (ty == "field_definition" || ty == "public_field_definition") {
      TSNode value = ts_node_child_by_field_name(mem, "value", 5);
      if (module_mode && !check_script) {
        TSNode unwrapped = unwrap_parens(value);
        if (!ts_node_is_null(unwrapped) && js_is_function_expr(unwrapped)) {
          GSGNode mh;
          mh.kind = GSGNodeKind::Header;
          mh.loc = loc(unwrapped);
          collect_function_header(unwrapped, src, pending, mh);
          pending.clear();
          emit_function_header(cls.children, std::move(mh), mem);
        } else {
          pending.clear();
        }
        continue;
      }
      GSGNode field;
      field.kind = GSGNodeKind::Expr;
      field.loc = loc(mem);
      for (TSNode d : pending) collect_expr(d, src, field);
      pending.clear();
      uint32_t fn = ts_node_named_child_count(mem);
      for (uint32_t j = 0; j < fn; ++j) {
        TSNode ch = ts_node_named_child(mem, j);
        if (t(ch) == "decorator") collect_expr(ch, src, field);
      }
      collect_expr(value, src, field);
      if (field.addl_cost || !field.children.empty())
        cls.children.emplace_back(std::move(field));
      continue;
    }
    if (ty == "class_static_block") {
      if (module_mode && !check_script) {
        pending.clear();
        continue;
      }
      pending.clear();
      TSNode inner = ts_node_child_by_field_name(mem, "body", 4);
      if (ts_node_is_null(inner) && ts_node_named_child_count(mem) > 0)
        inner = ts_node_named_child(mem, 0);
      build_block_children(inner, src, cls.children);
      continue;
    }
    if (module_mode && !check_script) {
      pending.clear();
      continue;
    }
    pending.clear();
    build_statement(mem, src, cls.children);
  }
  return cls;
}

bool JavaScriptGSGBuilder::handle_module_export(TSNode n, const string& src,
                                                std::vector<GSGNode>& out) {
  std::vector<TSNode> decorators;
  uint32_t cn = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < cn; ++i) {
    TSNode ch = ts_node_named_child(n, i);
    if (t(ch) == "decorator") decorators.push_back(ch);
  }
  TSNode decl = ts_node_child_by_field_name(n, "declaration", 11);
  if (!ts_node_is_null(decl)) {
    string dty = t(decl);
    if (dty == "function_declaration" ||
        dty == "generator_function_declaration") {
      GSGNode h;
      h.kind = GSGNodeKind::Header;
      collect_function_header(decl, src, decorators, h);
      emit_function_header(out, std::move(h), decl);
    } else if (js_is_class(decl)) {
      GSGNode cls =
        build_class_node(decl, src, module_mode_, module_check_script_);
      if (!decorators.empty()) {
        GSGNode extra;
        extra.kind = GSGNodeKind::Header;
        extra.loc = loc(decl);
        for (TSNode d : decorators) collect_expr(d, src, extra);
        if (extra.addl_cost || !extra.children.empty())
          cls.children.insert(cls.children.begin(), std::move(extra));
      }
      out.emplace_back(std::move(cls));
    } else {
      build_statement(decl, src, out);
    }
  }
  TSNode value = ts_node_child_by_field_name(n, "value", 5);
  if (!ts_node_is_null(value)) push_expr(out, value, value, src);
  return true;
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

void JavaScriptGSGBuilder::collect_children(TSNode n, const string& src,
                                            const string& qual,
                                            std::vector<GSGNode>& funcs) {
  if (ts_node_is_null(n)) return;
  uint32_t m = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i)
    collect_units(ts_node_named_child(n, i), src, qual, funcs);
}

void JavaScriptGSGBuilder::collect_units(TSNode n, const string& src,
                                         const string& qual,
                                         std::vector<GSGNode>& funcs,
                                         unsigned decorator_row) {
  if (ts_node_is_null(n)) return;
  string ty = t(n);
  if (ty == "function_declaration" || ty == "generator_function_declaration") {
    if (scanner_ != nullptr && scanner_->is_ignored(n, decorator_row)) return;
    GSGNode fn = build_function(n, src);
    fn.name = js_qualify(qual, fn.name.empty() ? "default" : fn.name);
    funcs.emplace_back(std::move(fn));
  } else if (ty == "class_declaration" || ty == "abstract_class_declaration") {
    string_view name = js_text(src, js_field(n, "name"));
    collect_container(n, src, js_qualify(qual, name.empty() ? "default" : name),
                      funcs);
  } else if (ty == "export_statement") {
    unsigned export_decorator = std::numeric_limits<unsigned>::max();
    uint32_t cn = ts_node_named_child_count(n);
    for (uint32_t j = 0; j < cn; ++j) {
      TSNode ch = ts_node_named_child(n, j);
      if (t(ch) == "decorator")
        export_decorator =
          std::min(export_decorator, ts_node_start_point(ch).row);
    }
    const unsigned export_row = ts_node_start_point(n).row;
    const unsigned value_row = std::min(export_row, export_decorator);
    collect_units(js_field(n, "declaration"), src, qual, funcs,
                  export_decorator);
    collect_value(js_field(n, "value"), src, js_qualify(qual, "default"), funcs,
                  value_row);
  } else if (ty == "lexical_declaration" || ty == "variable_declaration") {
    const unsigned declaration_row = ts_node_start_point(n).row;
    uint32_t m = ts_node_named_child_count(n);
    for (uint32_t j = 0; j < m; ++j) {
      TSNode decl = ts_node_named_child(n, j);
      if (t(decl) != "variable_declarator") continue;
      TSNode name = js_field(decl, "name");
      if (ts_node_is_null(name) || t(name) != "identifier") continue;
      const unsigned value_row = std::min(
        {declaration_row, ts_node_start_point(decl).row, decorator_row});
      collect_value(js_field(decl, "value"), src,
                    js_qualify(qual, slice(src, name)), funcs, value_row);
    }
  } else if (ty == "internal_module" || ty == "module") {
    TSNode name = js_field(n, "name");
    if (ts_node_is_null(name) || t(name) == "string") return;
    collect_children(js_field(n, "body"), src,
                     js_qualify(qual, js_dotted(slice(src, name))), funcs);
  } else if (ty == "expression_statement") {
    TSNode e = unwrap_parens(ts_node_named_child(n, 0));
    if (ts_node_is_null(e)) return;
    if (t(e) == "internal_module") {
      collect_units(e, src, qual, funcs);
    } else if (t(e) == "assignment_expression") {
      TSNode left = js_field(e, "left");
      if (js_is_member_chain(left)) {
        const unsigned expr_row = ts_node_start_point(e).row;
        const unsigned value_row = std::min(expr_row, decorator_row);
        collect_value(js_field(e, "right"), src,
                      js_qualify(qual, js_dotted(slice(src, left))), funcs,
                      value_row);
      }
    }
  } else if (std::ranges::find(kJsUnitChildren, ty) != kJsUnitChildren.end()) {
    collect_children(n, src, qual, funcs);
  } else if (std::ranges::find(kJsUnitBody, ty) != kJsUnitBody.end()) {
    collect_units(js_field(n, "body"), src, qual, funcs);
  } else if (ty == "if_statement") {
    collect_units(js_field(n, "consequence"), src, qual, funcs);
    collect_units(js_field(n, "alternative"), src, qual, funcs);
  } else if (ty == "try_statement") {
    collect_units(js_field(n, "body"), src, qual, funcs);
    collect_units(js_field(n, "handler"), src, qual, funcs);
    collect_units(js_field(n, "finalizer"), src, qual, funcs);
  } else if (ty == "switch_case" || ty == "switch_default") {
    TSNode value = js_field(n, "value");
    uint32_t m = ts_node_named_child_count(n);
    for (uint32_t j = 0; j < m; ++j) {
      TSNode ch = ts_node_named_child(n, j);
      if (!ts_node_eq(ch, value)) collect_units(ch, src, qual, funcs);
    }
  }
}

void JavaScriptGSGBuilder::collect_value(TSNode v, const string& src,
                                         const string& name,
                                         std::vector<GSGNode>& funcs,
                                         unsigned start_row_override) {
  v = unwrap_parens(v);
  if (ts_node_is_null(v)) return;
  if (js_is_function_expr(v)) {
    if (scanner_ != nullptr && scanner_->is_ignored(v, start_row_override))
      return;
    GSGNode fn = build_function_expr(v, src);
    fn.name = name;
    funcs.emplace_back(std::move(fn));
  } else if (t(v) == "class" || t(v) == "object") {
    collect_container(v, src, name, funcs);
  }
}

void JavaScriptGSGBuilder::collect_container(TSNode n, const string& src,
                                             const string& qual,
                                             std::vector<GSGNode>& funcs) {
  TSNode body = t(n) == "object" ? n : js_field(n, "body");
  if (ts_node_is_null(body)) return;
  uint32_t m = ts_node_named_child_count(body);
  unsigned pending_decorator = std::numeric_limits<unsigned>::max();
  for (uint32_t i = 0; i < m; ++i) {
    TSNode mem = ts_node_named_child(body, i);
    string ty = t(mem);
    if (ty == "decorator") {
      pending_decorator =
        std::min(pending_decorator, ts_node_start_point(mem).row);
      continue;
    }
    if (ty == "comment") continue;
    if (ty == "method_definition") {
      if (ts_node_is_null(js_field(mem, "body"))) {
        pending_decorator = std::numeric_limits<unsigned>::max();
        continue;
      }
      if (scanner_ != nullptr && scanner_->is_ignored(mem, pending_decorator)) {
        pending_decorator = std::numeric_limits<unsigned>::max();
        continue;
      }
      pending_decorator = std::numeric_limits<unsigned>::max();
      GSGNode fn = build_function(mem, src);
      fn.name = js_qualify(qual, js_text(src, js_field(mem, "name")));
      funcs.emplace_back(std::move(fn));
    } else if (ty == "field_definition") {
      unsigned dec = pending_decorator;
      uint32_t fn = ts_node_named_child_count(mem);
      for (uint32_t j = 0; j < fn; ++j) {
        TSNode ch = ts_node_named_child(mem, j);
        if (t(ch) == "decorator")
          dec = std::min(dec, ts_node_start_point(ch).row);
      }
      const unsigned field_row = ts_node_start_point(mem).row;
      pending_decorator = std::numeric_limits<unsigned>::max();
      collect_value(js_field(mem, "value"), src,
                    js_qualify(qual, js_text(src, js_field(mem, "property"))),
                    funcs, std::min(field_row, dec));
    } else if (ty == "public_field_definition") {
      unsigned dec = pending_decorator;
      uint32_t fn = ts_node_named_child_count(mem);
      for (uint32_t j = 0; j < fn; ++j) {
        TSNode ch = ts_node_named_child(mem, j);
        if (t(ch) == "decorator")
          dec = std::min(dec, ts_node_start_point(ch).row);
      }
      const unsigned field_row = ts_node_start_point(mem).row;
      pending_decorator = std::numeric_limits<unsigned>::max();
      collect_value(js_field(mem, "value"), src,
                    js_qualify(qual, js_text(src, js_field(mem, "name"))),
                    funcs, std::min(field_row, dec));
    } else if (ty == "pair") {
      const unsigned pair_row = ts_node_start_point(mem).row;
      pending_decorator = std::numeric_limits<unsigned>::max();
      collect_value(js_field(mem, "value"), src,
                    js_qualify(qual, js_text(src, js_field(mem, "key"))), funcs,
                    pair_row);
    } else {
      pending_decorator = std::numeric_limits<unsigned>::max();
    }
  }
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
  if (js_is_function_expr(n)) {
    GSGNode header;
    header.kind = GSGNodeKind::Header;
    collect_function_header(n, src, {}, header);
    if (header.addl_cost || !header.children.empty())
      into.children.emplace_back(std::move(header));
    if (!module_mode_ || !js_is_named_function_value(n)) {
      GSGNode fn = build_function_expr(n, src);
      if (flatten_nested_functions_) {
        for (auto& ch : fn.children) into.children.emplace_back(std::move(ch));
      } else {
        into.children.emplace_back(std::move(fn));
      }
    }
    return true;
  }
  if (js_is_class(n)) {
    into.children.emplace_back(
      build_class_node(n, src, module_mode_, module_check_script_));
    return true;
  }
  if (js_is_function_decl(t(n))) {
    GSGNode header;
    header.kind = GSGNodeKind::Header;
    collect_function_header(n, src, {}, header);
    if (header.addl_cost || !header.children.empty())
      into.children.emplace_back(std::move(header));
    if (!module_mode_) {
      GSGNode fn = build_function(n, src);
      if (flatten_nested_functions_) {
        for (auto& ch : fn.children) into.children.emplace_back(std::move(ch));
      } else {
        into.children.emplace_back(std::move(fn));
      }
    }
    return true;
  }
  return false;
}

bool JavaScriptGSGBuilder::build_known_statement(TSNode s, const string& src,
                                                 std::vector<GSGNode>& out) {
  string ty = t(s);
  if (module_mode_) {
    if (ty == "function_declaration" ||
        ty == "generator_function_declaration") {
      GSGNode header;
      header.kind = GSGNodeKind::Header;
      collect_function_header(s, src, {}, header);
      emit_function_header(out, std::move(header), s);
      return true;
    }
    if (js_is_class(s)) {
      out.emplace_back(build_class_node(s, src, true, module_check_script_));
      return true;
    }
    if (ty == "export_statement") return handle_module_export(s, src, out);
    if (ty == "internal_module" || ty == "module") {
      TSNode body = ts_node_child_by_field_name(s, "body", 4);
      if (!ts_node_is_null(body)) build_block_children(body, src, out);
      return true;
    }
  }
  if (js_is_function_decl(ty)) {
    GSGNode header;
    header.kind = GSGNodeKind::Header;
    collect_function_header(s, src, {}, header);
    emit_function_header(out, std::move(header), s);
    if (!module_mode_) {
      GSGNode fn = build_function(s, src);
      if (flatten_nested_functions_) {
        for (auto& ch : fn.children) out.emplace_back(std::move(ch));
      } else {
        out.emplace_back(std::move(fn));
      }
    }
  } else if (ty == "return_statement") {
    TSNode arg = ts_node_child_by_field_name(s, "argument", 8);
    if (ts_node_is_null(arg) && ts_node_named_child_count(s) > 0)
      arg = ts_node_named_child(s, 0);
    if (!ts_node_is_null(arg)) push_expr(out, s, arg, src);
  } else if (ty == "throw_statement") {
    TSNode arg = ts_node_child_by_field_name(s, "argument", 8);
    if (!ts_node_is_null(arg)) push_expr(out, s, arg, src);
  } else {
    return StmtBuilderBase::build_known_statement(s, src, out);
  }
  return true;
}
