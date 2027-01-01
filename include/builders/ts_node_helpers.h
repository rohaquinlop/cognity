#ifndef TS_NODE_HELPERS_H
#define TS_NODE_HELPERS_H

#include <cstdint>
#include <string>
#include <string_view>

#include <tree_sitter/api.h>

namespace ts_node {

// Parse-tree node type with aliases resolved (ts_node_type). Use
// grammar_type when the grammar's own node name is required.
inline std::string_view type_of(TSNode n) { return ts_node_type(n); }

// Grammar node type before alias resolution (ts_node_grammar_type).
inline std::string_view grammar_type(TSNode n) {
  return ts_node_grammar_type(n);
}

inline TSNode field(TSNode n, std::string_view name) {
  if (ts_node_is_null(n)) return n;
  return ts_node_child_by_field_name(n, name.data(),
                                     static_cast<uint32_t>(name.size()));
}

inline std::string_view slice(const std::string& src, TSNode n) {
  if (ts_node_is_null(n)) return {};
  const uint32_t start = ts_node_start_byte(n);
  const uint32_t end = ts_node_end_byte(n);
  if (start > end || end > src.size()) return {};
  return std::string_view(src).substr(start, end - start);
}

inline std::string text(const std::string& src, TSNode n) {
  return std::string(slice(src, n));
}

}  // namespace ts_node

#endif
