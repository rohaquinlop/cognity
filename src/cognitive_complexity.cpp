#include "../include/cognitive_complexity.h"
#include "../include/file_operations.h"
#include "../include/gsg.h"
#include "../include/languages.h"

#include <algorithm>
#include <cstdint>
#include <ranges>
#include <stdexcept>

static inline LineComplexity build_line_complexity_from_loc(
  const SourceLoc& loc, unsigned int c) {
  return LineComplexity{loc.row, loc.start_col, loc.end_col, c};
}

std::pair<unsigned int, std::vector<LineComplexity>>
compute_cognitive_complexity_gsg(const GSGNode& node, int nesting_level) {
  unsigned int complexity = 0;
  std::vector<LineComplexity> lines;

  auto add = [&](unsigned int c) {
    if (!c) return;
    complexity += c;
    lines.push_back(build_line_complexity_from_loc(node.loc, c));
  };
  auto count_children = [&](int body_nesting) {
    for (const auto& ch : node.children) {
      int next =
        (ch.kind == GSGNodeKind::Header) ? nesting_level : body_nesting;
      auto [c, l] = compute_cognitive_complexity_gsg(ch, next);
      complexity += c;
      if (!l.empty()) lines.insert(lines.end(), l.begin(), l.end());
    }
  };
  const auto level = static_cast<unsigned int>(nesting_level);

  switch (node.kind) {
    case GSGNodeKind::For:
    case GSGNodeKind::While:
    case GSGNodeKind::DoWhile:
    case GSGNodeKind::If:
    case GSGNodeKind::Except:
    case GSGNodeKind::Catch:
      add(1 + level + node.addl_cost);
      count_children(nesting_level + 1);
      break;
    case GSGNodeKind::ElseIf:
    case GSGNodeKind::Else:
      add(1 + node.addl_cost);
      count_children(nesting_level + 1);
      break;
    case GSGNodeKind::Switch:
      add(1 + level + node.addl_cost);
      count_children(nesting_level);
      break;
    case GSGNodeKind::Ternary:
      add(1 + level + node.addl_cost);
      count_children(nesting_level + 1);
      break;
    case GSGNodeKind::Jump:
      add(1 + node.addl_cost);
      break;
    case GSGNodeKind::Function:
    case GSGNodeKind::Case:
      add(node.addl_cost);
      count_children(nesting_level + 1);
      break;
    default:
      add(node.addl_cost);
      count_children(nesting_level);
      break;
  }

  return {complexity, lines};
}

FileAnalysis analyze_file_complexity(const std::string& source_code,
                                     TSParser* parser, Language lang,
                                     bool check_script) {
  FileAnalysis analysis;
  std::vector<FunctionComplexity>& functions = analysis.functions;

  const std::string source = decode_source(source_code, lang);
  if (source.size() > UINT32_MAX)
    throw std::runtime_error("Failed to parse code: source is too large");
  TSTree* tree = ts_parser_parse_string(parser, nullptr, source.data(),
                                        static_cast<uint32_t>(source.size()));
  if (tree == nullptr) throw std::runtime_error("Failed to parse code");
  TSNode root_node = ts_tree_root_node(tree);
  if (ts_node_is_error(root_node) || ts_node_has_error(root_node)) {
    ts_tree_delete(tree);
    throw std::runtime_error("Failed to parse code");
  }

  const LanguageInfo* info = language_info(lang);
  if (info == nullptr) {
    ts_tree_delete(tree);
    return analysis;
  }

  auto builder = info->make_builder();
  auto func_nodes = builder->build_functions(root_node, source);
  auto module_node = builder->build_module(root_node, source, check_script);
  auto recursive = builder->recursive_defs(root_node, source);
  std::ranges::sort(recursive, {}, &RecursiveDef::def_start_byte);
  unsigned int functions_complexity = 0;
  for (const auto& fn : func_nodes) {
    unsigned int c = 0;
    std::vector<LineComplexity> lines;
    for (const auto& ch : fn.children) {
      auto [cc, l] = compute_cognitive_complexity_gsg(ch, 0);
      c += cc;
      lines.insert(lines.end(), l.begin(), l.end());
    }
    auto first = std::ranges::lower_bound(recursive, fn.loc.start_byte, {},
                                          &RecursiveDef::def_start_byte);
    auto last = std::ranges::lower_bound(recursive, fn.loc.end_byte, {},
                                         &RecursiveDef::def_start_byte);
    for (const auto& r : std::ranges::subrange(first, last)) {
      c += 1;
      lines.push_back(build_line_complexity_from_loc(r.call, 1));
    }
    functions_complexity += c;
    functions.push_back(FunctionComplexity{.name = fn.name,
                                           .complexity = c,
                                           .row = fn.loc.row,
                                           .start_col = fn.loc.start_col,
                                           .end_col = fn.loc.end_col,
                                           .lines = lines});
  }
  auto [module_complexity, module_lines] =
    compute_cognitive_complexity_gsg(module_node, 0);
  analysis.module_complexity = module_complexity;
  analysis.complexity = functions_complexity + module_complexity;
  if (check_script) {
    functions.push_back(FunctionComplexity{.name = "<module>",
                                           .complexity = module_complexity,
                                           .row = 0,
                                           .start_col = 0,
                                           .end_col = 0,
                                           .lines = module_lines});
  }

  ts_tree_delete(tree);
  return analysis;
}

std::vector<FunctionComplexity> functions_complexity_file(
  const std::string& source_code, TSParser* parser, Language lang,
  bool check_script) {
  return analyze_file_complexity(source_code, parser, lang, check_script)
    .functions;
}
