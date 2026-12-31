#ifndef TS_HANDLES_H
#define TS_HANDLES_H

#include <tree_sitter/api.h>

#include <memory>

struct TsParserDeleter {
  void operator()(TSParser* parser) const { ts_parser_delete(parser); }
};

struct TsTreeDeleter {
  void operator()(TSTree* tree) const { ts_tree_delete(tree); }
};

using TsParser = std::unique_ptr<TSParser, TsParserDeleter>;
using TsTree = std::unique_ptr<TSTree, TsTreeDeleter>;

#endif
