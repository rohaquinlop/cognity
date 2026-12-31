#ifndef BUILDERS_TS_NODE_HELPERS_H
#define BUILDERS_TS_NODE_HELPERS_H

#include <cstdint>
#include <string>
#include <string_view>

#include <tree_sitter/api.h>

namespace ts_node {

inline std::string_view type_of(TSNode n) { return ts_node_type(n); }

inline TSNode field(TSNode n, std::string_view name) {
  if (ts_node_is_null(n)) return n;
  return ts_node_child_by_field_name(n, name.data(),
                                     static_cast<uint32_t>(name.size()));
}

inline std::string_view slice(const std::string& src, TSNode n) {
  return std::string_view(src).substr(
    ts_node_start_byte(n), ts_node_end_byte(n) - ts_node_start_byte(n));
}

inline std::string text(const std::string& src, TSNode n) {
  if (ts_node_is_null(n)) return {};
  const uint32_t a = ts_node_start_byte(n);
  return src.substr(a, ts_node_end_byte(n) - a);
}

}  // namespace ts_node

#endif
