#include "../../include/builders/gsg_builder_base.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../include/markers.h"

using std::string;
using std::string_view;

namespace {

unsigned count_newlines(std::string_view text, size_t end) {
  unsigned rows = 0;
  for (size_t k = 0; k < end; ++k)
    if (text[k] == '\n') ++rows;
  return rows;
}

uint32_t trim_comment_end(const std::string& source, uint32_t start,
                          uint32_t end) {
  while (end > start && (source[end - 1] == '\n' || source[end - 1] == '\r'))
    --end;
  return end;
}

bool line_indent_char(char c) {
  return c == ' ' || c == '\t' || c == '\f' || c == '\r';
}

bool line_trailing_char(char c) { return c == ' ' || c == '\t' || c == '\f'; }

bool only_indent_before(const std::string& src, size_t begin, size_t end) {
  for (size_t i = begin; i < end; ++i)
    if (!line_indent_char(src[i])) return false;
  return true;
}

bool only_trailing_space(const std::string& src, size_t from) {
  for (size_t i = from; i < src.size(); ++i) {
    if (src[i] == '\n' || src[i] == '\r') break;
    if (!line_trailing_char(src[i])) return false;
  }
  return true;
}

unsigned signature_end_row(TSNode def, TSNode body, unsigned def_start,
                           std::span<const std::string_view> comment_types) {
  unsigned sig_end = def_start;
  const uint32_t child_count = ts_node_named_child_count(def);
  for (uint32_t i = 0; i < child_count; ++i) {
    TSNode ch = ts_node_named_child(def, i);
    if (!ts_node_is_null(body) && ts_node_eq(ch, body)) continue;
    if (is_comment_type(comment_types, ts_node_grammar_type(ch))) continue;
    sig_end = std::max(sig_end, ts_node_end_point(ch).row);
  }
  return sig_end;
}

template <typename Hit>
bool has_duplicate_hit(const std::vector<Hit>& hits, uint32_t def_byte,
                       unsigned marker_row, const std::string& comment) {
  for (const auto& hit : hits)
    if (hit.def_start_byte == def_byte && hit.marker_row == marker_row &&
        hit.comment == comment)
      return true;
  return false;
}

}  // namespace

IgnoreScanner::IgnoreScanner(TSNode root, const std::string& source,
                             std::span<const std::string_view> comment_types)
    : source_(&source), comment_types_(comment_types) {
  if (!markers::has_keyword(source)) return;
  std::vector<TSNode> stack{root};
  while (!stack.empty()) {
    TSNode node = stack.back();
    stack.pop_back();
    const std::string ty = ts_node_grammar_type(node);
    if (is_comment_type(comment_types_, ty)) {
      const uint32_t a = ts_node_start_byte(node);
      const uint32_t b = trim_comment_end(source, a, ts_node_end_byte(node));
      const std::string_view raw(source.data() + a, b - a);
      const std::string_view text(source.data() + a, b - a);
      const unsigned start_row = ts_node_start_point(node).row;
      markers::Match match;
      auto row = markers::find_row(text, start_row, match);
      if (row.has_value()) {
        const std::string text_for_marker =
          markers::text_for(raw, match.first, match.rules, match.has_rule_list);
        comments_.push_back(MarkerComment{
          .start_byte = a,
          .end_byte = b,
          .end_row = start_row + count_newlines(text, text.size()),
          .marker_row = *row,
          .text = text_for_marker,
          .rules = match.has_rule_list ? std::move(match.rules)
                                       : std::vector<std::string>{},
          .whole_function = !match.has_rule_list});
      }
      continue;
    }
    const uint32_t m = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < m; ++i)
      stack.push_back(ts_node_named_child(node, i));
  }
}

bool IgnoreScanner::standalone_before(const MarkerComment& comment,
                                      unsigned definition_row) const {
  if (comment.end_row + 1 != definition_row) return false;
  const std::string& src = *source_;
  size_t line_start = 0;
  if (comment.start_byte > 0) {
    const size_t pos = src.find_last_of("\r\n", comment.start_byte - 1);
    if (pos != std::string::npos) line_start = pos + 1;
  }
  if (line_start == 0 && src.starts_with("\xEF\xBB\xBF")) line_start = 3;
  return only_indent_before(src, line_start, comment.start_byte) &&
         only_trailing_space(src, comment.end_byte);
}

bool IgnoreScanner::is_ignored(TSNode def, unsigned start_row_override) {
  if (comments_.empty()) return false;
  const unsigned def_start = ts_node_start_point(def).row;
  const unsigned start_row =
    start_row_override == std::numeric_limits<unsigned>::max()
      ? def_start
      : std::min(def_start, start_row_override);
  TSNode body = ts_node_child_by_field_name(def, "body", 4);
  const unsigned sig_end =
    signature_end_row(def, body, def_start, comment_types_);
  bool ignored = false;
  const uint32_t def_byte = ts_node_start_byte(def);
  for (const auto& c : comments_) {
    const bool on_header = c.marker_row >= start_row && c.marker_row <= sig_end;
    const bool above = start_row > 0 && standalone_before(c, start_row);
    if (!on_header && !above) continue;
    if (c.whole_function) ignored = true;
    if (!has_duplicate_hit(hits_, def_byte, c.marker_row, c.text))
      hits_.push_back(IgnoreHit{.def_start_byte = def_byte,
                                .def_row = def_start,
                                .marker_row = c.marker_row,
                                .comment = c.text,
                                .rules = c.rules,
                                .whole_function = c.whole_function});
  }
  return ignored;
}

SourceLoc ExprBuilderBase::loc(TSNode n) {
  TSPoint p = ts_node_start_point(n), q = ts_node_end_point(n);
  return SourceLoc{.row = p.row,
                   .start_col = p.column,
                   .end_col = q.column,
                   .start_byte = ts_node_start_byte(n),
                   .end_byte = ts_node_end_byte(n)};
}

string_view ExprBuilderBase::slice(const string& src, TSNode n) {
  const uint32_t a = ts_node_start_byte(n);
  const uint32_t b = ts_node_end_byte(n);
  return string_view(src).substr(a, b - a);
}

string ExprBuilderBase::grammar_type(TSNode n) {
  return {ts_node_grammar_type(n)};
}

TSNode ExprBuilderBase::child_field(TSNode n, string_view name) {
  return ts_node_child_by_field_name(n, name.data(),
                                     static_cast<uint32_t>(name.size()));
}

bool ExprBuilderBase::type_in(const TypeList& types, string_view ty) {
  return std::ranges::find(types, ty) != types.end();
}

TSNode ExprBuilderBase::unwrap_parens(TSNode n) const {
  while (!ts_node_is_null(n) &&
         type_in(expr_spec_.paren_types, grammar_type(n))) {
    TSNode only{};
    uint32_t count = 0;
    uint32_t m = ts_node_named_child_count(n);
    for (uint32_t i = 0; i < m; ++i) {
      TSNode ch = ts_node_named_child(n, i);
      if (ts_node_is_extra(ch)) continue;
      only = ch;
      ++count;
    }
    if (count != 1) break;
    n = only;
  }
  return n;
}

string_view ExprBuilderBase::bool_op(TSNode n) const {
  if (ts_node_is_null(n) || !type_in(expr_spec_.bool_types, grammar_type(n)))
    return {};
  string_view op{ts_node_type(child_field(n, "operator"))};
  if (type_in(expr_spec_.and_ops, op)) return "&&";
  if (type_in(expr_spec_.or_ops, op)) return "||";
  return {};
}

namespace {

bool type_contains(const TypeList& types, string_view ty) {
  return std::ranges::find(types, ty) != types.end();
}

TSNode expr_field(TSNode n, string_view name) {
  return ts_node_child_by_field_name(n, name.data(),
                                     static_cast<uint32_t>(name.size()));
}

TSNode expr_unwrap_parens(const ExprSpec& spec, TSNode n) {
  while (!ts_node_is_null(n) &&
         type_contains(spec.paren_types, ts_node_grammar_type(n))) {
    TSNode only{};
    uint32_t count = 0;
    uint32_t m = ts_node_named_child_count(n);
    for (uint32_t i = 0; i < m; ++i) {
      TSNode ch = ts_node_named_child(n, i);
      if (ts_node_is_extra(ch)) continue;
      only = ch;
      ++count;
    }
    if (count != 1) break;
    n = only;
  }
  return n;
}

string_view token_bool_op(const ExprSpec& spec, string_view ty) {
  if (type_contains(spec.and_ops, ty)) return "&&";
  if (type_contains(spec.or_ops, ty)) return "||";
  return {};
}

bool type_contains_any(const TypeList& types, TSNode n) {
  return type_contains(types, ts_node_grammar_type(n)) ||
         type_contains(types, ts_node_type(n));
}

string_view expr_bool_op(const ExprSpec& spec, TSNode n) {
  if (ts_node_is_null(n)) return {};
  if (type_contains_any(spec.bool_chain_types, n)) return "&&";
  if (!type_contains_any(spec.bool_types, n))
    return token_bool_op(spec, ts_node_type(n));
  string_view op{ts_node_type(expr_field(n, "operator"))};
  if (type_contains(spec.and_ops, op)) return "&&";
  if (type_contains(spec.or_ops, op)) return "||";
  return {};
}

enum class ExprStep : uint8_t { Expr, Operand, Op, ChainEnd };
using ExprStack = std::vector<std::pair<TSNode, ExprStep>>;

void push_chain_expansion(const ExprSpec& spec, TSNode b, ExprStack& stack) {
  std::vector<std::pair<TSNode, ExprStep>> sequence;
  const uint32_t m = ts_node_child_count(b);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode ch = ts_node_child(b, i);
    if (ts_node_is_extra(ch)) continue;
    if (ts_node_is_named(ch)) {
      sequence.emplace_back(ch, ExprStep::Operand);
    } else if (!token_bool_op(spec, ts_node_grammar_type(ch)).empty()) {
      sequence.emplace_back(ch, ExprStep::Op);
    }
  }
  std::ranges::reverse(sequence);
  for (const auto& item : sequence) stack.push_back(item);
}

void expr_expand(const ExprSpec& spec, TSNode b, ExprStack& stack) {
  if (type_contains_any(spec.bool_chain_types, b)) {
    push_chain_expansion(spec, b, stack);
    return;
  }
  stack.emplace_back(expr_field(b, "right"), ExprStep::Operand);
  stack.emplace_back(b, ExprStep::Op);
  stack.emplace_back(expr_field(b, "left"), ExprStep::Operand);
}

bool advance_expr(TSNode n, ExprStep step, const ExprSpec& spec,
                  ExprStack& stack, std::vector<string_view>& previous,
                  GSGNode& into) {
  if (step == ExprStep::ChainEnd) {
    previous.pop_back();
    return true;
  }
  if (step == ExprStep::Op) {
    string_view op = expr_bool_op(spec, n);
    if (op != previous.back()) into.addl_cost += 1;
    previous.back() = op;
    return true;
  }
  if (step == ExprStep::Operand) {
    TSNode inner = expr_unwrap_parens(spec, n);
    if (!expr_bool_op(spec, inner).empty())
      expr_expand(spec, inner, stack);
    else
      stack.emplace_back(n, ExprStep::Expr);
    return true;
  }
  if (ts_node_is_null(n)) return true;
  if (!expr_bool_op(spec, n).empty()) {
    previous.emplace_back();
    stack.emplace_back(n, ExprStep::ChainEnd);
    expr_expand(spec, n, stack);
    return true;
  }
  return false;
}

}  // namespace

void ExprBuilderBase::collect_expr(TSNode root, const string& src,
                                   GSGNode& into) {
  ExprStack stack{{root, ExprStep::Expr}};
  std::vector<string_view> previous;
  while (!stack.empty()) {
    auto [n, step] = stack.back();
    stack.pop_back();
    if (advance_expr(n, step, expr_spec_, stack, previous, into)) continue;
    if (!collect_special(n, src, into, ts_node_eq(n, root))) {
      for (uint32_t i = ts_node_named_child_count(n); i > 0; --i)
        stack.emplace_back(ts_node_named_child(n, i - 1), ExprStep::Expr);
    }
  }
}

void ExprBuilderBase::push_expr(std::vector<GSGNode>& out, TSNode loc_node,
                                TSNode expr, const string& src) {
  GSGNode e;
  e.kind = GSGNodeKind::Expr;
  e.loc = loc(loc_node);
  collect_expr(expr, src, e);
  if (e.addl_cost || !e.children.empty()) out.emplace_back(std::move(e));
}

void ExprBuilderBase::push_header(GSGNode& stmt, TSNode expr,
                                  const string& src) {
  if (ts_node_is_null(expr)) return;
  GSGNode h;
  h.kind = GSGNodeKind::Header;
  h.loc = loc(expr);
  collect_expr(expr, src, h);
  if (h.addl_cost || !h.children.empty())
    stmt.children.emplace_back(std::move(h));
}

bool StmtBuilderBase::collect_special(TSNode n, const string& src,
                                      GSGNode& into, bool is_root) {
  if (collect_function_like(n, src, into)) return true;
  if (!is_root && build_known_statement(n, src, into.children)) return true;
  if (type_in(spec_.ternary_types, grammar_type(n))) {
    build_ternary(n, src, into);
    return true;
  }
  return false;
}

void StmtBuilderBase::build_ternary(TSNode n, const string& src,
                                    GSGNode& into) {
  GSGNode tern;
  tern.kind = GSGNodeKind::Ternary;
  tern.loc = loc(n);
  push_header(tern, child_field(n, "condition"), src);
  collect_expr(child_field(n, "consequence"), src, tern);
  collect_expr(child_field(n, "alternative"), src, tern);
  into.children.emplace_back(std::move(tern));
}

void StmtBuilderBase::build_block_children(TSNode n, const string& src,
                                           std::vector<GSGNode>& out) {
  if (ts_node_is_null(n)) return;
  uint32_t m = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i)
    build_statement(ts_node_named_child(n, i), src, out);
}

void StmtBuilderBase::build_statement(TSNode s, const string& src,
                                      std::vector<GSGNode>& out) {
  if (ts_node_is_null(s)) return;
  if (!build_known_statement(s, src, out)) push_expr(out, s, s, src);
}

bool StmtBuilderBase::build_known_statement(TSNode s, const string& src,
                                            std::vector<GSGNode>& out) {
  static const TypeList kCondition = {"condition"};
  string ty = grammar_type(s);
  if (type_in(spec_.if_types, ty))
    build_if(s, src, out, GSGNodeKind::If);
  else if (type_in(spec_.while_types, ty))
    out.emplace_back(build_loop(s, src, GSGNodeKind::While, kCondition));
  else if (type_in(spec_.for_types, ty))
    out.emplace_back(
      build_loop(s, src, GSGNodeKind::For, spec_.for_header_fields));
  else if (type_in(spec_.do_types, ty))
    out.emplace_back(build_loop(s, src, GSGNodeKind::DoWhile, kCondition));
  else if (type_in(spec_.switch_types, ty))
    build_switch(s, src, out);
  else if (type_in(spec_.try_types, ty))
    build_try(s, src, out);
  else if (type_in(spec_.block_types, ty))
    build_block_children(s, src, out);
  else if (ty == "expression_statement") {
    if (ts_node_named_child_count(s) > 0) {
      TSNode expr = ts_node_named_child(s, 0);
      push_expr(out, expr, expr, src);
    }
  } else {
    return build_jump(s, ty, out);
  }
  return true;
}

static TSNode single_non_extra_named_child(TSNode n) {
  TSNode only{};
  uint32_t count = 0;
  const uint32_t m = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode ch = ts_node_named_child(n, i);
    if (ts_node_is_extra(ch)) continue;
    only = ch;
    ++count;
  }
  return count == 1 ? only : TSNode{};
}

bool StmtBuilderBase::build_jump(TSNode s, string_view ty,
                                 std::vector<GSGNode>& out) {
  for (const auto& [type, required] : spec_.jumps) {
    if (type != ty) continue;
    if (required.empty() || !ts_node_is_null(child_field(s, required))) {
      GSGNode j;
      j.kind = GSGNodeKind::Jump;
      j.loc = loc(s);
      out.emplace_back(std::move(j));
    }
    return true;
  }
  return false;
}

void StmtBuilderBase::build_if(TSNode n, const string& src,
                               std::vector<GSGNode>& out, GSGNodeKind kind) {
  GSGNode g;
  g.kind = kind;
  g.loc = loc(n);
  push_header(g, child_field(n, "condition"), src);
  build_statement(child_field(n, "consequence"), src, g.children);
  out.emplace_back(std::move(g));
  TSNode alt = child_field(n, "alternative");
  if (ts_node_is_null(alt)) return;
  if (type_in(spec_.if_types, grammar_type(alt))) {
    build_if(alt, src, out, GSGNodeKind::ElseIf);
    return;
  }
  const TSNode only = single_non_extra_named_child(alt);
  if (!ts_node_is_null(only) && type_in(spec_.if_types, grammar_type(only))) {
    build_if(only, src, out, GSGNodeKind::ElseIf);
    return;
  }
  GSGNode el;
  el.kind = GSGNodeKind::Else;
  el.loc = loc(alt);
  build_block_children(alt, src, el.children);
  out.emplace_back(std::move(el));
}

GSGNode StmtBuilderBase::build_loop(TSNode n, const string& src,
                                    GSGNodeKind kind,
                                    const TypeList& header_fields) {
  GSGNode g;
  g.kind = kind;
  g.loc = loc(n);
  for (string_view f : header_fields) push_header(g, child_field(n, f), src);
  build_statement(child_field(n, "body"), src, g.children);
  return g;
}

void StmtBuilderBase::build_switch(TSNode n, const string& src,
                                   std::vector<GSGNode>& out) {
  GSGNode sw;
  sw.kind = GSGNodeKind::Switch;
  sw.loc = loc(n);
  push_header(sw, child_field(n, spec_.switch_header_field), src);
  TSNode body = child_field(n, "body");
  uint32_t cn = ts_node_is_null(body) ? 0 : ts_node_named_child_count(body);
  for (uint32_t j = 0; j < cn; ++j) {
    TSNode cc = ts_node_named_child(body, j);
    GSGNode cs;
    cs.kind = GSGNodeKind::Case;
    cs.loc = loc(cc);
    if (type_in(spec_.case_types, grammar_type(cc))) {
      TSNode value = child_field(cc, "value");
      push_header(cs, value, src);
      uint32_t cm = ts_node_named_child_count(cc);
      for (uint32_t i = 0; i < cm; ++i) {
        TSNode ch = ts_node_named_child(cc, i);
        if (!ts_node_eq(ch, value)) build_statement(ch, src, cs.children);
      }
    } else {
      build_statement(cc, src, cs.children);
    }
    sw.children.emplace_back(std::move(cs));
  }
  out.emplace_back(std::move(sw));
}

void StmtBuilderBase::build_try(TSNode n, const string& src,
                                std::vector<GSGNode>& out) {
  GSGNode tr;
  tr.kind = GSGNodeKind::Try;
  tr.loc = loc(n);
  build_block_children(child_field(n, "body"), src, tr.children);
  out.emplace_back(std::move(tr));
  uint32_t cn = ts_node_named_child_count(n);
  for (uint32_t j = 0; j < cn; ++j) {
    TSNode cc = ts_node_named_child(n, j);
    string ty = grammar_type(cc);
    GSGNode c;
    if (type_in(spec_.catch_types, ty))
      c.kind = GSGNodeKind::Catch;
    else if (type_in(spec_.finally_types, ty))
      c.kind = GSGNodeKind::Finally;
    else
      continue;
    c.loc = loc(cc);
    build_block_children(child_field(cc, "body"), src, c.children);
    out.emplace_back(std::move(c));
  }
}
