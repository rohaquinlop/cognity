#ifndef TS_HANDLES_H
#define TS_HANDLES_H

#include <tree_sitter/api.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>

struct TsParserDeleter {
  void operator()(TSParser* parser) const { ts_parser_delete(parser); }
};

struct TsTreeDeleter {
  void operator()(TSTree* tree) const { ts_tree_delete(tree); }
};

using TsParser = std::unique_ptr<TSParser, TsParserDeleter>;
using TsTree = std::unique_ptr<TSTree, TsTreeDeleter>;

// tree-sitter takes uint32_t byte lengths; reject larger buffers before the
// cast so callers report a clear failure instead of a truncated length.
[[nodiscard]] constexpr bool source_fits_parser(std::size_t size) {
  return size <= std::numeric_limits<std::uint32_t>::max();
}

#endif
