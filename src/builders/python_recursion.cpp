#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "../../include/builders/python_gsg_builder.h"
#include "../../include/recursion.h"

namespace {

using std::string;
using std::string_view;

constexpr uint32_t kUnordered = std::numeric_limits<uint32_t>::max();
constexpr int kNone = -1;
constexpr int kModule = 0;

enum class ScopeKind : uint8_t {
  Module,
  Function,
  Lambda,
  Comprehension,
  Class,
  TypeParams
};
enum class BindKind : uint8_t { Def, Class, Other, Declaration, Delete };

struct Binding {
  BindKind kind;
  uint32_t pos;
  int id;
  uint32_t block;
  uint32_t at;
};

struct Range {
  uint32_t start;
  uint32_t end;

  [[nodiscard]] bool contains(uint32_t x) const {
    return start <= x && x < end;
  }
};

struct Flow {
  std::vector<TSNode> loops;
  std::vector<std::vector<Range>> branches;
  std::vector<Range> guards;
  std::vector<std::pair<Range, std::vector<Range>>> handlers;
};

struct Span {
  uint32_t start;
  uint32_t end;
  uint32_t bound;
};

struct Scope {
  ScopeKind kind;
  int parent;
  int def{kNone};
  std::unordered_map<string, std::vector<Binding>> names;
  std::unordered_set<string> globals;
  std::unordered_set<string> nonlocals;
  bool star{false};
  Flow flow;
};

struct Def {
  uint32_t start;
  Span span{};
  int cls{kNone};
  string receiver;
};

struct ClassInfo {
  uint32_t start;
  uint32_t end;
  uint32_t bound;
  int body_scope;
  std::unordered_map<string, std::vector<int>> methods;
};

struct Call {
  int owner;
  int scope;
  uint32_t pos;
  TSNode node;
};

string_view type_of(TSNode n) { return ts_node_type(n); }

TSNode field(TSNode n, string_view name) {
  return ts_node_child_by_field_name(n, name.data(), name.size());
}

bool is_comprehension(string_view t) {
  return t == "list_comprehension" || t == "set_comprehension" ||
         t == "dictionary_comprehension" || t == "generator_expression";
}

Range range_of(TSNode n) {
  return {.start = ts_node_start_byte(n), .end = ts_node_end_byte(n)};
}

std::vector<TSNode> statements(TSNode block) {
  std::vector<TSNode> out;
  if (ts_node_is_null(block)) return out;
  uint32_t n = ts_node_named_child_count(block);
  for (uint32_t i = 0; i < n; ++i) {
    TSNode ch = ts_node_named_child(block, i);
    if (type_of(ch) != "comment") out.push_back(ch);
  }
  return out;
}

std::optional<Range> suite_range(TSNode block) {
  const std::vector<TSNode> stmts = statements(block);
  if (stmts.empty()) return std::nullopt;
  return Range{.start = ts_node_start_byte(stmts.front()),
               .end = ts_node_end_byte(stmts.back())};
}

uint32_t bound_of(TSNode body, uint32_t fallback) {
  const std::vector<TSNode> stmts = statements(body);
  return stmts.empty() ? fallback : ts_node_start_byte(stmts.front());
}

std::optional<std::size_t> position(const std::vector<TSNode>& suite,
                                    uint32_t offset) {
  for (std::size_t i = 0; i < suite.size(); ++i)
    if (range_of(suite[i]).contains(offset)) return i;
  return std::nullopt;
}

bool repeats(TSNode loop, uint32_t offset) {
  const std::optional<Range> body = suite_range(field(loop, "body"));
  if (body && body->contains(offset)) return true;
  TSNode head =
    field(loop, type_of(loop) == "for_statement" ? "left" : "condition");
  return !ts_node_is_null(head) && range_of(head).contains(offset);
}

std::optional<std::size_t> branch_of(const std::vector<Range>& branches,
                                     uint32_t offset) {
  for (std::size_t i = 0; i < branches.size(); ++i)
    if (branches[i].contains(offset)) return i;
  return std::nullopt;
}

struct Branch {
  TSNode clause;
  TSNode suite;
};

std::vector<Branch> branches_of(TSNode statement) {
  std::vector<Branch> out;
  string_view t = type_of(statement);
  if (t == "if_statement") {
    out.push_back(
      {.clause = TSNode{}, .suite = field(statement, "consequence")});
    uint32_t n = ts_node_named_child_count(statement);
    for (uint32_t i = 0; i < n; ++i) {
      TSNode ch = ts_node_named_child(statement, i);
      if (type_of(ch) == "elif_clause")
        out.push_back({.clause = ch, .suite = field(ch, "consequence")});
      else if (type_of(ch) == "else_clause")
        out.push_back({.clause = ch, .suite = field(ch, "body")});
    }
  } else if (t == "match_statement") {
    TSNode body = field(statement, "body");
    uint32_t n = ts_node_named_child_count(body);
    for (uint32_t i = 0; i < n; ++i) {
      TSNode ch = ts_node_named_child(body, i);
      if (type_of(ch) == "case_clause")
        out.push_back({.clause = ch, .suite = field(ch, "consequence")});
    }
  }
  return out;
}

std::vector<Range> branch_ranges(TSNode statement) {
  std::vector<Range> ranges;
  for (const Branch& b : branches_of(statement)) {
    if (!ts_node_is_null(b.clause))
      ranges.push_back(range_of(b.clause));
    else if (const std::optional<Range> body = suite_range(b.suite))
      ranges.push_back(*body);
  }
  return ranges;
}

std::vector<Range> handler_ranges(TSNode n) {
  std::vector<Range> ranges;
  const uint32_t count = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < count; ++i) {
    TSNode child = ts_node_named_child(n, i);
    if (type_of(child) == "except_clause" ||
        type_of(child) == "except_group_clause")
      ranges.push_back(range_of(child));
  }
  return ranges;
}

void record_try_flow(TSNode n, Flow& flow) {
  const std::optional<Range> body = suite_range(field(n, "body"));
  if (!body) return;
  flow.guards.push_back(*body);
  flow.handlers.emplace_back(*body, handler_ranges(n));
}

void record_with_flow(TSNode n, Flow& flow) {
  if (const std::optional<Range> body = suite_range(field(n, "body")))
    flow.guards.push_back(*body);
}

std::optional<std::vector<TSNode>> shared_branch(TSNode statement,
                                                 uint32_t start) {
  for (const Branch& b : branches_of(statement)) {
    const std::optional<Range> r = suite_range(b.suite);
    if (r && r->contains(start)) return statements(b.suite);
  }
  return std::nullopt;
}

bool ends_pass(TSNode statement) {
  std::vector<TSNode> stack{statement};
  while (!stack.empty()) {
    TSNode cur = stack.back();
    stack.pop_back();
    if (ts_node_is_null(cur)) continue;
    string_view t = type_of(cur);
    if (t == "break_statement" || t == "continue_statement") return true;
    if (t == "for_statement" || t == "while_statement") {
      stack.push_back(field(cur, "alternative"));
    } else if (t != "function_definition" && t != "class_definition" &&
               t != "decorated_definition") {
      for (uint32_t i = ts_node_named_child_count(cur); i > 0; --i)
        stack.push_back(ts_node_named_child(cur, i - 1));
    }
  }
  return false;
}

struct Level {
  std::vector<TSNode> suite;
  std::size_t def_index;
  std::optional<std::size_t> last_end;
};

/**
 * nullopt when a `try` or `with` around the loop can catch an exception raised
 * mid-pass: the next pass may then never reach the definition.
 */
std::optional<std::vector<Level>> pass_levels(const Flow& flow, TSNode loop,
                                              uint32_t start) {
  const uint32_t loop_start = ts_node_start_byte(loop);
  if (std::ranges::any_of(
        flow.guards, [&](const Range& g) { return g.contains(loop_start); }))
    return std::nullopt;
  std::vector<TSNode> suite = statements(field(loop, "body"));
  std::vector<Level> levels;
  while (true) {
    const std::optional<std::size_t> def_index = position(suite, start);
    if (!def_index) return std::nullopt;
    std::optional<std::size_t> last_end;
    for (std::size_t i = *def_index; i > 0; --i) {
      if (ends_pass(suite[i - 1])) {
        last_end = i - 1;
        break;
      }
    }
    TSNode statement = suite[*def_index];
    levels.push_back(
      {.suite = suite, .def_index = *def_index, .last_end = last_end});
    if (ts_node_start_byte(statement) == start) return levels;
    std::optional<std::vector<TSNode>> next = shared_branch(statement, start);
    if (!next) return std::nullopt;
    suite = std::move(*next);
  }
}

bool target_contains(TSNode loop, uint32_t at) {
  const TSNode target = field(loop, "left");
  return type_of(loop) == "for_statement" && !ts_node_is_null(target) &&
         range_of(target).contains(at);
}

std::optional<bool> level_outcome(const Level& level, uint32_t at,
                                  std::size_t depth, std::size_t last) {
  const std::optional<std::size_t> index = position(level.suite, at);
  if (!index) return std::optional<bool>{false};
  if (*index == level.def_index) {
    if (depth == last) return std::optional<bool>{true};
    return std::nullopt;
  }
  if (*index > level.def_index || depth != last)
    return std::optional<bool>{false};
  return std::optional<bool>{!level.last_end || *level.last_end < *index};
}

/**
 * A `break` or `continue` between the binding and the definition can end a
 * pass after the binding ran, so the binding becomes the name's final value.
 */
bool runs_in_order(TSNode loop, const std::vector<Level>& levels, uint32_t at) {
  const bool prior = target_contains(loop, at);
  const std::size_t last = levels.size() - 1;
  for (std::size_t depth = 0; depth < levels.size(); ++depth) {
    const Level& level = levels[depth];
    if (prior && depth == 0) return depth == last && !level.last_end;
    const std::optional<bool> outcome = level_outcome(level, at, depth, last);
    if (outcome) return *outcome;
  }
  return false;
}

/** Ported from the reference implementation `recursion.rs` (`Binder`). */
class Binder {
 public:
  /**
   * A handler binding is excluded only when the definition ends the `try`
   * body: a statement after it could raise and run the handler after the
   * definition bound the name.
   */
  Binder(const Flow* flow, const Span& span) : flow_(flow), bound_(span.bound) {
    if (!flow) return;
    for (TSNode loop : flow->loops)
      if (repeats(loop, span.start))
        loops_.emplace_back(loop, pass_levels(*flow, loop, span.start));
    for (const auto& branches : flow->branches)
      if (auto own = branch_of(branches, span.start))
        branches_.emplace_back(*own, &branches);
    for (const auto& [body, handlers] : flow->handlers)
      if (body.contains(span.start) && span.end == body.end)
        handlers_.push_back(&handlers);
  }

  [[nodiscard]] bool binds_before(uint32_t at) const {
    if (!flow_) return at <= bound_;
    const Loop* innermost = nullptr;
    for (const auto& loop : loops_) {
      if (!repeats(loop.first, at)) continue;
      if (!innermost || length(loop.first) < length(innermost->first))
        innermost = &loop;
    }
    if (at > bound_ && !excludes(at)) return false;
    return !innermost ||
           (innermost->second &&
            runs_in_order(innermost->first, *innermost->second, at));
  }

 private:
  using Loop = std::pair<TSNode, std::optional<std::vector<Level>>>;

  const Flow* flow_;
  uint32_t bound_;
  std::vector<Loop> loops_;
  std::vector<std::pair<std::size_t, const std::vector<Range>*>> branches_;
  std::vector<const std::vector<Range>*> handlers_;

  static uint32_t length(TSNode n) {
    return ts_node_end_byte(n) - ts_node_start_byte(n);
  }

  [[nodiscard]] bool excludes(uint32_t at) const {
    for (const auto& [own, branches] : branches_) {
      const std::optional<std::size_t> b = branch_of(*branches, at);
      if (b && *b != own) return true;
    }
    for (const auto* handlers : handlers_)
      for (const Range& h : *handlers)
        if (h.contains(at)) return true;
    return false;
  }
};

Binder binder(const Scope& sc, const Span& span) {
  const bool ordered =
    sc.kind == ScopeKind::Module || sc.kind == ScopeKind::Function;
  return {ordered ? &sc.flow : nullptr, span};
}

const Binding* last_binding_before(const std::vector<Binding>& bindings,
                                   uint32_t pos) {
  const Binding* last = nullptr;
  for (const auto& binding : bindings)
    if (binding.kind != BindKind::Declaration && binding.pos < pos)
      last = &binding;
  return last;
}

std::unordered_map<uint32_t, uint32_t> last_defs_by_block(
  const std::vector<Binding>& bindings) {
  std::unordered_map<uint32_t, uint32_t> last_def_in_block;
  for (const Binding& b : bindings) {
    if (b.kind != BindKind::Def) continue;
    auto& d = last_def_in_block[b.block];
    d = std::max(d, b.pos);
  }
  return last_def_in_block;
}

bool def_is_final_in_block(
  const Binding& binding,
  const std::unordered_map<uint32_t, uint32_t>& last_def_in_block) {
  if (binding.kind != BindKind::Def) return false;
  const auto it = last_def_in_block.find(binding.block);
  return it != last_def_in_block.end() && binding.pos == it->second;
}

bool scope_has_searchable_names(const Scope& sc, const string& name) {
  return !sc.star && sc.kind != ScopeKind::TypeParams &&
         sc.names.contains(name);
}

void push_capture_children(TSNode cur, string_view t,
                           std::vector<TSNode>& stack) {
  const uint32_t first = t == "class_pattern" || t == "keyword_pattern" ? 1 : 0;
  for (uint32_t i = ts_node_named_child_count(cur); i > first; --i)
    stack.push_back(ts_node_named_child(cur, i - 1));
}

bool all_bindings_reachable(const Binder& by,
                            const std::vector<Binding>& bindings) {
  for (const Binding& o : bindings) {
    if (o.kind != BindKind::Def && o.kind != BindKind::Declaration &&
        !by.binds_before(o.at))
      return false;
  }
  return true;
}

enum class WalkSpecialKind : uint8_t {
  None,
  Block,
  DecoratedDefinition,
  FunctionDefinition,
  ClassDefinition,
  Assignment,
  AugmentedAssignment,
  NamedExpression,
  ForStatement,
  AsPattern,
  ExceptClause,
  Import,
  DeleteStatement,
  GlobalOrNonlocal,
  TypeAlias,
  CaseClause
};

struct WalkSpecialEntry {
  string_view type;
  WalkSpecialKind kind;
};

WalkSpecialKind walk_special_kind(string_view t) {
  static constexpr std::array<WalkSpecialEntry, 18> entries = {{
    {.type = "block", .kind = WalkSpecialKind::Block},
    {.type = "module", .kind = WalkSpecialKind::Block},
    {.type = "decorated_definition",
     .kind = WalkSpecialKind::DecoratedDefinition},
    {.type = "function_definition",
     .kind = WalkSpecialKind::FunctionDefinition},
    {.type = "class_definition", .kind = WalkSpecialKind::ClassDefinition},
    {.type = "assignment", .kind = WalkSpecialKind::Assignment},
    {.type = "augmented_assignment",
     .kind = WalkSpecialKind::AugmentedAssignment},
    {.type = "named_expression", .kind = WalkSpecialKind::NamedExpression},
    {.type = "for_statement", .kind = WalkSpecialKind::ForStatement},
    {.type = "as_pattern", .kind = WalkSpecialKind::AsPattern},
    {.type = "except_clause", .kind = WalkSpecialKind::ExceptClause},
    {.type = "import_statement", .kind = WalkSpecialKind::Import},
    {.type = "import_from_statement", .kind = WalkSpecialKind::Import},
    {.type = "delete_statement", .kind = WalkSpecialKind::DeleteStatement},
    {.type = "global_statement", .kind = WalkSpecialKind::GlobalOrNonlocal},
    {.type = "nonlocal_statement", .kind = WalkSpecialKind::GlobalOrNonlocal},
    {.type = "type_alias_statement", .kind = WalkSpecialKind::TypeAlias},
    {.type = "case_clause", .kind = WalkSpecialKind::CaseClause},
  }};
  for (const WalkSpecialEntry& entry : entries)
    if (entry.type == t) return entry.kind;
  return WalkSpecialKind::None;
}

class Resolver {
 public:
  explicit Resolver(const string& src) : src_(src) {}

  std::vector<RecursiveDef> run(TSNode root) {
    scopes_.push_back(Scope{.kind = ScopeKind::Module, .parent = kNone});
    walk(root, kModule, kNone, ts_node_start_byte(root));
    for (const auto& [scope, name] : pending_nonlocals_) {
      for (int s = scopes_[scope].parent; s != kNone; s = scopes_[s].parent) {
        auto it = scopes_[s].names.find(name);
        if (scopes_[s].kind == ScopeKind::Function &&
            it != scopes_[s].names.end()) {
          it->second.push_back({.kind = BindKind::Other,
                                .pos = kUnordered,
                                .id = kNone,
                                .block = 0,
                                .at = kUnordered});
          break;
        }
      }
    }
    std::vector<std::vector<CallEdge>> edges(defs_.size());
    std::ranges::stable_sort(calls_, {}, &Call::pos);
    for (const auto& c : calls_)
      for (int callee : callees(c))
        edges[c.owner].push_back({.callee = static_cast<std::size_t>(callee),
                                  .call = PythonGSGBuilder::loc(c.node)});
    std::vector<uint32_t> starts;
    starts.reserve(defs_.size());
    for (const auto& d : defs_) starts.push_back(d.start);
    return recursive_defs_from_graph(starts, edges);
  }

 private:
  const string& src_;
  std::vector<Scope> scopes_;
  std::vector<Def> defs_;
  std::vector<ClassInfo> classes_;
  std::vector<Call> calls_;
  std::vector<std::pair<int, string>> pending_nonlocals_;
  mutable std::map<std::pair<int, string>, std::vector<int>> defs_cache_;

  string text(TSNode n) const {
    const uint32_t a = ts_node_start_byte(n);
    return src_.substr(a, ts_node_end_byte(n) - a);
  }

  int new_scope(ScopeKind kind, int parent, int def = kNone) {
    scopes_.push_back(Scope{.kind = kind, .parent = parent, .def = def});
    return static_cast<int>(scopes_.size()) - 1;
  }

  void bind(int scope, TSNode node, BindKind kind, uint32_t pos, uint32_t block,
            int id = kNone) {
    const string name = text(node);
    Scope& sc = scopes_[scope];
    if (sc.globals.contains(name)) {
      scopes_[kModule].names[name].push_back({.kind = BindKind::Other,
                                              .pos = kUnordered,
                                              .id = kNone,
                                              .block = 0,
                                              .at = kUnordered});
      return;
    }
    if (sc.nonlocals.contains(name)) {
      pending_nonlocals_.emplace_back(scope, name);
      return;
    }
    sc.names[name].push_back({.kind = kind,
                              .pos = pos,
                              .id = id,
                              .block = block,
                              .at = ts_node_start_byte(node)});
  }

  void record_flow(TSNode n, int scope) {
    Scope& sc = scopes_[scope];
    if (sc.kind != ScopeKind::Module && sc.kind != ScopeKind::Function) return;
    Flow& flow = sc.flow;
    const string_view t = type_of(n);
    if (t == "for_statement" || t == "while_statement") {
      flow.loops.push_back(n);
      return;
    }
    if (t == "if_statement" || t == "match_statement") {
      flow.branches.push_back(branch_ranges(n));
      return;
    }
    if (t == "try_statement") {
      record_try_flow(n, flow);
      return;
    }
    if (t == "with_statement") record_with_flow(n, flow);
  }

  void bind_targets(TSNode target, int scope, uint32_t pos, uint32_t block,
                    BindKind kind, int owner) {
    std::vector<TSNode> stack{target};
    while (!stack.empty()) {
      TSNode cur = stack.back();
      stack.pop_back();
      if (ts_node_is_null(cur)) continue;
      string_view t = type_of(cur);
      if (t == "identifier") {
        bind(scope, cur, kind, pos, block);
      } else if (t == "attribute" || t == "subscript") {
        walk(cur, scope, owner, block);
      } else {
        for (uint32_t i = ts_node_named_child_count(cur); i > 0; --i)
          stack.push_back(ts_node_named_child(cur, i - 1));
      }
    }
  }

  void bind_dotted_capture(TSNode cur, int scope, uint32_t pos,
                           uint32_t block) {
    if (ts_node_named_child_count(cur) == 1)
      bind(scope, cur, BindKind::Other, pos, block);
  }

  void bind_capture_node(TSNode cur, int scope, uint32_t pos, uint32_t block,
                         int owner, std::vector<TSNode>& stack) {
    const string_view t = type_of(cur);
    if (t == "dotted_name") {
      bind_dotted_capture(cur, scope, pos, block);
      return;
    }
    if (t == "splat_pattern" || t == "as_pattern_target") {
      bind_targets(cur, scope, pos, block, BindKind::Other, owner);
      return;
    }
    push_capture_children(cur, t, stack);
  }

  void bind_captures(TSNode pattern, int scope, uint32_t pos, uint32_t block,
                     int owner) {
    std::vector<TSNode> stack{pattern};
    while (!stack.empty()) {
      TSNode cur = stack.back();
      stack.pop_back();
      if (!ts_node_is_null(cur))
        bind_capture_node(cur, scope, pos, block, owner, stack);
    }
  }

  void bind_type_params(TSNode params, int scope, uint32_t pos) {
    if (ts_node_is_null(params)) return;
    uint32_t n = ts_node_named_child_count(params);
    for (uint32_t i = 0; i < n; ++i) {
      TSNode p = ts_node_named_child(params, i);
      while (!ts_node_is_null(p) && type_of(p) != "identifier" &&
             ts_node_named_child_count(p) > 0)
        p = ts_node_named_child(p, 0);
      if (!ts_node_is_null(p) && type_of(p) == "identifier")
        bind(scope, p, BindKind::Other, pos, 0);
    }
  }

  void bind_params(TSNode params, int scope, int outer, int owner,
                   uint32_t block, string* first) {
    if (ts_node_is_null(params)) return;
    uint32_t n = ts_node_named_child_count(params);
    const uint32_t pos = ts_node_start_byte(params);
    for (uint32_t i = 0; i < n; ++i) {
      TSNode p = ts_node_named_child(params, i);
      string_view t = type_of(p);
      TSNode name = p;
      if (t == "default_parameter" || t == "typed_default_parameter") {
        walk(field(p, "value"), outer, owner, block);
        name = field(p, "name");
      } else if (t == "typed_parameter") {
        name = ts_node_named_child(p, 0);
      }
      if (first && i == 0 && type_of(name) == "identifier") *first = text(name);
      bind_targets(name, scope, pos, block, BindKind::Other, owner);
    }
  }

  static bool is_staticmethod(TSNode decorated, const string& src) {
    if (ts_node_is_null(decorated)) return false;
    uint32_t n = ts_node_named_child_count(decorated);
    for (uint32_t i = 0; i < n; ++i) {
      TSNode d = ts_node_named_child(decorated, i);
      if (type_of(d) != "decorator" || ts_node_named_child_count(d) == 0)
        continue;
      TSNode e = ts_node_named_child(d, 0);
      if (type_of(e) == "attribute") e = field(e, "attribute");
      if (type_of(e) != "identifier") continue;
      const uint32_t a = ts_node_start_byte(e);
      if (src.compare(a, ts_node_end_byte(e) - a, "staticmethod") == 0)
        return true;
    }
    return false;
  }

  void walk_def(TSNode def, TSNode decorated, int scope, int owner,
                uint32_t block) {
    const int id = static_cast<int>(defs_.size());
    const TSNode outer = ts_node_is_null(decorated) ? def : decorated;
    defs_.push_back(Def{.start = ts_node_start_byte(def),
                        .span = {.start = ts_node_start_byte(outer),
                                 .end = ts_node_end_byte(outer),
                                 .bound = bound_of(field(def, "body"),
                                                   ts_node_end_byte(outer))}});
    int header = scope;
    TSNode tparams = field(def, "type_parameters");
    if (!ts_node_is_null(tparams)) {
      header = new_scope(ScopeKind::TypeParams, scope);
      bind_type_params(tparams, header, ts_node_start_byte(def));
    }
    const int body = new_scope(ScopeKind::Function, header, id);
    string first;
    bind_params(field(def, "parameters"), body, scope, owner, block, &first);
    if (scopes_[scope].kind == ScopeKind::Class) {
      int c = static_cast<int>(classes_.size()) - 1;
      while (c >= 0 && classes_[c].body_scope != scope) --c;
      defs_[id].cls = c;
      if (!is_staticmethod(decorated, src_)) defs_[id].receiver = first;
      if (c >= 0) classes_[c].methods[text(field(def, "name"))].push_back(id);
    }
    walk(field(def, "body"), body, id, block);
    bind(scope, field(def, "name"), BindKind::Def, ts_node_end_byte(def), block,
         id);
  }

  void walk_class(TSNode cls, TSNode outer_node, int scope, int owner,
                  uint32_t block) {
    int header = scope;
    TSNode tparams = field(cls, "type_parameters");
    if (!ts_node_is_null(tparams)) {
      header = new_scope(ScopeKind::TypeParams, scope);
      bind_type_params(tparams, header, ts_node_start_byte(cls));
    }
    walk(field(cls, "superclasses"), header, owner, block);
    const int body = new_scope(ScopeKind::Class, header);
    const int id = static_cast<int>(classes_.size());
    classes_.push_back(ClassInfo{
      .start = ts_node_start_byte(outer_node),
      .end = ts_node_end_byte(outer_node),
      .bound = bound_of(field(cls, "body"), ts_node_end_byte(outer_node)),
      .body_scope = body});
    walk(field(cls, "body"), body, owner, block);
    bind(scope, field(cls, "name"), BindKind::Class, ts_node_end_byte(cls),
         block, id);
  }

  void push_comprehension(TSNode n, int scope, int owner, uint32_t block,
                          std::vector<std::pair<TSNode, int>>& stack) {
    const int inner = new_scope(ScopeKind::Comprehension, scope);
    std::vector<std::pair<TSNode, int>> parts;
    bool first = true;
    uint32_t m = ts_node_named_child_count(n);
    for (uint32_t i = 0; i < m; ++i) {
      TSNode ch = ts_node_named_child(n, i);
      if (type_of(ch) != "for_in_clause") continue;
      parts.emplace_back(field(ch, "right"), first ? scope : inner);
      first = false;
      bind_targets(field(ch, "left"), inner, 0, block, BindKind::Other, owner);
    }
    for (uint32_t i = 0; i < m; ++i) {
      TSNode ch = ts_node_named_child(n, i);
      if (type_of(ch) != "for_in_clause") parts.emplace_back(ch, inner);
    }
    stack.insert(stack.end(), parts.rbegin(), parts.rend());
  }

  int walrus_scope(int scope) const {
    while (scopes_[scope].kind == ScopeKind::Comprehension)
      scope = scopes_[scope].parent;
    return scope;
  }

  void walk_children(TSNode n, int scope, int owner, uint32_t block) {
    uint32_t m = ts_node_named_child_count(n);
    for (uint32_t i = 0; i < m; ++i)
      walk(ts_node_named_child(n, i), scope, owner, block);
  }

  void walk_import(TSNode n, int scope, uint32_t block) {
    const uint32_t pos = ts_node_end_byte(n);
    TSNode module = field(n, "module_name");
    uint32_t m = ts_node_named_child_count(n);
    for (uint32_t i = 0; i < m; ++i) {
      TSNode ch = ts_node_named_child(n, i);
      if (!ts_node_is_null(module) && ts_node_eq(ch, module)) continue;
      string_view t = type_of(ch);
      if (t == "wildcard_import") {
        scopes_[scope].star = true;
      } else if (t == "aliased_import") {
        bind(scope, field(ch, "alias"), BindKind::Other, pos, block);
      } else if (t == "dotted_name" && ts_node_named_child_count(ch) > 0) {
        bind(scope, ts_node_named_child(ch, 0), BindKind::Other, pos, block);
      }
    }
  }

  void walk_except(TSNode n, int scope, int owner, uint32_t block) {
    bool after_as = false;
    uint32_t m = ts_node_child_count(n);
    for (uint32_t i = 0; i < m; ++i) {
      TSNode ch = ts_node_child(n, i);
      if (!ts_node_is_named(ch)) {
        after_as = after_as || type_of(ch) == "as";
        continue;
      }
      if (after_as && type_of(ch) == "identifier") {
        bind(scope, ch, BindKind::Other, ts_node_end_byte(ch), block);
        after_as = false;
        continue;
      }
      walk(ch, scope, owner, block);
    }
  }

  void walk(TSNode n, int scope, int owner, uint32_t block) {
    std::vector<std::pair<TSNode, int>> stack{{n, scope}};
    while (!stack.empty()) {
      auto [cur, cur_scope] = stack.back();
      stack.pop_back();
      if (ts_node_is_null(cur)) continue;
      if (type_of(cur) == "lambda") {
        const int inner = new_scope(ScopeKind::Lambda, cur_scope);
        bind_params(field(cur, "parameters"), inner, cur_scope, owner, block,
                    nullptr);
        stack.emplace_back(field(cur, "body"), inner);
        continue;
      }
      if (is_comprehension(type_of(cur))) {
        push_comprehension(cur, cur_scope, owner, block, stack);
        continue;
      }
      record_flow(cur, cur_scope);
      if (walk_special(cur, cur_scope, owner, block)) continue;
      if (type_of(cur) == "call" && owner != kNone)
        calls_.push_back({.owner = owner,
                          .scope = cur_scope,
                          .pos = ts_node_start_byte(cur),
                          .node = cur});
      for (uint32_t i = ts_node_named_child_count(cur); i > 0; --i)
        stack.emplace_back(ts_node_named_child(cur, i - 1), cur_scope);
    }
  }

  void walk_decorated_special(TSNode n, int scope, int owner, uint32_t block) {
    const TSNode def = field(n, "definition");
    const uint32_t m = ts_node_named_child_count(n);
    for (uint32_t i = 0; i < m; ++i) {
      TSNode ch = ts_node_named_child(n, i);
      if (type_of(ch) == "decorator") walk(ch, scope, owner, block);
    }
    if (type_of(def) == "class_definition")
      walk_class(def, n, scope, owner, block);
    else
      walk_def(def, n, scope, owner, block);
  }

  void walk_assignment_special(TSNode n, int scope, int owner, uint32_t block) {
    walk(field(n, "right"), scope, owner, block);
    const BindKind kind = ts_node_is_null(field(n, "right"))
                            ? BindKind::Declaration
                            : BindKind::Other;
    bind_targets(field(n, "left"), scope, ts_node_end_byte(n), block, kind,
                 owner);
  }

  void walk_augmented_special(TSNode n, int scope, int owner, uint32_t block) {
    walk(field(n, "right"), scope, owner, block);
    bind_targets(field(n, "left"), scope, ts_node_end_byte(n), block,
                 BindKind::Other, owner);
  }

  void walk_named_special(TSNode n, int scope, int owner, uint32_t block) {
    walk(field(n, "value"), scope, owner, block);
    bind_targets(field(n, "name"), walrus_scope(scope), ts_node_end_byte(n),
                 block, BindKind::Other, owner);
  }

  void walk_for_special(TSNode n, int scope, int owner, uint32_t block) {
    walk(field(n, "right"), scope, owner, block);
    const TSNode left = field(n, "left");
    bind_targets(left, scope, ts_node_end_byte(left), block, BindKind::Other,
                 owner);
    walk(field(n, "body"), scope, owner, block);
    walk(field(n, "alternative"), scope, owner, block);
  }

  void walk_as_pattern_special(TSNode n, int scope, int owner, uint32_t block) {
    walk(ts_node_named_child(n, 0), scope, owner, block);
    bind_targets(field(n, "alias"), scope, ts_node_end_byte(n), block,
                 BindKind::Other, owner);
  }

  void walk_delete_special(TSNode n, int scope, int owner, uint32_t block) {
    bind_targets(ts_node_named_child(n, 0), scope, ts_node_end_byte(n), block,
                 BindKind::Delete, owner);
  }

  void add_scope_names(TSNode n, std::unordered_set<string>& names) {
    const uint32_t m = ts_node_named_child_count(n);
    for (uint32_t i = 0; i < m; ++i)
      names.insert(text(ts_node_named_child(n, i)));
  }

  void walk_global_special(TSNode n, int scope) {
    std::unordered_set<string>& names = type_of(n) == "global_statement"
                                          ? scopes_[scope].globals
                                          : scopes_[scope].nonlocals;
    add_scope_names(n, names);
  }

  void walk_type_alias_special(TSNode n, int scope, uint32_t block) {
    TSNode name = ts_node_named_child(n, 0);
    while (!ts_node_is_null(name) && type_of(name) != "identifier" &&
           ts_node_named_child_count(name) > 0)
      name = ts_node_named_child(name, 0);
    if (!ts_node_is_null(name) && type_of(name) == "identifier")
      bind(scope, name, BindKind::Other, ts_node_end_byte(n), block);
  }

  void walk_case_clause_special(TSNode n, int scope, int owner,
                                uint32_t block) {
    const uint32_t m = ts_node_named_child_count(n);
    for (uint32_t i = 0; i < m; ++i) {
      TSNode ch = ts_node_named_child(n, i);
      if (type_of(ch) == "case_pattern")
        bind_captures(ch, scope, ts_node_end_byte(ch), block, owner);
      else
        walk(ch, scope, owner, block);
    }
  }

  bool walk_special(TSNode n, int scope, int owner, uint32_t block) {
    switch (walk_special_kind(type_of(n))) {
      case WalkSpecialKind::None:
        return false;
      case WalkSpecialKind::Block:
        walk_children(n, scope, owner, ts_node_start_byte(n));
        return true;
      case WalkSpecialKind::DecoratedDefinition:
        walk_decorated_special(n, scope, owner, block);
        return true;
      case WalkSpecialKind::FunctionDefinition:
        walk_def(n, TSNode{}, scope, owner, block);
        return true;
      case WalkSpecialKind::ClassDefinition:
        walk_class(n, n, scope, owner, block);
        return true;
      case WalkSpecialKind::Assignment:
        walk_assignment_special(n, scope, owner, block);
        return true;
      case WalkSpecialKind::AugmentedAssignment:
        walk_augmented_special(n, scope, owner, block);
        return true;
      case WalkSpecialKind::NamedExpression:
        walk_named_special(n, scope, owner, block);
        return true;
      case WalkSpecialKind::ForStatement:
        walk_for_special(n, scope, owner, block);
        return true;
      case WalkSpecialKind::AsPattern:
        walk_as_pattern_special(n, scope, owner, block);
        return true;
      case WalkSpecialKind::ExceptClause:
        walk_except(n, scope, owner, block);
        return true;
      case WalkSpecialKind::Import:
        walk_import(n, scope, block);
        return true;
      case WalkSpecialKind::DeleteStatement:
        walk_delete_special(n, scope, owner, block);
        return true;
      case WalkSpecialKind::GlobalOrNonlocal:
        walk_global_special(n, scope);
        return true;
      case WalkSpecialKind::TypeAlias:
        walk_type_alias_special(n, scope, block);
        return true;
      case WalkSpecialKind::CaseClause:
        walk_case_clause_special(n, scope, owner, block);
        return true;
    }
    return false;
  }

  int lookup_module_scope(int scope, const Scope& sc,
                          const string& name) const {
    return sc.names.contains(name) && !sc.star ? scope : kNone;
  }

  std::optional<int> lookup_class_scope(int scope, const Scope& sc,
                                        const string& name, uint32_t pos,
                                        bool start) const {
    if (!start) return std::nullopt;
    const auto it = sc.names.find(name);
    if (it == sc.names.end()) return std::nullopt;
    const Binding* last = last_binding_before(it->second, pos);
    if (last && last->kind != BindKind::Delete) return scope;
    return lookup_module(name);
  }

  std::optional<int> lookup_named_scope(int scope, const Scope& sc,
                                        const string& name) const {
    if (sc.globals.contains(name)) return lookup_module(name);
    if (!sc.nonlocals.contains(name) && sc.names.contains(name)) return scope;
    return std::nullopt;
  }

  std::optional<int> lookup_in_scope(int scope, const Scope& sc,
                                     const string& name, uint32_t pos,
                                     bool start) const {
    if (sc.kind == ScopeKind::Class)
      return lookup_class_scope(scope, sc, name, pos, start);
    if (sc.kind == ScopeKind::TypeParams)
      return sc.names.contains(name) ? std::optional<int>{scope} : std::nullopt;
    return lookup_named_scope(scope, sc, name);
  }

  int lookup(int scope, const string& name, uint32_t pos) const {
    bool start = true;
    int s = scope;
    while (s != kNone) {
      const Scope& sc = scopes_[s];
      if (sc.kind == ScopeKind::Module) return lookup_module_scope(s, sc, name);
      if (const std::optional<int> result =
            lookup_in_scope(s, sc, name, pos, start))
        return *result;
      start = false;
      s = sc.parent;
    }
    return kNone;
  }

  int lookup_module(const string& name) const {
    const Scope& m = scopes_[kModule];
    return m.names.contains(name) && !m.star ? kModule : kNone;
  }

  void append_visible_defs(
    const Scope& sc, const std::vector<Binding>& bindings,
    const std::unordered_map<uint32_t, uint32_t>& last_def_in_block,
    std::vector<int>& out) const {
    for (const Binding& b : bindings) {
      if (!def_is_final_in_block(b, last_def_in_block)) continue;
      const Binder by = binder(sc, defs_[b.id].span);
      if (all_bindings_reachable(by, bindings)) out.push_back(b.id);
    }
  }

  const std::vector<int>& defs_of(int scope, const string& name) const {
    const auto key = std::make_pair(scope, name);
    const auto cached = defs_cache_.find(key);
    if (cached != defs_cache_.end()) return cached->second;
    std::vector<int> out;
    const Scope& sc = scopes_[scope];
    if (scope_has_searchable_names(sc, name)) {
      const auto it = sc.names.find(name);
      const auto last = last_defs_by_block(it->second);
      append_visible_defs(sc, it->second, last, out);
    }
    return defs_cache_.emplace(key, std::move(out)).first->second;
  }

  int class_of(int scope, const string& name) const {
    const Scope& sc = scopes_[scope];
    if (sc.star || sc.kind == ScopeKind::TypeParams) return kNone;
    auto it = sc.names.find(name);
    if (it == sc.names.end()) return kNone;
    const Binding* cls = nullptr;
    for (const auto& b : it->second) {
      if (b.kind != BindKind::Class) continue;
      if (cls) return kNone;
      cls = &b;
    }
    if (!cls) return kNone;
    const ClassInfo& k = classes_[cls->id];
    const Binder by =
      binder(sc, {.start = k.start, .end = k.end, .bound = k.bound});
    for (const auto& b : it->second)
      if (b.kind != BindKind::Class && b.kind != BindKind::Declaration &&
          !by.binds_before(b.at))
        return kNone;
    return cls->id;
  }

  bool deferred(int scope, int class_body) const {
    bool under_function = false;
    for (int s = scope; s != kNone; s = scopes_[s].parent) {
      if (s == class_body) return under_function;
      under_function = under_function ||
                       scopes_[s].kind == ScopeKind::Function ||
                       scopes_[s].kind == ScopeKind::Lambda;
    }
    return false;
  }

  std::vector<int> methods(int cls, const string& name) const {
    auto it = classes_[cls].methods.find(name);
    return it == classes_[cls].methods.end() ? std::vector<int>{} : it->second;
  }

  std::vector<int> callees(const Call& c) const {
    TSNode fn = field(c.node, "function");
    if (type_of(fn) == "identifier") {
      const string name = text(fn);
      const int s = lookup(c.scope, name, c.pos);
      return s == kNone ? std::vector<int>{} : defs_of(s, name);
    }
    if (type_of(fn) != "attribute") return {};
    TSNode obj = field(fn, "object");
    if (type_of(obj) != "identifier") return {};
    const string recv = text(obj);
    const string attr = text(field(fn, "attribute"));
    const int s = lookup(c.scope, recv, c.pos);
    if (s == kNone) return {};
    const Scope& sc = scopes_[s];
    if (sc.kind == ScopeKind::Function && sc.def != kNone) {
      const Def& d = defs_[sc.def];
      if (d.cls != kNone && d.receiver == recv && sc.names.at(recv).size() == 1)
        return methods(d.cls, attr);
    }
    const int cls = class_of(s, recv);
    if (cls == kNone) return {};
    const ClassInfo& k = classes_[cls];
    if (c.pos >= k.start && c.pos < k.end && !deferred(c.scope, k.body_scope))
      return {};
    return methods(cls, attr);
  }
};

}  // namespace

std::vector<RecursiveDef> PythonGSGBuilder::recursive_defs(TSNode root,
                                                           const string& src) {
  return Resolver(src).run(root);
}
