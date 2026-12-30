#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../../include/builders/rust_gsg_builder.h"
#include "../../include/recursion.h"

namespace {

using std::string;
using std::string_view;

constexpr int kNone = -1;

string t(TSNode n) { return {ts_node_type(n)}; }

TSNode field(TSNode n, string_view name) {
  if (ts_node_is_null(n)) return n;
  return ts_node_child_by_field_name(n, name.data(),
                                     static_cast<uint32_t>(name.size()));
}

string text(const string& src, TSNode n) {
  if (ts_node_is_null(n)) return {};
  const uint32_t a = ts_node_start_byte(n);
  return src.substr(a, ts_node_end_byte(n) - a);
}

TSNode first_named_child(TSNode n) {
  const uint32_t m = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < m; ++i) {
    TSNode ch = ts_node_named_child(n, i);
    if (!ts_node_is_extra(ch)) return ch;
  }
  return TSNode{};
}

string join_path(const string& base, const string& tail) {
  if (base.empty()) return tail;
  if (tail.empty()) return base;
  return base + "::" + tail;
}

bool is_binding_container_pattern(string_view ty) {
  return ty == "mut_pattern" || ty == "ref_pattern" ||
         ty == "reference_pattern" || ty == "tuple_pattern" ||
         ty == "slice_pattern" || ty == "or_pattern" ||
         ty == "captured_pattern" || ty == "struct_pattern" ||
         ty == "tuple_struct_pattern" || ty == "generic_pattern" ||
         ty == "match_pattern" || ty == "field_pattern";
}

struct LocalBinding {
  uint32_t from{0};
  bool other{false};
  int def{kNone};
};

struct Scope {
  int parent{kNone};
  uint32_t start{0};
  std::unordered_map<string, std::vector<LocalBinding>> names;
};

struct Def {
  uint32_t start{0};
  string self_key;
};

struct Call {
  int owner{kNone};
  int scope{kNone};
  uint32_t pos{0};
  string module;
  TSNode node{};
};

class Resolver {
 public:
  explicit Resolver(const string& src) : src_(src) {}

  std::vector<RecursiveDef> run(TSNode root) {
    scopes_.push_back(Scope{.parent = kNone, .start = 0});
    module_scopes_[""] = 0;
    walk_scope(root, 0, kNone, "", "");
    build_edges();
    return recursive_defs_from_graph(starts_, edges_);
  }

 private:
  const string& src_;
  std::vector<Scope> scopes_;
  std::vector<Def> defs_;
  std::vector<Call> calls_;
  std::unordered_map<string, int> module_scopes_;
  std::unordered_map<string, std::unordered_map<string, std::vector<int>>>
    type_methods_;
  std::vector<uint32_t> starts_;
  std::vector<std::vector<CallEdge>> edges_;

  int new_scope(int parent, uint32_t start) {
    const int id = static_cast<int>(scopes_.size());
    scopes_.push_back(Scope{.parent = parent, .start = start});
    return id;
  }

  void bind_other(int scope, const string& name, uint32_t from) {
    scopes_[scope].names[name].push_back(
      LocalBinding{.from = from, .other = true});
  }

  void bind_def(int scope, const string& name, int def, uint32_t from) {
    scopes_[scope].names[name].push_back(
      LocalBinding{.from = from, .def = def});
  }

  void walk_scope(TSNode n, int scope, int owner, const string& module,
                  const string& self_key) {
    if (ts_node_is_null(n)) return;
    const uint32_t m = ts_node_named_child_count(n);
    for (uint32_t i = 0; i < m; ++i)
      walk_node(ts_node_named_child(n, i), scope, owner, module, self_key);
  }

  void walk_node(TSNode n, int scope, int owner, const string& module,
                 const string& self_key) {
    if (ts_node_is_extra(n)) return;
    const string ty = t(n);
    if (try_walk_item(n, ty, scope, owner, module, self_key)) return;
    if (try_walk_binding(n, ty, scope, owner, module, self_key)) return;
    if (ty == "call_expression" && owner != kNone) {
      calls_.push_back(Call{.owner = owner,
                            .scope = scope,
                            .pos = ts_node_start_byte(n),
                            .module = module,
                            .node = n});
    }
    walk_scope(n, scope, owner, module, self_key);
  }

  bool try_walk_item(TSNode n, const string& ty, int scope, int owner,
                     const string& module, const string& self_key) {
    if (ty == "function_item") {
      walk_function(n, scope, module, self_key);
      return true;
    }
    if (ty == "mod_item") {
      walk_mod(n, scope, owner, module);
      return true;
    }
    if (ty == "impl_item" || ty == "trait_item") {
      walk_container(n, scope, owner, module);
      return true;
    }
    if (ty == "closure_expression") {
      walk_closure(n, scope, owner, module, self_key);
      return true;
    }
    return false;
  }

  bool try_walk_binding(TSNode n, const string& ty, int scope, int owner,
                        const string& module, const string& self_key) {
    if (ty == "block") {
      walk_block(n, scope, owner, module, self_key);
      return true;
    }
    if (ty == "let_declaration") {
      walk_let(n, scope, owner, module, self_key);
      return true;
    }
    if (ty == "for_expression") {
      walk_for(n, scope, owner, module, self_key);
      return true;
    }
    if (ty == "match_arm") {
      walk_match_arm(n, scope, owner, module, self_key);
      return true;
    }
    if (ty == "if_expression") {
      walk_if(n, scope, owner, module, self_key);
      return true;
    }
    if (ty == "while_expression") {
      walk_while(n, scope, owner, module, self_key);
      return true;
    }
    return false;
  }

  void walk_block(TSNode n, int scope, int owner, const string& module,
                  const string& self_key) {
    const int inner = new_scope(scope, ts_node_start_byte(n));
    walk_scope(n, inner, owner, module, self_key);
  }

  void walk_mod(TSNode n, int scope, int owner, const string& module) {
    TSNode body = field(n, "body");
    const string name = text(src_, field(n, "name"));
    if (name.empty() || ts_node_is_null(body)) return;
    const int inner = new_scope(scope, ts_node_start_byte(body));
    const string mod_path = join_path(module, name);
    module_scopes_[mod_path] = inner;
    walk_scope(body, inner, owner, mod_path, "");
  }

  [[nodiscard]] string container_key(TSNode n, const string& module) const {
    string name;
    if (t(n) == "impl_item")
      name = RustGSGBuilder::type_path_text(field(n, "type"), src_);
    else
      name = text(src_, field(n, "name"));
    if (name.empty()) return {};
    return join_path(module, name);
  }

  void walk_container(TSNode n, int scope, int owner, const string& module) {
    const string key = container_key(n, module);
    TSNode body = field(n, "body");
    if (key.empty() || ts_node_is_null(body)) return;
    const uint32_t m = ts_node_named_child_count(body);
    for (uint32_t i = 0; i < m; ++i)
      walk_node(ts_node_named_child(body, i), scope, owner, module, key);
  }

  void walk_function(TSNode n, int scope, const string& module,
                     const string& self_key) {
    const string name = text(src_, field(n, "name"));
    const int id = static_cast<int>(defs_.size());
    defs_.push_back(Def{.start = ts_node_start_byte(n), .self_key = self_key});
    if (self_key.empty())
      bind_def(scope, name, id, scopes_[scope].start);
    else
      type_methods_[self_key][name].push_back(id);
    TSNode body = field(n, "body");
    const uint32_t start =
      ts_node_is_null(body) ? ts_node_start_byte(n) : ts_node_start_byte(body);
    const int fn_scope = new_scope(scope, start);
    bind_parameters(field(n, "parameters"), fn_scope, start);
    if (!ts_node_is_null(body)) walk_block(body, fn_scope, id, module, "");
  }

  void bind_parameters(TSNode params, int scope, uint32_t from) {
    const uint32_t m =
      ts_node_is_null(params) ? 0 : ts_node_named_child_count(params);
    for (uint32_t i = 0; i < m; ++i) {
      TSNode p = ts_node_named_child(params, i);
      if (t(p) == "parameter") bind_pattern(field(p, "pattern"), scope, from);
    }
  }

  void walk_closure(TSNode n, int scope, int owner, const string& module,
                    const string& self_key) {
    TSNode body = field(n, "body");
    const uint32_t start =
      ts_node_is_null(body) ? ts_node_start_byte(n) : ts_node_start_byte(body);
    const int inner = new_scope(scope, start);
    TSNode params = field(n, "parameters");
    const uint32_t m =
      ts_node_is_null(params) ? 0 : ts_node_named_child_count(params);
    for (uint32_t i = 0; i < m; ++i) {
      TSNode p = ts_node_named_child(params, i);
      TSNode pattern = t(p) == "parameter" ? field(p, "pattern") : p;
      bind_pattern(pattern, inner, start);
    }
    if (!ts_node_is_null(body)) walk_node(body, inner, owner, module, self_key);
  }

  void walk_let(TSNode n, int scope, int owner, const string& module,
                const string& self_key) {
    TSNode value = field(n, "value");
    if (!ts_node_is_null(value))
      walk_node(value, scope, owner, module, self_key);
    bind_pattern(field(n, "pattern"), scope, ts_node_end_byte(n));
    TSNode alt = field(n, "alternative");
    if (!ts_node_is_null(alt)) walk_block(alt, scope, owner, module, self_key);
  }

  void walk_for(TSNode n, int scope, int owner, const string& module,
                const string& self_key) {
    TSNode value = field(n, "value");
    if (!ts_node_is_null(value))
      walk_node(value, scope, owner, module, self_key);
    TSNode body = field(n, "body");
    const uint32_t start =
      ts_node_is_null(body) ? ts_node_start_byte(n) : ts_node_start_byte(body);
    const int inner = new_scope(scope, start);
    bind_pattern(field(n, "pattern"), inner, start);
    if (!ts_node_is_null(body))
      walk_block(body, inner, owner, module, self_key);
  }

  void walk_match_arm(TSNode n, int scope, int owner, const string& module,
                      const string& self_key) {
    const int inner = new_scope(scope, ts_node_start_byte(n));
    TSNode pattern = field(n, "pattern");
    if (!ts_node_is_null(pattern)) {
      bind_match_pattern(pattern, inner, ts_node_start_byte(n));
      TSNode guard = field(pattern, "condition");
      if (!ts_node_is_null(guard))
        walk_node(guard, inner, owner, module, self_key);
    }
    TSNode value = field(n, "value");
    if (!ts_node_is_null(value))
      walk_node(value, inner, owner, module, self_key);
  }

  void walk_if(TSNode n, int scope, int owner, const string& module,
               const string& self_key) {
    TSNode cond = field(n, "condition");
    if (!ts_node_is_null(cond)) walk_node(cond, scope, owner, module, self_key);
    TSNode consequence = field(n, "consequence");
    const uint32_t start = ts_node_is_null(consequence)
                             ? ts_node_start_byte(n)
                             : ts_node_start_byte(consequence);
    const int inner = new_scope(scope, start);
    bind_let_patterns(cond, inner, start);
    if (!ts_node_is_null(consequence))
      walk_node(consequence, inner, owner, module, self_key);
    TSNode alt = field(n, "alternative");
    if (!ts_node_is_null(alt)) walk_node(alt, scope, owner, module, self_key);
  }

  void walk_while(TSNode n, int scope, int owner, const string& module,
                  const string& self_key) {
    TSNode cond = field(n, "condition");
    if (!ts_node_is_null(cond)) walk_node(cond, scope, owner, module, self_key);
    TSNode body = field(n, "body");
    const uint32_t start =
      ts_node_is_null(body) ? ts_node_start_byte(n) : ts_node_start_byte(body);
    const int inner = new_scope(scope, start);
    bind_let_patterns(cond, inner, start);
    if (!ts_node_is_null(body))
      walk_block(body, inner, owner, module, self_key);
  }

  void bind_let_patterns(TSNode cond, int scope, uint32_t from) {
    if (ts_node_is_null(cond)) return;
    if (t(cond) == "let_condition") {
      bind_pattern(field(cond, "pattern"), scope, from);
      return;
    }
    const uint32_t m = ts_node_named_child_count(cond);
    for (uint32_t i = 0; i < m; ++i)
      bind_let_patterns(ts_node_named_child(cond, i), scope, from);
  }

  void bind_match_pattern(TSNode p, int scope, uint32_t from) {
    const TSNode guard = field(p, "condition");
    const uint32_t m = ts_node_named_child_count(p);
    for (uint32_t i = 0; i < m; ++i) {
      TSNode ch = ts_node_named_child(p, i);
      if (ts_node_is_extra(ch) || ts_node_eq(ch, guard)) continue;
      bind_pattern(ch, scope, from);
    }
  }

  void bind_pattern(TSNode p, int scope, uint32_t from) {
    if (ts_node_is_null(p)) return;
    const string ty = t(p);
    if (ty == "identifier") {
      bind_other(scope, text(src_, p), from);
      return;
    }
    if (is_binding_container_pattern(ty))
      bind_pattern_children(p, scope, from, ty);
  }

  void bind_pattern_children(TSNode p, int scope, uint32_t from,
                             const string& ty) {
    if (ty == "field_pattern") {
      bind_field_pattern(p, scope, from);
      return;
    }
    TSNode skip{};
    if (ty == "tuple_struct_pattern") skip = field(p, "type");
    if (ty == "match_pattern") skip = field(p, "condition");
    const uint32_t m = ts_node_named_child_count(p);
    for (uint32_t i = 0; i < m; ++i) {
      TSNode ch = ts_node_named_child(p, i);
      if (ts_node_is_extra(ch) || ts_node_eq(ch, skip)) continue;
      bind_pattern(ch, scope, from);
    }
  }

  void bind_field_pattern(TSNode p, int scope, uint32_t from) {
    TSNode inner = field(p, "pattern");
    if (!ts_node_is_null(inner)) {
      bind_pattern(inner, scope, from);
      return;
    }
    TSNode name = field(p, "name");
    if (!ts_node_is_null(name)) bind_other(scope, text(src_, name), from);
  }

  [[nodiscard]] TSNode unwrap_callee(TSNode n) const {
    while (!ts_node_is_null(n)) {
      const string ty = t(n);
      if (ty == "generic_function") {
        n = field(n, "function");
        continue;
      }
      if (ty == "parenthesized_expression") {
        n = first_named_child(n);
        continue;
      }
      break;
    }
    return n;
  }

  [[nodiscard]] const LocalBinding* latest_binding(int scope,
                                                   const string& name,
                                                   uint32_t pos) const {
    const auto it = scopes_[scope].names.find(name);
    if (it == scopes_[scope].names.end()) return nullptr;
    const LocalBinding* best = nullptr;
    for (const auto& b : it->second) {
      if (b.from > pos) continue;
      if (best == nullptr || b.from >= best->from) best = &b;
    }
    return best;
  }

  [[nodiscard]] std::vector<int> resolve_identifier(const Call& c,
                                                    TSNode fn) const {
    const string name = text(src_, fn);
    for (int s = c.scope; s != kNone; s = scopes_[s].parent) {
      const LocalBinding* hit = latest_binding(s, name, c.pos);
      if (hit == nullptr) continue;
      if (hit->other) return {};
      return {hit->def};
    }
    return {};
  }

  [[nodiscard]] std::vector<int> unique_method(const string& key,
                                               const string& name) const {
    const auto type_it = type_methods_.find(key);
    if (type_it == type_methods_.end()) return {};
    const auto name_it = type_it->second.find(name);
    if (name_it == type_it->second.end()) return {};
    if (name_it->second.size() != 1) return {};
    return {name_it->second.front()};
  }

  [[nodiscard]] std::vector<int> resolve_field(const Call& c, TSNode fn) const {
    if (t(field(fn, "value")) != "self" || c.owner == kNone) return {};
    const string& key = defs_[c.owner].self_key;
    if (key.empty()) return {};
    return unique_method(key, text(src_, field(fn, "field")));
  }

  void collect_segments(TSNode n, std::vector<string>& out) const {
    if (ts_node_is_null(n)) return;
    if (t(n) == "scoped_identifier") {
      collect_segments(field(n, "path"), out);
      const string name =
        RustGSGBuilder::type_path_text(field(n, "name"), src_);
      if (!name.empty()) out.push_back(name);
      return;
    }
    const string seg = RustGSGBuilder::type_path_text(n, src_);
    if (!seg.empty()) out.push_back(seg);
  }

  [[nodiscard]] std::vector<int> resolve_self(
    const Call& c, const std::vector<string>& segs) const {
    if (segs.size() != 2 || c.owner == kNone) return {};
    const string& key = defs_[c.owner].self_key;
    if (key.empty()) return {};
    return unique_method(key, segs[1]);
  }

  [[nodiscard]] std::vector<string> base_modules(const string& module) const {
    std::vector<string> out;
    string current = module;
    while (!current.empty()) {
      out.push_back(current);
      const size_t p = current.rfind("::");
      if (p == string::npos)
        current.clear();
      else
        current.resize(p);
    }
    out.emplace_back();
    return out;
  }

  void adjust_prefix(std::vector<string>& rest,
                     std::vector<string>& bases) const {
    if (rest.empty()) return;
    const string& first = rest.front();
    if (first == "crate") {
      rest.erase(rest.begin());
      bases.assign(1, "");
      return;
    }
    if (first == "self") {
      rest.erase(rest.begin());
      if (bases.size() > 1) bases.resize(1);
      return;
    }
    if (first == "super") {
      rest.erase(rest.begin());
      if (bases.size() > 1) bases.erase(bases.begin());
    }
  }

  [[nodiscard]] std::vector<int> lookup_module_def(const string& module_path,
                                                   const string& name,
                                                   uint32_t pos) const {
    const auto it = module_scopes_.find(module_path);
    if (it == module_scopes_.end()) return {};
    const LocalBinding* hit = latest_binding(it->second, name, pos);
    if (hit == nullptr || hit->other) return {};
    return {hit->def};
  }

  [[nodiscard]] std::vector<int> lookup_path_base(
    const Call& c, const string& base, const std::vector<string>& rest) const {
    const string& name = rest.back();
    string prefix;
    for (size_t i = 0; i + 1 < rest.size(); ++i)
      prefix = join_path(prefix, rest[i]);
    const string prefix_path = join_path(base, prefix);
    std::vector<int> found = lookup_module_def(prefix_path, name, c.pos);
    if (!found.empty()) return found;
    return unique_method(prefix_path, name);
  }

  [[nodiscard]] std::vector<int> resolve_path(
    const Call& c, const std::vector<string>& segs) const {
    std::vector<string> rest = segs;
    std::vector<string> bases = base_modules(c.module);
    adjust_prefix(rest, bases);
    if (rest.empty()) return {};
    for (const string& base : bases) {
      std::vector<int> found = lookup_path_base(c, base, rest);
      if (!found.empty()) return found;
    }
    return {};
  }

  [[nodiscard]] std::vector<int> resolve_scoped(const Call& c,
                                                TSNode fn) const {
    std::vector<string> segs;
    collect_segments(fn, segs);
    if (segs.empty()) return {};
    if (segs.front() == "Self") return resolve_self(c, segs);
    return resolve_path(c, segs);
  }

  [[nodiscard]] std::vector<int> callees(const Call& c) const {
    TSNode fn = unwrap_callee(field(c.node, "function"));
    if (ts_node_is_null(fn)) return {};
    const string ty = t(fn);
    if (ty == "identifier") return resolve_identifier(c, fn);
    if (ty == "scoped_identifier") return resolve_scoped(c, fn);
    if (ty == "field_expression") return resolve_field(c, fn);
    return {};
  }

  void build_edges() {
    starts_.reserve(defs_.size());
    for (const auto& d : defs_) starts_.push_back(d.start);
    edges_.resize(defs_.size());
    for (const auto& c : calls_) {
      if (c.owner == kNone) continue;
      for (int callee : callees(c))
        edges_[c.owner].push_back(
          CallEdge{.callee = static_cast<size_t>(callee),
                   .call = RustGSGBuilder::loc(c.node)});
    }
  }
};

}  // namespace

std::vector<RecursiveDef> RustGSGBuilder::recursive_defs(TSNode root,
                                                         const string& src) {
  return Resolver(src).run(root);
}
