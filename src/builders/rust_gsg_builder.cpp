#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../include/builders/rust_gsg_builder.h"

using std::string;
using std::string_view;

namespace {

string t(TSNode n) { return {ts_node_type(n)}; }

string_view text_of(const string& src, TSNode n) {
  if (ts_node_is_null(n)) return {};
  const uint32_t a = ts_node_start_byte(n);
  return string_view(src).substr(a, ts_node_end_byte(n) - a);
}

TSNode first_named_child_of_type(TSNode n, string_view ty) {
  const uint32_t m = ts_node_is_null(n) ? 0 : ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode ch = ts_node_named_child(n, i);
    if (t(ch) == ty) return ch;
  }
  return TSNode{};
}

TSNode first_non_extra_named_child(TSNode n) {
  const uint32_t m = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode ch = ts_node_named_child(n, i);
    if (!ts_node_is_extra(ch)) return ch;
  }
  return TSNode{};
}

bool has_named_child_of_type(TSNode n, string_view ty) {
  return !ts_node_is_null(first_named_child_of_type(n, ty));
}

bool is_control_flow_expr(string_view ty) {
  return ty == "if_expression" || ty == "match_expression" ||
         ty == "while_expression" || ty == "loop_expression" ||
         ty == "for_expression";
}

bool is_item_container(string_view ty) {
  return ty == "mod_item" || ty == "impl_item" || ty == "trait_item";
}

bool is_module_skip_item(string_view ty) {
  return ty == "function_item" || ty == "function_signature_item" ||
         ty == "attribute_item" || ty == "inner_attribute_item" ||
         ty == "empty_statement" || ty == "use_declaration" ||
         ty == "extern_crate_declaration" || ty == "macro_definition" ||
         ty == "macro_invocation" || ty == "struct_item" ||
         ty == "union_item" || ty == "type_item" || ty == "associated_type" ||
         ty == "foreign_mod_item";
}

string join_qual(const string& qual, string_view name) {
  if (qual.empty()) return string(name);
  if (name.empty()) return qual;
  return qual + "::" + string(name);
}

string item_name(TSNode n, const string& src) {
  if (t(n) == "impl_item")
    return RustGSGBuilder::type_path_text(
      ts_node_child_by_field_name(n, "type", 4), src);
  return string(text_of(src, ts_node_child_by_field_name(n, "name", 4)));
}

string strip_generics(string_view text) {
  string out;
  int angle = 0;
  for (char c : text) {
    if (c == '<') {
      ++angle;
      continue;
    }
    if (c == '>') {
      if (angle > 0) --angle;
      continue;
    }
    if (angle > 0) continue;
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') continue;
    out.push_back(c);
  }
  return out;
}

string lambda_name(string_view prefix, const SourceLoc& loc) {
  return string(prefix) + " @ " + std::to_string(loc.row) + ":" +
         std::to_string(loc.start_col);
}

}  // namespace

RustGSGBuilder::RustGSGBuilder()
    : StmtBuilderBase(
        ExprSpec{.paren_types = {"parenthesized_expression"},
                 .bool_types = {"binary_expression"},
                 .and_ops = {"&&"},
                 .or_ops = {"||"},
                 .bool_chain_types = {"let_chain"}},
        StmtSpec{
          .block_types = {"block", "unsafe_block", "const_block", "try_block"},
          .if_types = {"if_expression"},
          .while_types = {"while_expression", "loop_expression"},
          .for_types = {"for_expression"},
          .for_header_fields = {"value"}}) {}

std::string RustGSGBuilder::type_path_text(TSNode type_node,
                                           const std::string& src) {
  if (ts_node_is_null(type_node)) return {};
  if (t(type_node) == "generic_type") {
    TSNode inner = ts_node_child_by_field_name(type_node, "type", 4);
    if (!ts_node_is_null(inner)) type_node = inner;
  }
  return strip_generics(text_of(src, type_node));
}

std::vector<GSGNode> RustGSGBuilder::build_functions(TSNode root,
                                                     const string& src) {
  return build_functions_with_ignored(root, src, /*include_ignored=*/false);
}

std::vector<GSGNode> RustGSGBuilder::build_functions_with_ignored(
  TSNode root, const string& src, bool include_ignored) {
  std::vector<GSGNode> funcs;
  if (include_ignored) {
    scanner_ = nullptr;
    ignore_hits_.clear();
    collect_functions_in_scope(root, src, /*qual*/ "", funcs);
    return funcs;
  }
  IgnoreScanner scanner(root, src, comment_types());
  scanner_ = &scanner;
  collect_functions_in_scope(root, src, /*qual*/ "", funcs);
  scanner_ = nullptr;
  ignore_hits_ = scanner.hits();
  return funcs;
}

void RustGSGBuilder::collect_functions_in_scope(TSNode n, const string& src,
                                                const string& qual,
                                                std::vector<GSGNode>& out) {
  const uint32_t m = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i)
    collect_function_child(ts_node_named_child(n, i), src, qual, out);
}

void RustGSGBuilder::collect_function_child(TSNode ch, const string& src,
                                            const string& qual,
                                            std::vector<GSGNode>& out) {
  const string ty = t(ch);
  if (ty == "function_item") {
    if (not_ignored(ch, attribute_start_row(ch)))
      out.emplace_back(build_function(ch, src, qual));
    return;
  }
  if (!is_item_container(ty)) return;
  const string name = item_name(ch, src);
  TSNode body = child_field(ch, "body");
  if (name.empty() || ts_node_is_null(body)) return;
  collect_functions_in_scope(body, src, join_qual(qual, name), out);
}

unsigned RustGSGBuilder::attribute_start_row(TSNode def) const {
  auto row = static_cast<unsigned>(-1);
  TSNode prev = ts_node_prev_named_sibling(def);
  while (!ts_node_is_null(prev) && t(prev) == "attribute_item") {
    row = std::min(row, ts_node_start_point(prev).row);
    prev = ts_node_prev_named_sibling(prev);
  }
  return row;
}

bool RustGSGBuilder::not_ignored(TSNode def, unsigned start_row) const {
  return scanner_ == nullptr || !scanner_->is_ignored(def, start_row);
}

GSGNode RustGSGBuilder::build_function(TSNode n, const string& src,
                                       const string& qual) {
  GSGNode g = build_function_body(n, src);
  if (!qual.empty() && !g.name.empty()) g.name = qual + "::" + g.name;
  return g;
}

GSGNode RustGSGBuilder::build_function_body(TSNode n, const string& src) {
  GSGNode g;
  g.kind = GSGNodeKind::Function;
  g.loc = loc(n);
  g.name = string(text_of(src, child_field(n, "name")));
  TSNode body = child_field(n, "body");
  if (!ts_node_is_null(body)) build_block_children(body, src, g.children);
  return g;
}

GSGNode RustGSGBuilder::build_closure(TSNode n, const string& src) {
  GSGNode g;
  g.kind = GSGNodeKind::Function;
  g.loc = loc(n);
  g.name = lambda_name("closure", g.loc);
  TSNode body = child_field(n, "body");
  if (ts_node_is_null(body)) return g;
  if (t(body) == "block")
    build_block_children(body, src, g.children);
  else
    build_statement(body, src, g.children);
  return g;
}

GSGNode RustGSGBuilder::build_block_like_function(TSNode n, const string& src,
                                                  const string& prefix) {
  GSGNode g;
  g.kind = GSGNodeKind::Function;
  g.loc = loc(n);
  g.name = lambda_name(prefix, g.loc);
  TSNode body = first_named_child_of_type(n, "block");
  if (!ts_node_is_null(body)) build_block_children(body, src, g.children);
  return g;
}

GSGNode RustGSGBuilder::build_module(TSNode root, const string& src,
                                     bool check_script) {
  GSGNode module;
  module.kind = GSGNodeKind::Module;
  module.loc = loc(root);
  build_module_scope(root, src, module.children, check_script,
                     /*include_values=*/true);
  return module;
}

void RustGSGBuilder::build_module_scope(TSNode n, const string& src,
                                        std::vector<GSGNode>& out,
                                        bool check_script,
                                        bool include_values) {
  const uint32_t m = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i)
    build_module_item(ts_node_named_child(n, i), src, out, check_script,
                      include_values);
}

void RustGSGBuilder::build_module_item(TSNode n, const string& src,
                                       std::vector<GSGNode>& out,
                                       bool check_script, bool include_values) {
  const string ty = t(n);
  if (is_module_skip_item(ty)) return;
  if (ty == "const_item" || ty == "static_item") {
    if (include_values) build_module_const(n, src, out);
    return;
  }
  if (ty == "mod_item") {
    build_module_container(n, src, out, check_script, include_values);
    return;
  }
  if (ty == "impl_item" || ty == "trait_item") {
    build_module_container(n, src, out, check_script, check_script);
    return;
  }
  if (ty == "enum_item") {
    if (check_script) build_enum_values(n, src, out);
    return;
  }
  if (ty == "expression_statement" || ty == "let_declaration")
    build_statement(n, src, out);
}

void RustGSGBuilder::build_module_container(TSNode n, const string& src,
                                            std::vector<GSGNode>& out,
                                            bool check_script,
                                            bool include_values) {
  TSNode body = child_field(n, "body");
  if (!ts_node_is_null(body))
    build_module_scope(body, src, out, check_script, include_values);
}

void RustGSGBuilder::build_module_const(TSNode n, const string& src,
                                        std::vector<GSGNode>& out) {
  TSNode value = child_field(n, "value");
  if (!ts_node_is_null(value)) build_statement(value, src, out);
}

void RustGSGBuilder::build_enum_values(TSNode n, const string& src,
                                       std::vector<GSGNode>& out) {
  TSNode body = child_field(n, "body");
  if (ts_node_is_null(body)) return;
  const uint32_t m = ts_node_named_child_count(body);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode variant = ts_node_named_child(body, i);
    if (t(variant) != "enum_variant") continue;
    TSNode value = child_field(variant, "value");
    if (!ts_node_is_null(value)) build_statement(value, src, out);
  }
}

bool RustGSGBuilder::collect_special(TSNode n, const string& src, GSGNode& into,
                                     bool is_root) {
  if (is_root && is_control_flow_expr(t(n)))
    return build_known_statement(n, src, into.children);
  return StmtBuilderBase::collect_special(n, src, into, is_root);
}

bool RustGSGBuilder::collect_function_like(TSNode n, const string& src,
                                           GSGNode& into) {
  const string ty = t(n);
  if (ty == "closure_expression") {
    into.children.emplace_back(build_closure(n, src));
    return true;
  }
  if (ty == "async_block" || ty == "gen_block") {
    into.children.emplace_back(
      build_block_like_function(n, src, ty == "async_block" ? "async" : "gen"));
    return true;
  }
  if (ty == "function_item") {
    into.children.emplace_back(build_function_body(n, src));
    return true;
  }
  return false;
}

bool RustGSGBuilder::build_known_statement(TSNode s, const string& src,
                                           std::vector<GSGNode>& out) {
  const string ty = t(s);
  if (ty == "expression_statement") {
    const TSNode child = first_non_extra_named_child(s);
    if (!ts_node_is_null(child)) build_statement(child, src, out);
    return true;
  }
  if (ty == "let_declaration") {
    build_let(s, src, out);
    return true;
  }
  if (ty == "function_item") {
    out.emplace_back(build_function_body(s, src));
    return true;
  }
  if (ty == "match_expression") {
    build_match(s, src, out);
    return true;
  }
  if (ty == "break_expression" || ty == "continue_expression") {
    build_jump_like(s, src, out);
    return true;
  }
  return StmtBuilderBase::build_known_statement(s, src, out);
}

void RustGSGBuilder::build_let(TSNode s, const string& src,
                               std::vector<GSGNode>& out) {
  TSNode value = child_field(s, "value");
  if (!ts_node_is_null(value)) build_statement(value, src, out);
  TSNode alt = child_field(s, "alternative");
  if (ts_node_is_null(alt)) return;
  GSGNode el;
  el.kind = GSGNodeKind::Else;
  el.loc = loc(alt);
  build_block_children(alt, src, el.children);
  out.emplace_back(std::move(el));
}

void RustGSGBuilder::build_jump_like(TSNode s, const string& src,
                                     std::vector<GSGNode>& out) {
  if (has_named_child_of_type(s, "label")) {
    GSGNode j;
    j.kind = GSGNodeKind::Jump;
    j.loc = loc(s);
    out.emplace_back(std::move(j));
  }
  push_expr(out, s, s, src);
}

void RustGSGBuilder::build_match(TSNode n, const string& src,
                                 std::vector<GSGNode>& out) {
  GSGNode sw;
  sw.kind = GSGNodeKind::Switch;
  sw.loc = loc(n);
  push_header(sw, child_field(n, "value"), src);
  TSNode body = child_field(n, "body");
  const uint32_t m =
    ts_node_is_null(body) ? 0 : ts_node_named_child_count(body);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode arm = ts_node_named_child(body, i);
    if (t(arm) != "match_arm") continue;
    sw.children.emplace_back(build_match_arm(arm, src));
  }
  out.emplace_back(std::move(sw));
}

GSGNode RustGSGBuilder::build_match_arm(TSNode arm, const string& src) {
  GSGNode cs;
  cs.kind = GSGNodeKind::Case;
  cs.loc = loc(arm);
  TSNode pattern = child_field(arm, "pattern");
  if (!ts_node_is_null(pattern))
    push_header(cs, child_field(pattern, "condition"), src);
  TSNode value = child_field(arm, "value");
  if (!ts_node_is_null(value)) build_statement(value, src, cs.children);
  return cs;
}
