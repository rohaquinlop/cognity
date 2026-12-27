#include "../../include/rules/python_rules.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include <tree_sitter/api.h>

#include "../../include/cognitive_complexity.h"
#include "../../include/languages.h"

namespace {

using std::string;
using std::string_view;

const std::vector<RuleMetadata>& python_metadata() {
  static const std::vector<RuleMetadata> metadata = {
    RuleMetadata{
      .id = "C001",
      .name = "flatten_condition",
      .category = RuleCategory::Complexity,
      .description =
        "Flatten nested condition blocks by using guard clauses with early "
        "returns",
      .applicability = Applicability::Informational,
      .effectiveness = 4,
      .doc_url = "https://complexipy.com/refactoring-rules/"
                 "#c001-flatten-nested-conditions",
    },
    RuleMetadata{
      .id = "C002",
      .name = "loop_guards",
      .category = RuleCategory::Complexity,
      .description =
        "Use continue guards at the top of loops to reduce nesting",
      .applicability = Applicability::MachineApplicable,
      .effectiveness = 3,
      .doc_url = "https://complexipy.com/refactoring-rules/#c002-loop-guards",
    },
    RuleMetadata{
      .id = "C003",
      .name = "extract_helper",
      .category = RuleCategory::Complexity,
      .description =
        "Extract complex code blocks into separate helper functions",
      .applicability = Applicability::Informational,
      .effectiveness = 2,
      .doc_url = "https://complexipy.com/refactoring-rules/"
                 "#c003-extract-helper-function",
    },
    RuleMetadata{
      .id = "C004",
      .name = "split_dispatcher",
      .category = RuleCategory::Complexity,
      .description = "Split long elif chains into separate handlers",
      .applicability = Applicability::Informational,
      .effectiveness = 2,
      .doc_url =
        "https://complexipy.com/refactoring-rules/#c004-split-dispatcher",
    },
    RuleMetadata{
      .id = "C005",
      .name = "extract_predicate",
      .category = RuleCategory::Readability,
      .description =
        "Extract complex boolean conditions into named predicate functions",
      .applicability = Applicability::MachineApplicable,
      .effectiveness = 2,
      .doc_url =
        "https://complexipy.com/refactoring-rules/#c005-extract-predicate",
    },
    RuleMetadata{
      .id = "C011",
      .name = "flatten_try",
      .category = RuleCategory::Complexity,
      .description =
        "Flatten nested try/except blocks by combining or restructuring",
      .applicability = Applicability::Informational,
      .effectiveness = 2,
      .doc_url =
        "https://complexipy.com/refactoring-rules/#c011-flatten-tryexcept",
    },
    RuleMetadata{
      .id = "C007",
      .name = "collapsible_if",
      .category = RuleCategory::Readability,
      .description =
        "Merge nested if statements into a single if with combined conditions",
      .applicability = Applicability::MachineApplicable,
      .effectiveness = 5,
      .doc_url =
        "https://complexipy.com/refactoring-rules/#c007-collapsible-if",
    },
  };
  return metadata;
}

const RuleMetadata& metadata_for(const string& id) {
  for (const auto& meta : python_metadata())
    if (meta.id == id) return meta;
  return python_metadata().front();
}

RefactorPlan base_plan(const RuleMetadata& meta,
                       unsigned int function_complexity) {
  RefactorPlan plan;
  plan.kind = meta.name;
  plan.rule_id = meta.id;
  plan.category = meta.category;
  plan.applicability = meta.applicability;
  plan.description = meta.description;
  plan.doc_url = meta.doc_url;
  plan.current_complexity = function_complexity;
  return plan;
}

string node_type(TSNode node) { return {ts_node_grammar_type(node)}; }

TSNode field(TSNode node, const char* name) {
  return ts_node_child_by_field_name(node, name,
                                     static_cast<uint32_t>(strlen(name)));
}

string_view node_text(const string& source, TSNode node) {
  const uint32_t start = ts_node_start_byte(node);
  const uint32_t end = ts_node_end_byte(node);
  if (start > end || end > source.size()) return {};
  return string_view(source).substr(start, end - start);
}

bool is_private_name(string_view name) {
  return name.starts_with("__") && !name.ends_with("__");
}

bool is_identifier_node_type(const string& type) {
  return type == "identifier" || type == "keyword_identifier";
}

// Matches Complexipy's split_lines: breaks on \r, \n, and \r\n.
std::vector<string> split_lines(const string& text) {
  std::vector<string> out;
  size_t pos = 0;
  while (pos < text.size()) {
    size_t end = pos;
    while (end < text.size() && text[end] != '\r' && text[end] != '\n') ++end;
    out.push_back(text.substr(pos, end - pos));
    if (end >= text.size()) break;
    if (text[end] == '\r' && end + 1 < text.size() && text[end + 1] == '\n')
      pos = end + 2;
    else
      pos = end + 1;
  }
  return out;
}

struct LineIndex {
  const string* code{nullptr};
  std::vector<size_t> starts;
  std::vector<string> lines;

  explicit LineIndex(const string& source)
      : code(&source), lines(split_lines(source)) {
    for (size_t i = 0; i < source.size(); ++i) {
      if (source[i] == '\n') {
        starts.push_back(i + 1);
      } else if (source[i] == '\r') {
        if (i + 1 < source.size() && source[i + 1] == '\n') ++i;
        starts.push_back(i + 1);
      }
    }
  }

  [[nodiscard]] std::optional<size_t> byte_of_line(unsigned int line) const {
    if (line == 0) return std::nullopt;
    if (line == 1) return 0;
    const auto index = static_cast<size_t>(line - 2);
    if (index >= starts.size()) return std::nullopt;
    return starts[index];
  }

  [[nodiscard]] unsigned int line_of(size_t byte) const {
    const auto it = std::ranges::upper_bound(starts, byte);
    return static_cast<unsigned int>(it - starts.begin() + 1);
  }

  [[nodiscard]] std::optional<string_view> line_text(unsigned int line) const {
    if (line == 0 || line > lines.size()) return std::nullopt;
    return string_view(lines[line - 1]);
  }

  [[nodiscard]] unsigned int column_of(size_t byte) const {
    size_t line_start = 0;
    if (byte > 0) {
      const auto it = std::ranges::upper_bound(starts, byte);
      if (it != starts.begin()) line_start = *(it - 1);
    }
    unsigned int columns = 1;
    for (size_t i = line_start; i < byte && i < code->size(); ++i) {
      const auto c = static_cast<unsigned char>((*code)[i]);
      if ((c & 0xC0u) != 0x80u) ++columns;
    }
    return columns;
  }
};

unsigned int node_line_start(TSNode node) {
  return ts_node_start_point(node).row + 1;
}

unsigned int node_line_end(TSNode node) {
  return ts_node_end_point(node).row + 1;
}

unsigned int node_column_start(const LineIndex& index, TSNode node) {
  return index.column_of(ts_node_start_byte(node));
}

// ---------------------------------------------------------------------------
// Boolean expression counting, compatible with Complexipy's count_bool_ops for
// the shapes that produce refactor plans.

bool is_ident_char(char c) {
  const auto u = static_cast<unsigned char>(c);
  return std::isalnum(u) != 0 || c == '_' || u >= 0x80;
}

bool ascii_ieq(string_view text, size_t pos, string_view word) {
  if (pos + word.size() > text.size()) return false;
  for (size_t i = 0; i < word.size(); ++i) {
    const auto a = static_cast<unsigned char>(text[pos + i]);
    const auto b = static_cast<unsigned char>(word[i]);
    if (std::tolower(a) != std::tolower(b)) return false;
  }
  return true;
}

bool starts_word(string_view text, size_t pos, string_view word) {
  if (!ascii_ieq(text, pos, word)) return false;
  if (pos > 0 && is_ident_char(text[pos - 1])) return false;
  const size_t end = pos + word.size();
  return end >= text.size() || !is_ident_char(text[end]);
}

TSNode unwrap_paren_node(TSNode node) {
  while (!ts_node_is_null(node) &&
         node_type(node) == "parenthesized_expression") {
    TSNode only{};
    uint32_t count = 0;
    const uint32_t total = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < total; ++i) {
      TSNode child = ts_node_named_child(node, i);
      if (ts_node_is_extra(child)) continue;
      only = child;
      ++count;
    }
    if (count != 1) break;
    node = only;
  }
  return node;
}

unsigned int bool_count_node(TSNode node, const string& source,
                             unsigned int nesting);

unsigned int bool_count_operand(TSNode node, const string& source,
                                unsigned int nesting) {
  if (ts_node_is_null(node)) return 0;
  return bool_count_node(node, source, nesting);
}

unsigned int bool_count_boolop(TSNode root, const string& source,
                               unsigned int nesting) {
  unsigned int total = 0;
  std::optional<char> previous;
  auto flatten = [&](auto&& self, TSNode raw) -> void {
    TSNode node = unwrap_paren_node(raw);
    if (ts_node_is_null(node)) return;
    if (node_type(node) == "boolean_operator") {
      TSNode left = field(node, "left");
      TSNode right = field(node, "right");
      TSNode op_node = field(node, "operator");
      self(self, left);
      string_view op = node_text(source, op_node);
      char kind = (!op.empty() && op[0] == 'o') ? 'o' : 'a';
      if (!previous.has_value() || *previous != kind) ++total;
      previous = kind;
      self(self, right);
      return;
    }
    total += bool_count_operand(node, source, nesting);
  };
  flatten(flatten, root);
  return total;
}

unsigned int bool_count_node(TSNode node, const string& source,
                             unsigned int nesting) {
  if (ts_node_is_null(node)) return 0;
  node = unwrap_paren_node(node);
  const string type = node_type(node);
  if (type == "boolean_operator")
    return bool_count_boolop(node, source, nesting);
  if (type == "conditional_expression") {
    std::vector<TSNode> children;
    const uint32_t named = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < named; ++i) {
      TSNode child = ts_node_named_child(node, i);
      if (!ts_node_is_extra(child)) children.push_back(child);
    }
    if (children.size() == 3) {
      unsigned int count = 1 + nesting;
      count += bool_count_node(children[0], source, nesting + 1);
      count += bool_count_node(children[1], source, nesting);
      count += bool_count_node(children[2], source, nesting + 1);
      return count;
    }
  }
  if (type == "unary_operator") {
    return bool_count_node(field(node, "argument"), source, nesting);
  }
  if (type == "comment") return 0;
  unsigned int total = 0;
  const uint32_t count = ts_node_named_child_count(node);
  for (uint32_t i = 0; i < count; ++i) {
    TSNode child = ts_node_named_child(node, i);
    if (ts_node_is_extra(child)) continue;
    total += bool_count_node(child, source, nesting);
  }
  return total;
}

unsigned int bool_count_field(TSNode node, const char* name,
                              const string& source, unsigned int nesting) {
  TSNode expr = field(node, name);
  if (ts_node_is_null(expr)) return 0;
  return bool_count_node(expr, source, nesting);
}

unsigned int bool_count_repeated_field(TSNode node, const char* name,
                                       const string& source,
                                       unsigned int nesting) {
  unsigned int total = 0;
  const uint32_t count = ts_node_named_child_count(node);
  for (uint32_t i = 0; i < count; ++i) {
    const char* field_name = ts_node_field_name_for_named_child(node, i);
    if (field_name == nullptr || strcmp(field_name, name) != 0) continue;
    total += bool_count_node(ts_node_named_child(node, i), source, nesting);
  }
  return total;
}

// Counts boolean-operator sequences in a condition string, by parsing it as a
// tiny Python if header.
unsigned int bool_count_text(TSParser* parser, const string& condition,
                             unsigned int nesting) {
  if (parser == nullptr) return 0;
  const string snippet = "if " + condition + ":\n    pass\n";
  TSTree* tree = ts_parser_parse_string(parser, nullptr, snippet.data(),
                                        static_cast<uint32_t>(snippet.size()));
  if (tree == nullptr) return 0;
  TSNode root = ts_tree_root_node(tree);
  TSNode if_node{};
  const uint32_t count = ts_node_named_child_count(root);
  for (uint32_t i = 0; i < count; ++i) {
    TSNode child = ts_node_named_child(root, i);
    if (node_type(child) == "if_statement") {
      if_node = child;
      break;
    }
  }
  unsigned int total = 0;
  if (!ts_node_is_null(if_node)) {
    const string& source = snippet;
    total = bool_count_field(if_node, "condition", source, nesting);
  }
  ts_tree_delete(tree);
  return total;
}

// ---------------------------------------------------------------------------
// Region model (Python syntax stays inside this provider).

enum class PyRegionKind : std::uint8_t {
  If,
  ElifChain,
  Loop,
  Try,
  Match,
  BooleanCondition,
  With,
};

struct PyRegion {
  PyRegionKind kind{PyRegionKind::If};
  unsigned int line_start{0};
  unsigned int line_end{0};
  unsigned int column_start{0};
  unsigned int structural{0};
  unsigned int nesting{0};
  unsigned int boolean{0};
  unsigned int total{0};
  unsigned int elif_count{0};
  unsigned int bool_op_count{0};
  bool has_else{false};
  std::vector<PyRegion> children;
};

void push_bool_region(std::vector<PyRegion>& regions, unsigned int line,
                      unsigned int column, unsigned int boolean) {
  if (boolean < 2) return;
  PyRegion region;
  region.kind = PyRegionKind::BooleanCondition;
  region.line_start = line;
  region.line_end = line;
  region.column_start = column;
  region.boolean = boolean;
  region.total = boolean;
  region.bool_op_count = boolean;
  regions.push_back(std::move(region));
}

unsigned int sum_region_child_totals(const std::vector<PyRegion>& children) {
  unsigned int total = 0;
  for (const auto& child : children)
    if (child.kind != PyRegionKind::BooleanCondition) total += child.total;
  return total;
}

void finalize_region(PyRegion& region) {
  region.total += sum_region_child_totals(region.children);
}

TSNode clause_body(TSNode clause) {
  TSNode body = field(clause, "body");
  if (!ts_node_is_null(body)) return body;
  const string type = node_type(clause);
  if (type == "elif_clause" || type == "else_clause" ||
      type == "except_clause" || type == "except_group_clause" ||
      type == "finally_clause" || type == "case_clause") {
    const uint32_t count = ts_node_named_child_count(clause);
    for (uint32_t i = 0; i < count; ++i) {
      TSNode child = ts_node_named_child(clause, i);
      if (node_type(child) == "block") return child;
    }
  }
  return body;
}

void visit_suite(TSNode block, unsigned int nesting, const string& source,
                 const LineIndex& index, std::vector<PyRegion>& out,
                 bool strip_functions);

void visit_statement(TSNode stmt, unsigned int nesting, const string& source,
                     const LineIndex& index, std::vector<PyRegion>& out,
                     bool strip_functions) {
  const string type = node_type(stmt);
  if (type == "comment" || type == "string" || type == "expression_statement")
    return;
  if (type == "if_statement") {
    PyRegion region;
    region.kind = PyRegionKind::If;
    region.line_start = node_line_start(stmt);
    region.line_end = node_line_end(stmt);
    region.column_start = node_column_start(index, stmt);
    const unsigned int boolean =
      bool_count_field(stmt, "condition", source, nesting);
    const unsigned int own = 1 + nesting + boolean;
    region.structural = 1;
    region.nesting = nesting;
    region.boolean = boolean;
    region.total = own;
    region.bool_op_count = boolean;
    push_bool_region(region.children, region.line_start, region.column_start,
                     boolean);
    visit_suite(field(stmt, "consequence"), nesting + 1, source, index,
                region.children, strip_functions);
    const uint32_t count = ts_node_named_child_count(stmt);
    for (uint32_t i = 0; i < count; ++i) {
      TSNode child = ts_node_named_child(stmt, i);
      const string child_type = node_type(child);
      if (child_type == "elif_clause") {
        ++region.elif_count;
        region.has_else = true;
        const unsigned int line = node_line_start(child);
        const unsigned int col = node_column_start(index, child);
        const unsigned int clause_bool =
          bool_count_field(child, "condition", source, nesting);
        push_bool_region(region.children, line, col, clause_bool);
        visit_suite(field(child, "consequence"), nesting + 1, source, index,
                    region.children, strip_functions);
      } else if (child_type == "else_clause") {
        region.has_else = true;
        visit_suite(clause_body(child), nesting + 1, source, index,
                    region.children, strip_functions);
      }
    }
    if (region.elif_count > 0) region.kind = PyRegionKind::ElifChain;
    finalize_region(region);
    out.push_back(std::move(region));
    return;
  }
  if (type == "for_statement" || type == "while_statement") {
    PyRegion region;
    region.kind = PyRegionKind::Loop;
    region.line_start = node_line_start(stmt);
    region.line_end = node_line_end(stmt);
    region.column_start = node_column_start(index, stmt);
    unsigned int boolean = 0;
    if (type == "for_statement") {
      boolean += bool_count_field(stmt, "left", source, nesting);
      boolean += bool_count_field(stmt, "right", source, nesting);
      if (boolean == 0) {
        boolean += bool_count_field(stmt, "iter", source, nesting);
        boolean += bool_count_field(stmt, "target", source, nesting);
      }
    } else {
      boolean = bool_count_field(stmt, "condition", source, nesting);
    }
    const unsigned int own = 1 + nesting + boolean;
    region.structural = 1;
    region.nesting = nesting;
    region.boolean = boolean;
    region.total = own;
    region.bool_op_count = boolean;
    push_bool_region(region.children, region.line_start, region.column_start,
                     boolean);
    visit_suite(field(stmt, "body"), nesting + 1, source, index,
                region.children, strip_functions);
    TSNode alternative = field(stmt, "alternative");
    if (!ts_node_is_null(alternative)) {
      region.has_else = true;
      visit_suite(clause_body(alternative), nesting + 1, source, index,
                  region.children, strip_functions);
    }
    finalize_region(region);
    out.push_back(std::move(region));
    return;
  }
  if (type == "try_statement") {
    PyRegion region;
    region.kind = PyRegionKind::Try;
    region.line_start = node_line_start(stmt);
    region.line_end = node_line_end(stmt);
    region.column_start = node_column_start(index, stmt);
    region.nesting = nesting;
    visit_suite(field(stmt, "body"), nesting, source, index, region.children,
                strip_functions);
    const uint32_t count = ts_node_named_child_count(stmt);
    for (uint32_t i = 0; i < count; ++i) {
      TSNode child = ts_node_named_child(stmt, i);
      const string child_type = node_type(child);
      if (child_type == "except_clause" ||
          child_type == "except_group_clause") {
        ++region.structural;
        unsigned int handler_bool = 0;
        TSNode body = clause_body(child);
        const uint32_t parts = ts_node_named_child_count(child);
        for (uint32_t k = 0; k < parts; ++k) {
          TSNode part = ts_node_named_child(child, k);
          if (ts_node_eq(part, body) || ts_node_is_extra(part)) continue;
          if (node_type(part) == "comment") continue;
          handler_bool += bool_count_node(part, source, nesting);
        }
        region.boolean += handler_bool;
        const unsigned int own = 1 + nesting + handler_bool;
        region.total += own;
        const unsigned int line = node_line_start(child);
        const unsigned int col = node_column_start(index, child);
        push_bool_region(region.children, line, col, handler_bool);
        visit_suite(body, nesting + 1, source, index, region.children,
                    strip_functions);
      } else if (child_type == "else_clause") {
        region.has_else = true;
        visit_suite(clause_body(child), nesting + 1, source, index,
                    region.children, strip_functions);
      } else if (child_type == "finally_clause") {
        visit_suite(clause_body(child), nesting, source, index, region.children,
                    strip_functions);
      }
    }
    region.bool_op_count = region.boolean;
    finalize_region(region);
    out.push_back(std::move(region));
    return;
  }
  if (type == "match_statement") {
    PyRegion region;
    region.kind = PyRegionKind::Match;
    region.line_start = node_line_start(stmt);
    region.line_end = node_line_end(stmt);
    region.column_start = node_column_start(index, stmt);
    const unsigned int boolean =
      bool_count_repeated_field(stmt, "subject", source, nesting);
    region.structural = 1;
    region.nesting = nesting;
    region.boolean = boolean;
    region.total = 1 + nesting + boolean;
    region.bool_op_count = boolean;
    push_bool_region(region.children, region.line_start, region.column_start,
                     boolean);
    TSNode body = field(stmt, "body");
    if (!ts_node_is_null(body)) {
      const uint32_t count = ts_node_named_child_count(body);
      for (uint32_t i = 0; i < count; ++i) {
        TSNode cs = ts_node_named_child(body, i);
        if (node_type(cs) != "case_clause") continue;
        TSNode guard = field(cs, "guard");
        if (!ts_node_is_null(guard) && node_type(guard) == "if_clause") {
          const uint32_t guard_children = ts_node_named_child_count(guard);
          for (uint32_t g = 0; g < guard_children; ++g) {
            TSNode child = ts_node_named_child(guard, g);
            if (!ts_node_is_extra(child)) {
              guard = child;
              break;
            }
          }
        }
        const unsigned int guard_bool =
          ts_node_is_null(guard) ? 0 : bool_count_node(guard, source, nesting);
        if (guard_bool >= 2) {
          push_bool_region(region.children, node_line_start(guard),
                           node_column_start(index, guard), guard_bool);
        }
        visit_suite(field(cs, "consequence"), nesting + 1, source, index,
                    region.children, strip_functions);
      }
    }
    finalize_region(region);
    out.push_back(std::move(region));
    return;
  }
  if (type == "with_statement") {
    PyRegion region;
    region.kind = PyRegionKind::With;
    region.line_start = node_line_start(stmt);
    region.line_end = node_line_end(stmt);
    region.column_start = node_column_start(index, stmt);
    unsigned int boolean = 0;
    const uint32_t count = ts_node_named_child_count(stmt);
    for (uint32_t i = 0; i < count; ++i) {
      TSNode child = ts_node_named_child(stmt, i);
      if (node_type(child) == "with_clause") {
        boolean += bool_count_node(child, source, nesting);
        break;
      }
    }
    region.boolean = boolean;
    region.total = boolean;
    region.bool_op_count = boolean;
    visit_suite(field(stmt, "body"), nesting, source, index, region.children,
                strip_functions);
    finalize_region(region);
    out.push_back(std::move(region));
    return;
  }
  if (type == "function_definition") {
    if (strip_functions) return;
    visit_suite(field(stmt, "body"), nesting + 1, source, index, out,
                strip_functions);
    return;
  }
  if (type == "decorated_definition") {
    TSNode def = field(stmt, "definition");
    if (ts_node_is_null(def)) return;
    if (strip_functions && node_type(def) != "class_definition") return;
    visit_statement(def, nesting, source, index, out, strip_functions);
    return;
  }
  if (type == "class_definition") {
    visit_suite(field(stmt, "body"), nesting, source, index, out,
                strip_functions);
    return;
  }
  if (type == "block") {
    visit_suite(stmt, nesting, source, index, out, strip_functions);
    return;
  }
  if (type == "elif_clause" || type == "else_clause" ||
      type == "except_clause" || type == "finally_clause" ||
      type == "case_clause") {
    visit_suite(clause_body(stmt), nesting, source, index, out,
                strip_functions);
    return;
  }
}

void visit_suite(TSNode block, unsigned int nesting, const string& source,
                 const LineIndex& index, std::vector<PyRegion>& out,
                 bool strip_functions) {
  if (ts_node_is_null(block)) return;
  const uint32_t count = ts_node_named_child_count(block);
  for (uint32_t i = 0; i < count; ++i) {
    TSNode child = ts_node_named_child(block, i);
    if (ts_node_is_extra(child)) continue;
    visit_statement(child, nesting, source, index, out, strip_functions);
  }
}

std::vector<TSNode> statement_nodes(TSNode block) {
  std::vector<TSNode> out;
  if (ts_node_is_null(block)) return out;
  const uint32_t count = ts_node_named_child_count(block);
  for (uint32_t i = 0; i < count; ++i) {
    TSNode child = ts_node_named_child(block, i);
    if (!ts_node_is_extra(child) && node_type(child) != "comment")
      out.push_back(child);
  }
  return out;
}

TSNode definition_of_statement(TSNode stmt) {
  if (node_type(stmt) == "decorated_definition")
    return field(stmt, "definition");
  return stmt;
}

bool expression_is_string(TSNode node) {
  if (ts_node_is_null(node)) return false;
  const string type = node_type(node);
  return type == "string" || type == "concatenated_string";
}

bool return_returns_inner(TSNode ret, string_view inner, const string& source) {
  auto is_inner = [&](TSNode node) {
    return !ts_node_is_null(node) && node_type(node) == "identifier" &&
           node_text(source, node) == inner;
  };
  const auto parts = statement_nodes(ret);
  if (parts.size() != 1) return false;
  TSNode value = parts[0];
  if (node_type(value) != "call") return is_inner(value);
  if (is_inner(field(value, "function"))) return false;
  TSNode args = field(value, "arguments");
  if (ts_node_is_null(args) || node_type(args) != "argument_list") return false;
  for (TSNode arg : statement_nodes(args)) {
    if (node_type(arg) == "keyword_argument" ? is_inner(field(arg, "value"))
                                             : is_inner(arg))
      return true;
  }
  return false;
}

std::optional<TSNode> decorator_inner_body(TSNode def, const string& source) {
  if (ts_node_is_null(def) || node_type(def) != "function_definition")
    return std::nullopt;
  const auto stmts = statement_nodes(field(def, "body"));
  size_t first = 0;
  if (!stmts.empty() && node_type(stmts[0]) == "expression_statement") {
    const auto parts = statement_nodes(stmts[0]);
    if (parts.size() == 1 && expression_is_string(parts[0])) first = 1;
  }
  if (stmts.size() != first + 2) return std::nullopt;
  TSNode inner = definition_of_statement(stmts[first]);
  TSNode returned = stmts[first + 1];
  if (ts_node_is_null(inner) || node_type(inner) != "function_definition" ||
      node_type(returned) != "return_statement")
    return std::nullopt;
  const string_view inner_name = node_text(source, field(inner, "name"));
  if (inner_name.empty() || !return_returns_inner(returned, inner_name, source))
    return std::nullopt;
  return field(inner, "body");
}

// ---------------------------------------------------------------------------
// Source text helpers for plans.

string trim_copy(string_view value) {
  size_t begin = 0;
  while (begin < value.size() &&
         std::isspace(static_cast<unsigned char>(value[begin])))
    ++begin;
  size_t end = value.size();
  while (end > begin &&
         std::isspace(static_cast<unsigned char>(value[end - 1])))
    --end;
  return string(value.substr(begin, end - begin));
}

string trim_copy(const string& value) { return trim_copy(string_view(value)); }

unsigned int indentation_count(string_view line) {
  unsigned int count = 0;
  for (char c : line) {
    if (c == ' ' || c == '\t')
      ++count;
    else
      break;
  }
  return count;
}

string indentation_of(string_view line) {
  size_t i = 0;
  while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
  return string(line.substr(0, i));
}

bool is_code_line(string_view line) {
  const string trimmed = trim_copy(line);
  return !trimmed.empty() && trimmed[0] != '#';
}

std::optional<string_view> first_code_line(
  const std::vector<string_view>& lines) {
  for (auto line : lines)
    if (is_code_line(line)) return line;
  return std::nullopt;
}

struct HeaderParts {
  bool ok{false};
  string condition;
  string rest;
};

HeaderParts split_header(string_view line) {
  const string trimmed = trim_copy(line);
  size_t keyword_len = 0;
  if (trimmed.starts_with("elif "))
    keyword_len = 5;
  else if (trimmed.starts_with("if "))
    keyword_len = 3;
  else if (trimmed.starts_with("while "))
    keyword_len = 6;
  else
    return {};
  size_t i = 0;
  int depth = 0;
  std::optional<char> quote;
  bool triple = false;
  std::optional<size_t> colon_byte;
  while (i < trimmed.size()) {
    const char c = trimmed[i];
    if (quote.has_value()) {
      if (c == '\\') {
        i += 2;
        continue;
      }
      if (c == *quote) {
        const bool closes_triple = triple && i + 2 < trimmed.size() &&
                                   trimmed[i + 1] == *quote &&
                                   trimmed[i + 2] == *quote;
        if (triple) {
          if (closes_triple) {
            quote.reset();
            i += 3;
          } else {
            ++i;
          }
        } else {
          quote.reset();
          ++i;
        }
        continue;
      }
      ++i;
      continue;
    }
    if (c == '#') break;
    if (c == '\'' || c == '"') {
      const bool is_triple =
        i + 2 < trimmed.size() && trimmed[i + 1] == c && trimmed[i + 2] == c;
      quote = c;
      triple = is_triple;
      i += is_triple ? 3 : 1;
      continue;
    }
    if (c == '(' || c == '[' || c == '{') {
      ++depth;
      ++i;
      continue;
    }
    if (c == ')' || c == ']' || c == '}') {
      --depth;
      ++i;
      continue;
    }
    if (c == ':' && depth == 0) {
      if (i + 1 < trimmed.size() && trimmed[i + 1] == '=') {
        i += 2;
        continue;
      }
      colon_byte = i;
      break;
    }
    ++i;
  }
  if (!colon_byte.has_value()) return {};
  const string condition = trim_copy(
    string_view(trimmed).substr(keyword_len, *colon_byte - keyword_len));
  if (condition.empty()) return {};
  HeaderParts parts;
  parts.ok = true;
  parts.condition = condition;
  parts.rest = trimmed.substr(*colon_byte + 1);
  return parts;
}

bool line_ends_with_statement_colon(string_view line) {
  size_t i = 0;
  int depth = 0;
  std::optional<char> quote;
  bool triple = false;
  std::optional<char> last_code;
  while (i < line.size()) {
    const char c = line[i];
    if (quote.has_value()) {
      if (c == '\\') {
        i += 2;
        continue;
      }
      if (c == *quote) {
        const bool closes_triple = triple && i + 2 < line.size() &&
                                   line[i + 1] == *quote &&
                                   line[i + 2] == *quote;
        if (triple) {
          if (closes_triple) {
            quote.reset();
            i += 3;
          } else {
            ++i;
          }
        } else {
          quote.reset();
          ++i;
        }
        continue;
      }
      ++i;
      continue;
    }
    if (c == '#') break;
    if (c == '\'' || c == '"') {
      const bool is_triple =
        i + 2 < line.size() && line[i + 1] == c && line[i + 2] == c;
      quote = c;
      triple = is_triple;
      i += is_triple ? 3 : 1;
      continue;
    }
    if (c == '(' || c == '[' || c == '{')
      ++depth;
    else if (c == ')' || c == ']' || c == '}')
      --depth;
    else if (!std::isspace(static_cast<unsigned char>(c)))
      last_code = c;
    ++i;
  }
  return last_code.has_value() && *last_code == ':';
}

std::optional<string> extract_condition_from_line(string_view line) {
  const HeaderParts parts = split_header(line);
  if (!parts.ok) return std::nullopt;
  return parts.condition;
}

std::optional<string> header_comment(string_view line) {
  const HeaderParts parts = split_header(line);
  if (!parts.ok) return std::nullopt;
  string rest = trim_copy(parts.rest);
  if (rest.empty() || rest.starts_with('#')) return rest;
  return std::nullopt;
}

string comment_suffix(const string& comment) {
  return comment.empty() ? string() : "  " + comment;
}

bool contains_multiline_string(const std::vector<string_view>& lines) {
  std::optional<char> state;
  auto update = [&](string_view line) {
    size_t i = 0;
    std::optional<char> single;
    while (i < line.size()) {
      const char c = line[i];
      if (state.has_value()) {
        if (c == '\\') {
          i += 2;
          continue;
        }
        if (c == *state && i + 2 < line.size() && line[i + 1] == *state &&
            line[i + 2] == *state) {
          state.reset();
          i += 3;
          continue;
        }
        ++i;
        continue;
      }
      if (single.has_value()) {
        if (c == '\\') {
          i += 2;
          continue;
        }
        if (c == *single) single.reset();
        ++i;
        continue;
      }
      if (c == '#') break;
      if (c == '\'' || c == '"') {
        if (i + 2 < line.size() && line[i + 1] == c && line[i + 2] == c) {
          state = c;
          i += 3;
        } else {
          single = c;
          ++i;
        }
        continue;
      }
      ++i;
    }
  };
  for (auto line : lines) {
    if (state.has_value()) return true;
    update(line);
  }
  return false;
}

bool contains_multiline_string_lines(const LineIndex& index,
                                     unsigned int from_line,
                                     unsigned int to_line_excl) {
  std::vector<string_view> lines;
  for (unsigned int line = from_line; line < to_line_excl; ++line) {
    const auto text = index.line_text(line);
    if (!text.has_value()) break;
    lines.push_back(*text);
  }
  return contains_multiline_string(lines);
}

std::optional<std::vector<string_view>> span_lines(const LineIndex& index,
                                                   unsigned int line_start,
                                                   unsigned int line_end) {
  if (line_start == 0 || line_end < line_start) return std::nullopt;
  std::vector<string_view> lines;
  for (unsigned int line = line_start; line <= line_end; ++line) {
    const auto text = index.line_text(line);
    if (!text.has_value()) return std::nullopt;
    lines.push_back(*text);
  }
  return lines;
}

std::optional<std::vector<string>> reindented(
  const std::vector<string_view>& lines, const string& from, const string& to) {
  std::vector<string> out;
  out.reserve(lines.size());
  for (auto line : lines) {
    if (trim_copy(line).empty()) {
      out.emplace_back();
      continue;
    }
    if (line.starts_with(from)) {
      out.push_back(to + string(line.substr(from.size())));
      continue;
    }
    if (is_code_line(line)) return std::nullopt;
    out.emplace_back(line);
  }
  return out;
}

// Returns true when `text` contains a top-level operator/token word outside
// brackets and string literals.
bool has_top_level_word(string_view text, string_view word) {
  int depth = 0;
  std::optional<char> quote;
  bool triple = false;
  for (size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (quote.has_value()) {
      if (c == '\\') {
        ++i;
        continue;
      }
      if (c == *quote) {
        const bool closes = triple && i + 2 < text.size() &&
                            text[i + 1] == *quote && text[i + 2] == *quote;
        if (triple) {
          if (closes) {
            quote.reset();
            i += 2;
          }
        } else {
          quote.reset();
        }
      }
      continue;
    }
    if (c == '#') break;
    if (c == '\'' || c == '"') {
      const bool is_triple =
        i + 2 < text.size() && text[i + 1] == c && text[i + 2] == c;
      quote = c;
      triple = is_triple;
      if (is_triple) i += 2;
      continue;
    }
    if (c == '(' || c == '[' || c == '{') {
      ++depth;
      continue;
    }
    if (c == ')' || c == ']' || c == '}') {
      --depth;
      continue;
    }
    if (depth == 0 && starts_word(text, i, word)) return true;
  }
  return false;
}

bool has_top_level_operator(string_view text, string_view op) {
  int depth = 0;
  std::optional<char> quote;
  bool triple = false;
  for (size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (quote.has_value()) {
      if (c == '\\') {
        ++i;
        continue;
      }
      if (c == *quote) {
        const bool closes = triple && i + 2 < text.size() &&
                            text[i + 1] == *quote && text[i + 2] == *quote;
        if (triple) {
          if (closes) {
            quote.reset();
            i += 2;
          }
        } else {
          quote.reset();
        }
      }
      continue;
    }
    if (c == '#') break;
    if (c == '\'' || c == '"') {
      const bool is_triple =
        i + 2 < text.size() && text[i + 1] == c && text[i + 2] == c;
      quote = c;
      triple = is_triple;
      if (is_triple) i += 2;
      continue;
    }
    if (c == '(' || c == '[' || c == '{') {
      ++depth;
      continue;
    }
    if (c == ')' || c == ']' || c == '}') {
      --depth;
      continue;
    }
    if (depth == 0 && i + op.size() <= text.size() &&
        text.substr(i, op.size()) == op)
      return true;
  }
  return false;
}

bool has_top_level_comma(string_view text) {
  int depth = 0;
  std::optional<char> quote;
  for (size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (quote.has_value()) {
      if (c == '\\') {
        ++i;
        continue;
      }
      if (c == *quote) quote.reset();
      continue;
    }
    if (c == '\'' || c == '"') {
      quote = c;
      continue;
    }
    if (c == '(' || c == '[' || c == '{')
      ++depth;
    else if (c == ')' || c == ']' || c == '}')
      --depth;
    else if (c == ',' && depth == 0)
      return true;
  }
  return false;
}

bool is_whole_parenthesized(string_view text) {
  if (text.size() < 2 || text.front() != '(' || text.back() != ')')
    return false;
  int depth = 0;
  std::optional<char> quote;
  for (size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (quote.has_value()) {
      if (c == '\\') {
        ++i;
        continue;
      }
      if (c == *quote) quote.reset();
      continue;
    }
    if (c == '\'' || c == '"') {
      quote = c;
      continue;
    }
    if (c == '(')
      ++depth;
    else if (c == ')') {
      --depth;
      if (depth == 0 && i + 1 < text.size()) return false;
    }
  }
  return depth == 0;
}

string without_grouping_parens(string_view raw) {
  string text = trim_copy(raw);
  while (is_whole_parenthesized(text)) {
    const string inner =
      trim_copy(string_view(text).substr(1, text.size() - 2));
    if (has_top_level_comma(inner)) break;
    text = inner;
  }
  return text;
}

string parenthesized(string_view text) {
  string trimmed = trim_copy(text);
  if (is_whole_parenthesized(trimmed)) return trimmed;
  return "(" + trimmed + ")";
}

bool needs_parens_for_and(const string& condition) {
  const string trimmed = trim_copy(condition);
  if (trimmed.empty()) return true;
  if (is_whole_parenthesized(trimmed)) return false;
  if (has_top_level_word(trimmed, "or")) return true;
  if (has_top_level_word(trimmed, "lambda")) return true;
  if (has_top_level_operator(trimmed, ":=")) return true;
  if (has_top_level_word(trimmed, "if") && has_top_level_word(trimmed, "else"))
    return true;
  return false;
}

string combine_conditions_chain(const std::vector<string>& conditions) {
  string out;
  for (size_t i = 0; i < conditions.size(); ++i) {
    if (i > 0) out += " and ";
    if (needs_parens_for_and(conditions[i]))
      out += "(" + conditions[i] + ")";
    else
      out += conditions[i];
  }
  return out;
}

string negate_condition(const string& condition, TSParser* parser) {
  const string core = without_grouping_parens(condition);
  if (core.empty()) return "not ()";
  auto parse_condition = [&](const string& text) -> std::pair<TSTree*, TSNode> {
    if (parser == nullptr) return {nullptr, TSNode{}};
    const string snippet = "if " + text + ":\n    pass\n";
    TSTree* tree = ts_parser_parse_string(
      parser, nullptr, snippet.data(), static_cast<uint32_t>(snippet.size()));
    if (tree == nullptr) return {nullptr, TSNode{}};
    TSNode root = ts_tree_root_node(tree);
    if (ts_node_has_error(root)) {
      ts_tree_delete(tree);
      return {nullptr, TSNode{}};
    }
    TSNode if_node{};
    const uint32_t count = ts_node_named_child_count(root);
    for (uint32_t i = 0; i < count; ++i) {
      TSNode child = ts_node_named_child(root, i);
      if (node_type(child) == "if_statement") {
        if_node = child;
        break;
      }
    }
    TSNode condition_node =
      ts_node_is_null(if_node) ? TSNode{} : field(if_node, "condition");
    if (ts_node_is_null(condition_node)) {
      ts_tree_delete(tree);
      return {nullptr, TSNode{}};
    }
    return {tree, condition_node};
  };

  auto [tree, condition_node] = parse_condition(core);
  if (tree == nullptr) return "not (" + core + ")";

  std::string result;
  const string root_type = node_type(condition_node);
  if (root_type == "not_operator") {
    const string operand =
      without_grouping_parens(trim_copy(string_view(core).substr(3)));
    if (operand.empty()) {
      result = "not (" + core + ")";
    } else if (is_whole_parenthesized(operand)) {
      result = operand;
    } else {
      auto [operand_tree, operand_node] = parse_condition(operand);
      if (operand_tree == nullptr) {
        result = "(" + operand + ")";
      } else {
        const string operand_type = node_type(operand_node);
        const bool low_precedence =
          operand_type == "conditional_expression" ||
          operand_type == "lambda" || operand_type == "named_expression" ||
          operand_type == "yield" || operand_type == "expression_list" ||
          operand_type == "list_splat" || operand_type == "dictionary_splat" ||
          operand_type == "starred_expression" || operand_type == "tuple";
        result = low_precedence ? parenthesized(operand) : operand;
        ts_tree_delete(operand_tree);
      }
    }
  } else if (root_type == "comparison_operator" &&
             ts_node_named_child_count(condition_node) == 2) {
    TSNode left = ts_node_named_child(condition_node, 0);
    TSNode right = ts_node_named_child(condition_node, 1);
    constexpr uint32_t prefix = 3;  // length of "if "
    const size_t left_end =
      ts_node_end_byte(left) >= prefix ? ts_node_end_byte(left) - prefix : 0;
    const size_t right_start = ts_node_start_byte(right) >= prefix
                                 ? ts_node_start_byte(right) - prefix
                                 : core.size();
    string op;
    if (left_end <= right_start && right_start <= core.size()) {
      for (char c : string_view(core).substr(left_end, right_start - left_end))
        if (c != ' ' && c != '\t') op.push_back(c);
    }
    string inverse;
    if (op == "in")
      inverse = "not in";
    else if (op == "notin")
      inverse = "in";
    else if (op == "is")
      inverse = "is not";
    else if (op == "isnot")
      inverse = "is";
    if (!inverse.empty()) {
      const string snippet = "if " + core + ":\n    pass\n";
      const string left_text = trim_copy(node_text(snippet, left));
      const string right_text = trim_copy(node_text(snippet, right));
      result = left_text + " " + inverse + " " + right_text;
    } else {
      result = "not " + parenthesized(core);
    }
  } else {
    const bool high_precedence =
      root_type != "boolean_operator" &&
      root_type != "conditional_expression" && root_type != "lambda" &&
      root_type != "named_expression" && root_type != "yield" &&
      root_type != "list_splat" && root_type != "dictionary_splat" &&
      root_type != "starred_expression" && root_type != "comparison_operator";
    result = high_precedence ? "not " + core : "not " + parenthesized(core);
  }
  ts_tree_delete(tree);
  return result;
}

// ---------------------------------------------------------------------------
// Python function context and C005 binding checks.

struct FunctionContext {
  bool known{false};
  TSNode def{};
  TSNode top{};
  string top_kind;
  unsigned int def_line{0};
  unsigned int start_line{0};
  unsigned int insertion_before_line{0};
  unsigned int def_indent{0};
  string name;
};

string function_name_of(TSNode def, const string& source) {
  TSNode name = field(def, "name");
  if (ts_node_is_null(name)) return {};
  return string(node_text(source, name));
}

void collect_function_contexts(TSNode node, const string& source,
                               const LineIndex& index, const string& qual,
                               const string& top_kind, TSNode top,
                               std::map<unsigned int, FunctionContext>& out,
                               bool top_level) {
  if (ts_node_is_null(node)) return;
  const string type = node_type(node);
  if (type == "decorated_definition") {
    TSNode def = field(node, "definition");
    if (ts_node_is_null(def)) return;
    const string def_type = node_type(def);
    if (def_type == "function_definition") {
      FunctionContext ctx;
      ctx.known = true;
      ctx.def = def;
      ctx.top = top_level ? node : top;
      ctx.top_kind = top_level ? "def" : top_kind;
      ctx.start_line = node_line_start(node);
      ctx.def_line = node_line_start(def);
      ctx.insertion_before_line =
        top_level ? ctx.start_line : node_line_start(top);
      ctx.def_indent = indentation_count(
        index.line_text(ctx.def_line).value_or(string_view{}));
      string name = function_name_of(def, source);
      ctx.name = qual.empty() ? name : qual + "::" + name;
      out[ctx.start_line] = ctx;
      return;
    }
    if (def_type == "class_definition") {
      const string name = function_name_of(def, source);
      const string new_qual = qual.empty() ? name : qual + "::" + name;
      TSNode new_top = top_level ? node : top;
      const string new_kind =
        top_level ? "class" : (top_kind.empty() ? "class" : top_kind);
      collect_function_contexts(field(def, "body"), source, index, new_qual,
                                new_kind, new_top, out, false);
      return;
    }
    return;
  }
  if (type == "function_definition") {
    FunctionContext ctx;
    ctx.known = true;
    ctx.def = node;
    ctx.top = top_level ? node : top;
    ctx.top_kind = top_level ? "def" : top_kind;
    ctx.start_line = node_line_start(node);
    ctx.def_line = node_line_start(node);
    ctx.insertion_before_line =
      top_level ? ctx.start_line : node_line_start(top);
    ctx.def_indent =
      indentation_count(index.line_text(ctx.def_line).value_or(string_view{}));
    string name = function_name_of(node, source);
    ctx.name = qual.empty() ? name : qual + "::" + name;
    out[ctx.start_line] = ctx;
    return;
  }
  if (type == "class_definition") {
    const string name = function_name_of(node, source);
    const string new_qual = qual.empty() ? name : qual + "::" + name;
    TSNode new_top = top_level ? node : top;
    const string new_kind =
      top_level ? "class" : (top_kind.empty() ? "class" : top_kind);
    collect_function_contexts(field(node, "body"), source, index, new_qual,
                              new_kind, new_top, out, false);
    return;
  }
  const bool compound = type == "module" || type == "block" ||
                        type == "if_statement" || type == "elif_clause" ||
                        type == "else_clause" || type == "for_statement" ||
                        type == "while_statement" || type == "try_statement" ||
                        type == "except_clause" || type == "finally_clause" ||
                        type == "with_statement" || type == "match_statement" ||
                        type == "case_clause";
  if (!compound) return;
  const string next_kind = top_level && type != "module" ? "other" : top_kind;
  TSNode next_top = top_level && type != "module" ? node : top;
  const uint32_t count = ts_node_named_child_count(node);
  for (uint32_t i = 0; i < count; ++i) {
    TSNode child = ts_node_named_child(node, i);
    if (ts_node_is_extra(child)) continue;
    collect_function_contexts(child, source, index, qual, next_kind, next_top,
                              out, false);
  }
}

bool identifier_node(TSNode node) {
  return !ts_node_is_null(node) && is_identifier_node_type(node_type(node));
}

void add_identifier_node(TSNode node, const string& source,
                         std::set<string>& names) {
  if (!identifier_node(node)) return;
  const string name(node_text(source, node));
  if (!name.empty()) names.insert(name);
}

void collect_target_names(TSNode node, const string& source,
                          std::set<string>& names) {
  if (ts_node_is_null(node) || ts_node_is_extra(node)) return;
  const string type = node_type(node);
  if (is_identifier_node_type(type)) {
    add_identifier_node(node, source, names);
    return;
  }
  if (type == "pattern_list" || type == "tuple_pattern" ||
      type == "list_pattern" || type == "tuple" || type == "list" ||
      type == "parenthesized_expression" || type == "expression_list" ||
      type == "list_splat_pattern" || type == "dictionary_splat_pattern" ||
      type == "expression" || type == "as_pattern_target") {
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < count; ++i)
      collect_target_names(ts_node_named_child(node, i), source, names);
  }
  // Attributes and subscripts are not target names.
}

void collect_assignment_target_names(TSNode node, const string& source,
                                     std::set<string>& names,
                                     bool require_value) {
  if (ts_node_is_null(node)) return;
  const string type = node_type(node);
  if (type == "assignment") {
    TSNode right = field(node, "right");
    if (require_value && ts_node_is_null(right)) return;
    collect_target_names(field(node, "left"), source, names);
    if (!ts_node_is_null(right) && node_type(right) == "assignment")
      collect_assignment_target_names(right, source, names, require_value);
    return;
  }
  if (type == "augmented_assignment") {
    collect_target_names(field(node, "left"), source, names);
  }
}

void collect_parameter_names(TSNode node, const string& source,
                             std::set<string>& names) {
  if (ts_node_is_null(node) || ts_node_is_extra(node)) return;
  const string type = node_type(node);
  if (is_identifier_node_type(type)) {
    add_identifier_node(node, source, names);
    return;
  }
  if (type == "parameters" || type == "lambda_parameters" ||
      type == "parameter" || type == "tuple_pattern") {
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < count; ++i)
      collect_parameter_names(ts_node_named_child(node, i), source, names);
    return;
  }
  if (type == "default_parameter" || type == "typed_default_parameter") {
    collect_parameter_names(field(node, "name"), source, names);
    return;
  }
  if (type == "typed_parameter") {
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < count; ++i) {
      const char* field_name = ts_node_field_name_for_named_child(node, i);
      if (field_name != nullptr && string_view(field_name) == "type") continue;
      collect_parameter_names(ts_node_named_child(node, i), source, names);
    }
    return;
  }
  if (type == "list_splat_pattern" || type == "dictionary_splat_pattern")
    collect_target_names(node, source, names);
}

void collect_match_pattern_names(TSNode node, const string& source,
                                 std::set<string>& names) {
  if (ts_node_is_null(node) || ts_node_is_extra(node)) return;
  const string type = node_type(node);
  if (type == "dotted_name") {
    if (ts_node_named_child_count(node) == 1) {
      TSNode child = ts_node_named_child(node, 0);
      if (identifier_node(child)) {
        const string name(node_text(source, child));
        if (name != "_" && !name.empty()) names.insert(name);
      }
    }
    return;
  }
  if (is_identifier_node_type(type)) {
    const string name(node_text(source, node));
    if (name != "_" && !name.empty()) names.insert(name);
    return;
  }
  if (type == "case_pattern" || type == "list_pattern" ||
      type == "tuple_pattern" || type == "union_pattern" ||
      type == "splat_pattern") {
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < count; ++i)
      collect_match_pattern_names(ts_node_named_child(node, i), source, names);
    return;
  }
  if (type == "as_pattern" || type == "keyword_pattern" ||
      type == "class_pattern") {
    bool skipped_first_label = false;
    const bool skip_label =
      type == "keyword_pattern" ||
      (type == "class_pattern" &&
       node_type(ts_node_named_child(node, 0)) == "dotted_name");
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < count; ++i) {
      TSNode child = ts_node_named_child(node, i);
      if (type == "as_pattern" && ts_node_eq(child, field(node, "alias"))) {
        collect_target_names(child, source, names);
        continue;
      }
      if (skip_label && !skipped_first_label &&
          (node_type(child) == "dotted_name" || identifier_node(child))) {
        skipped_first_label = true;
        continue;
      }
      collect_match_pattern_names(child, source, names);
    }
    return;
  }
  if (type == "dict_pattern") {
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < count; ++i) {
      const char* field_name = ts_node_field_name_for_named_child(node, i);
      if (field_name != nullptr && string_view(field_name) == "key") continue;
      collect_match_pattern_names(ts_node_named_child(node, i), source, names);
    }
  }
}

void collect_import_names(TSNode node, const string& source,
                          std::set<string>& names) {
  const uint32_t count = ts_node_named_child_count(node);
  for (uint32_t i = 0; i < count; ++i) {
    TSNode child = ts_node_named_child(node, i);
    const char* field_name = ts_node_field_name_for_named_child(node, i);
    const string type = node_type(child);
    if (field_name != nullptr && string_view(field_name) == "module_name")
      continue;
    if (type == "wildcard_import") continue;
    if (type == "aliased_import") {
      TSNode alias = field(child, "alias");
      if (!ts_node_is_null(alias)) {
        add_identifier_node(alias, source, names);
      } else {
        TSNode name = field(child, "name");
        const string text(node_text(source, name));
        const size_t dot = text.find('.');
        const string first = text.substr(0, dot);
        if (!first.empty() && first != "*") names.insert(first);
      }
    } else if (type == "dotted_name") {
      const string text(node_text(source, child));
      const size_t dot = text.find('.');
      const string first = text.substr(0, dot);
      if (!first.empty() && first != "*") names.insert(first);
    }
  }
}

void collect_global_declarations(TSNode root, const string& source,
                                 std::set<string>& unsafe_names,
                                 std::set<string>& names) {
  std::vector<TSNode> stack{root};
  while (!stack.empty()) {
    TSNode node = stack.back();
    stack.pop_back();
    if (ts_node_is_null(node) || ts_node_is_extra(node)) continue;
    if (node_type(node) == "global_statement") {
      const uint32_t count = ts_node_named_child_count(node);
      for (uint32_t i = 0; i < count; ++i) {
        TSNode child = ts_node_named_child(node, i);
        if (!identifier_node(child)) continue;
        const string name(node_text(source, child));
        unsafe_names.insert(name);
        names.insert(name);
      }
      continue;
    }
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = count; i > 0; --i) {
      TSNode child = ts_node_named_child(node, i - 1);
      if (!ts_node_is_extra(child)) stack.push_back(child);
    }
  }
}

void collect_simple_bindings(TSNode stmt, const string& source,
                             std::set<string>& names) {
  const string type = node_type(stmt);
  if (type == "function_definition" || type == "class_definition") {
    add_identifier_node(field(stmt, "name"), source, names);
    return;
  }
  if (type == "decorated_definition") {
    TSNode definition = field(stmt, "definition");
    if (!ts_node_is_null(definition) &&
        (node_type(definition) == "function_definition" ||
         node_type(definition) == "class_definition"))
      add_identifier_node(field(definition, "name"), source, names);
    return;
  }
  if (type == "import_statement" || type == "import_from_statement" ||
      type == "future_import_statement") {
    collect_import_names(stmt, source, names);
    return;
  }
  if (type == "expression_statement") {
    const uint32_t count = ts_node_named_child_count(stmt);
    for (uint32_t i = 0; i < count; ++i) {
      TSNode child = ts_node_named_child(stmt, i);
      const string child_type = node_type(child);
      if (child_type == "assignment") {
        collect_assignment_target_names(child, source, names, true);
      } else if (child_type == "augmented_assignment") {
        collect_target_names(field(child, "left"), source, names);
      }
    }
  }
}

struct ModuleBindingsInfo {
  std::map<string, unsigned int> unconditional;
  std::set<string> any;
};

void walk_bindings(TSNode root, const string& source, bool function_mode,
                   std::set<string>& names, std::set<string>* unsafe_names,
                   std::vector<std::pair<unsigned int, unsigned int>>* scopes) {
  std::vector<TSNode> stack{root};
  auto push_children = [&](TSNode node, TSNode skip1 = TSNode{},
                           TSNode skip2 = TSNode{}) {
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = count; i > 0; --i) {
      TSNode child = ts_node_named_child(node, i - 1);
      if (ts_node_is_extra(child)) continue;
      if (!ts_node_is_null(skip1) && ts_node_eq(child, skip1)) continue;
      if (!ts_node_is_null(skip2) && ts_node_eq(child, skip2)) continue;
      stack.push_back(child);
    }
  };
  while (!stack.empty()) {
    TSNode node = stack.back();
    stack.pop_back();
    if (ts_node_is_null(node) || ts_node_is_extra(node)) continue;
    const string type = node_type(node);

    if (!function_mode &&
        (type == "function_definition" || type == "class_definition" ||
         type == "decorated_definition")) {
      if (unsafe_names != nullptr)
        collect_global_declarations(node, source, *unsafe_names, names);
      TSNode definition =
        type == "decorated_definition" ? field(node, "definition") : node;
      if (!ts_node_is_null(definition))
        add_identifier_node(field(definition, "name"), source, names);
      continue;
    }
    if (function_mode &&
        (type == "function_definition" || type == "class_definition" ||
         type == "decorated_definition")) {
      TSNode definition =
        type == "decorated_definition" ? field(node, "definition") : node;
      if (!ts_node_is_null(definition))
        add_identifier_node(field(definition, "name"), source, names);
      if (scopes != nullptr) {
        const unsigned int start = ts_node_start_point(node).row + 1;
        const unsigned int end = ts_node_end_point(node).row + 1;
        scopes->emplace_back(start, end);
      }
      push_children(node);
      continue;
    }
    if (type == "global_statement" || type == "nonlocal_statement") {
      const uint32_t count = ts_node_named_child_count(node);
      for (uint32_t i = 0; i < count; ++i) {
        TSNode child = ts_node_named_child(node, i);
        if (!identifier_node(child)) continue;
        const string name(node_text(source, child));
        names.insert(name);
        if (type == "global_statement" && unsafe_names != nullptr)
          unsafe_names->insert(name);
      }
      continue;
    }
    if (type == "delete_statement") {
      const uint32_t count = ts_node_named_child_count(node);
      for (uint32_t i = 0; i < count; ++i) {
        std::set<string> targets;
        collect_target_names(ts_node_named_child(node, i), source, targets);
        for (const auto& name : targets) {
          names.insert(name);
          if (unsafe_names != nullptr) unsafe_names->insert(name);
        }
      }
      continue;
    }
    if (type == "assignment" || type == "augmented_assignment") {
      collect_target_names(field(node, "left"), source, names);
      push_children(node, field(node, "left"));
      continue;
    }
    if (type == "named_expression") {
      add_identifier_node(field(node, "name"), source, names);
      push_children(node, field(node, "name"));
      continue;
    }
    if (type == "for_statement" || type == "for_in_clause") {
      collect_target_names(field(node, "left"), source, names);
      push_children(node);
      continue;
    }
    if (type == "as_pattern") {
      TSNode alias = field(node, "alias");
      if (!ts_node_is_null(alias)) {
        collect_target_names(alias, source, names);
        push_children(node, alias);
      } else {
        push_children(node);
      }
      continue;
    }
    if (type == "except_clause") {
      TSNode alias = field(node, "alias");
      if (!ts_node_is_null(alias)) collect_target_names(alias, source, names);
      push_children(node, alias);
      continue;
    }
    if (type == "lambda") {
      if (function_mode)
        collect_parameter_names(field(node, "parameters"), source, names);
      push_children(node);
      continue;
    }
    if (type == "import_statement" || type == "import_from_statement" ||
        type == "future_import_statement") {
      collect_import_names(node, source, names);
      continue;
    }
    if (type == "case_clause") {
      const uint32_t count = ts_node_named_child_count(node);
      TSNode guard = field(node, "guard");
      TSNode consequence = field(node, "consequence");
      for (uint32_t i = 0; i < count; ++i) {
        TSNode child = ts_node_named_child(node, i);
        if (node_type(child) == "case_pattern") {
          collect_match_pattern_names(child, source, names);
          continue;
        }
        if ((!ts_node_is_null(guard) && ts_node_eq(child, guard)) ||
            (!ts_node_is_null(consequence) && ts_node_eq(child, consequence)))
          stack.push_back(child);
      }
      continue;
    }
    push_children(node);
  }
}

ModuleBindingsInfo build_module_bindings(TSNode root, const string& source) {
  ModuleBindingsInfo info;
  const uint32_t count = ts_node_named_child_count(root);
  for (uint32_t i = 0; i < count; ++i) {
    TSNode top = ts_node_named_child(root, i);
    if (ts_node_is_extra(top)) continue;
    std::set<string> names;
    collect_simple_bindings(top, source, names);
    const unsigned int line = ts_node_start_point(top).row + 1;
    for (const auto& name : names) info.unconditional.emplace(name, line);
  }
  std::set<string> unsafe_names;
  walk_bindings(root, source, false, info.any, &unsafe_names, nullptr);
  for (const auto& name : unsafe_names) info.unconditional.erase(name);
  return info;
}

struct FunctionBindings {
  bool available{false};
  unsigned int insert_before_line{0};
  std::set<string> params;
  std::set<string> bound;
  std::set<string> safe;
  std::set<string> shadowed;
  std::vector<std::pair<unsigned int, unsigned int>> nested_scopes;
};

FunctionBindings build_bindings(const FunctionContext& ctx,
                                const string& source,
                                const ModuleBindingsInfo& module) {
  FunctionBindings out;
  out.insert_before_line = ctx.insertion_before_line;
  collect_parameter_names(field(ctx.def, "parameters"), source, out.params);
  walk_bindings(field(ctx.def, "body"), source, true, out.bound, nullptr,
                &out.nested_scopes);
  for (const auto& param : out.params) out.shadowed.insert(param);
  for (const auto& name : out.bound) out.shadowed.insert(name);
  for (const auto& name : module.any) out.shadowed.insert(name);
  for (const auto& param : out.params) {
    if (!out.bound.contains(param)) out.safe.insert(param);
  }
  for (const auto& [name, line] : module.unconditional) {
    if (line <= ctx.insertion_before_line && !out.bound.contains(name))
      out.safe.insert(name);
  }
  out.available = ctx.known &&
                  (ctx.top_kind == "def" || ctx.top_kind == "class") &&
                  !ts_node_is_null(ctx.top);
  return out;
}

bool bindings_admit(const FunctionBindings& bindings, unsigned int line,
                    const std::vector<string>& free_names,
                    const std::vector<string>& builtins) {
  if (!bindings.available) return false;
  for (const auto& [start, end] : bindings.nested_scopes)
    if (start <= line && line <= end) return false;
  for (const auto& name : free_names)
    if (!bindings.safe.contains(name)) return false;
  for (const auto& name : builtins)
    if (bindings.shadowed.contains(name)) return false;
  return true;
}

const std::set<string>& python_builtins() {
  static const std::set<string> builtins = {
    "__import__", "abs",       "aiter",      "all",          "anext",
    "any",        "ascii",     "bin",        "bool",         "breakpoint",
    "bytearray",  "bytes",     "callable",   "chr",          "classmethod",
    "compile",    "complex",   "delattr",    "dict",         "dir",
    "divmod",     "enumerate", "eval",       "exec",         "filter",
    "float",      "format",    "frozenset",  "getattr",      "globals",
    "hasattr",    "hash",      "help",       "hex",          "id",
    "input",      "int",       "isinstance", "issubclass",   "iter",
    "len",        "list",      "locals",     "map",          "max",
    "memoryview", "min",       "next",       "object",       "oct",
    "open",       "ord",       "pow",        "print",        "property",
    "range",      "repr",      "reversed",   "round",        "set",
    "setattr",    "slice",     "sorted",     "staticmethod", "str",
    "sum",        "super",     "tuple",      "type",         "vars",
    "zip",
  };
  return builtins;
}

struct ConditionNames {
  std::vector<string> free;
  std::vector<string> builtins;
  bool movable{true};
};

std::optional<ConditionNames> collect_condition_names(TSParser* parser,
                                                      const string& condition) {
  if (parser == nullptr) return std::nullopt;
  const string snippet = "if " + condition + ":\n    pass\n";
  TSTree* tree = ts_parser_parse_string(parser, nullptr, snippet.data(),
                                        static_cast<uint32_t>(snippet.size()));
  if (tree == nullptr) return std::nullopt;
  TSNode root = ts_tree_root_node(tree);
  if (ts_node_has_error(root)) {
    ts_tree_delete(tree);
    return std::nullopt;
  }
  TSNode condition_node{};
  const uint32_t count = ts_node_named_child_count(root);
  for (uint32_t i = 0; i < count; ++i) {
    TSNode child = ts_node_named_child(root, i);
    if (node_type(child) == "if_statement") {
      condition_node = field(child, "condition");
      break;
    }
  }
  if (ts_node_is_null(condition_node)) {
    ts_tree_delete(tree);
    return std::nullopt;
  }

  ConditionNames names;
  const auto& builtins = python_builtins();
  std::vector<TSNode> stack{condition_node};
  while (!stack.empty()) {
    TSNode node = stack.back();
    stack.pop_back();
    const string type = node_type(node);
    if (type == "named_expression" || type == "lambda" ||
        type == "list_comprehension" || type == "set_comprehension" ||
        type == "dictionary_comprehension" || type == "generator_expression") {
      ts_tree_delete(tree);
      return std::nullopt;
    }
    if (type == "attribute") {
      TSNode attr = field(node, "attribute");
      if (!ts_node_is_null(attr) && is_private_name(node_text(snippet, attr)))
        names.movable = false;
      TSNode object = field(node, "object");
      if (!ts_node_is_null(object)) stack.push_back(object);
      continue;
    }
    if (type == "keyword_argument") {
      TSNode value = field(node, "value");
      if (!ts_node_is_null(value)) stack.push_back(value);
      continue;
    }
    if (type == "await" || type == "yield") {
      names.movable = false;
    }
    if (is_identifier_node_type(type)) {
      const string_view text = node_text(snippet, node);
      if (text == "super" || text == "__class__" || is_private_name(text))
        names.movable = false;
      auto& group =
        builtins.contains(string(text)) ? names.builtins : names.free;
      const string name(text);
      if (std::ranges::find(group, name) == group.end()) group.push_back(name);
      continue;
    }
    const string_view text = node_text(snippet, node);
    if (type == "conditional_expression" &&
        ts_node_named_child_count(node) == 3) {
      // Ruff evaluation order is test, body, orelse.
      stack.push_back(ts_node_named_child(node, 2));
      stack.push_back(ts_node_named_child(node, 0));
      stack.push_back(ts_node_named_child(node, 1));
      continue;
    }
    const uint32_t child_count = ts_node_named_child_count(node);
    for (uint32_t i = child_count; i > 0; --i) {
      TSNode child = ts_node_named_child(node, i - 1);
      if (ts_node_is_extra(child)) continue;
      stack.push_back(child);
    }
    (void)text;
  }
  ts_tree_delete(tree);
  return names;
}

unsigned int detect_indent_step(const LineIndex& index,
                                unsigned int start_line) {
  const auto first = index.line_text(start_line);
  if (!first.has_value()) return 4;
  const unsigned int base = indentation_count(*first);
  for (unsigned int line = start_line + 1; line <= index.lines.size(); ++line) {
    const auto text = index.line_text(line);
    if (!text.has_value()) break;
    const string trimmed = trim_copy(*text);
    if (!trimmed.empty() && !trimmed.starts_with('#')) {
      const unsigned int indent = indentation_count(*text);
      if (indent > base) return indent - base;
      return 4;
    }
  }
  return 4;
}

std::set<string> collect_def_names(const string& source) {
  std::set<string> names;
  for (const auto& line : split_lines(source)) {
    const string trimmed = trim_copy(line);
    string rest;
    if (trimmed.starts_with("def "))
      rest = trimmed.substr(4);
    else if (trimmed.starts_with("async def "))
      rest = trimmed.substr(10);
    else
      continue;
    const size_t paren = rest.find('(');
    const string name = trim_copy(
      string_view(rest).substr(0, paren == string::npos ? rest.size() : paren));
    if (!name.empty()) names.insert(name);
  }
  return names;
}

bool line_opens_block(const string& trimmed) {
  if (!line_ends_with_statement_colon(trimmed)) return false;
  for (const char* head :
       {"def ", "class ", "async def ", "if ", "elif ", "else:", "for ",
        "async for ", "while ", "with ", "async with ", "try:", "except",
        "finally:", "match ", "case "}) {
    if (trimmed.starts_with(head)) return true;
  }
  return false;
}

bool is_continuation_header(const string& trimmed) {
  return trimmed.starts_with("elif ") || trimmed.starts_with("else:") ||
         trimmed.starts_with("except") || trimmed.starts_with("finally:") ||
         trimmed.starts_with("case ");
}

std::optional<std::vector<unsigned int>> enclosing_header_indices(
  const LineIndex& index, unsigned int start_line) {
  const auto start_text = index.line_text(start_line);
  if (!start_text.has_value()) return std::nullopt;
  std::vector<unsigned int> headers;
  unsigned int current_indent = indentation_count(*start_text);
  bool expect_chain_opener = false;
  unsigned int line_no = start_line;
  while (line_no > 1) {
    --line_no;
    const auto text_opt = index.line_text(line_no);
    if (!text_opt.has_value()) return std::nullopt;
    const string trimmed = trim_copy(*text_opt);
    if (trimmed.empty() || trimmed.starts_with('#')) continue;
    const unsigned int indent = indentation_count(*text_opt);
    if (indent > current_indent) continue;
    if (trimmed.starts_with('@')) continue;
    if (!line_opens_block(trimmed)) return std::nullopt;
    if (expect_chain_opener) {
      if (indent != current_indent) return std::nullopt;
      headers.push_back(line_no);
      if (!is_continuation_header(trimmed)) {
        expect_chain_opener = false;
        if (indent == 0) {
          std::ranges::reverse(headers);
          return headers;
        }
      }
      continue;
    }
    if (indent == current_indent) return std::nullopt;
    headers.push_back(line_no);
    current_indent = indent;
    if (is_continuation_header(trimmed)) {
      expect_chain_opener = true;
    } else if (indent == 0) {
      std::ranges::reverse(headers);
      return headers;
    }
  }
  return std::nullopt;
}

bool directly_follows(const LineIndex& index, unsigned int item_line,
                      unsigned int prev_line) {
  for (unsigned int line = prev_line + 1; line < item_line; ++line) {
    const auto text = index.line_text(line);
    const string trimmed = text.has_value() ? trim_copy(*text) : string();
    if (!trimmed.empty() && !trimmed.starts_with('#')) return false;
  }
  return true;
}

string render_statement_context(const std::vector<unsigned int>& headers,
                                const LineIndex& index, unsigned int start_line,
                                unsigned int indent_step,
                                const string& call_text) {
  const auto start_text = index.line_text(start_line);
  const unsigned int call_indent =
    start_text.has_value() ? indentation_count(*start_text) : 0;
  string out;
  std::optional<unsigned int> prev_line;
  for (unsigned int header_line : headers) {
    const auto header_opt = index.line_text(header_line);
    const string header_text =
      header_opt.has_value() ? string(*header_opt) : string();
    const unsigned int header_indent = indentation_count(header_text);
    if (prev_line.has_value()) {
      const auto prev_text = index.line_text(*prev_line);
      const unsigned int prev_indent =
        prev_text.has_value() ? indentation_count(*prev_text) : 0;
      if (header_indent == prev_indent)
        out += string(prev_indent + indent_step, ' ') + "...\n";
      else if (!directly_follows(index, header_line, *prev_line))
        out += string(header_indent, ' ') + "...\n";
    }
    out += header_text;
    out.push_back('\n');
    prev_line = header_line;
  }
  if (prev_line.has_value()) {
    const auto prev_text = index.line_text(*prev_line);
    const unsigned int prev_indent =
      prev_text.has_value() ? indentation_count(*prev_text) : 0;
    if (call_indent > prev_indent &&
        !directly_follows(index, start_line, *prev_line))
      out += string(call_indent, ' ') + "...\n";
  }
  out += string(call_indent, ' ') + call_text + "\n";
  out += string(call_indent + indent_step, ' ') + "...\n";
  out += string(call_indent, ' ') + "...\n";
  return out;
}

std::optional<CodeSuggestion> generate_predicate_suggestion(
  const PyRegion& region, const string& source, const LineIndex& index,
  TSParser* parser, const std::set<string>& def_names,
  const FunctionContext* context, const ModuleBindingsInfo& module_bindings) {
  const auto line_opt = index.line_text(region.line_start);
  if (!line_opt.has_value()) return std::nullopt;
  const string line = string(*line_opt);
  const string trimmed = trim_copy(line);
  string keyword;
  if (trimmed.starts_with("if "))
    keyword = "if";
  else if (trimmed.starts_with("while "))
    keyword = "while";
  else
    return std::nullopt;
  const HeaderParts header = split_header(trimmed);
  if (!header.ok) return std::nullopt;
  const string condition = header.condition;
  const string after_colon = header.rest;
  auto names_opt = collect_condition_names(parser, condition);
  if (!names_opt.has_value()) return std::nullopt;
  const ConditionNames& names = *names_opt;
  const unsigned int indent_step = detect_indent_step(index, region.line_start);
  const string helper_body_indent(indent_step, ' ');
  string func_name = "_check_condition_L" + std::to_string(region.line_start);
  while (def_names.contains(func_name)) func_name.push_back('_');
  string parameters_text;
  for (size_t i = 0; i < names.free.size(); ++i) {
    if (i > 0) parameters_text += ", ";
    parameters_text += names.free[i];
  }
  const string call_text =
    keyword + " " + func_name + "(" + parameters_text + "):";
  const string helper = "def " + func_name + "(" + parameters_text + "):\n" +
                        helper_body_indent + "return " + condition + "\n";
  const string description =
    "Extract condition into named predicate function `" + func_name + "`";
  const string indent = indentation_of(line);

  if (context != nullptr && names.movable &&
      region.line_end == region.line_start) {
    const FunctionBindings bindings =
      build_bindings(*context, source, module_bindings);
    if (bindings_admit(bindings, region.line_start, names.free,
                       names.builtins)) {
      CodeSuggestion suggestion;
      suggestion.replacement = indent + call_text + after_colon;
      suggestion.applicability = Applicability::MachineApplicable;
      suggestion.spliceable = true;
      suggestion.description = description;
      suggestion.insertions.push_back(CodeInsertion{
        .before_line = bindings.insert_before_line,
        .text = helper + "\n\n",
      });
      return suggestion;
    }
  }

  string statement_context;
  if (auto headers = enclosing_header_indices(index, region.line_start);
      headers.has_value()) {
    statement_context = render_statement_context(
      *headers, index, region.line_start, indent_step, call_text);
  } else {
    statement_context = call_text + "\n" + helper_body_indent + "...";
  }
  CodeSuggestion suggestion;
  suggestion.replacement = helper + "\n" + statement_context;
  suggestion.applicability = Applicability::MachineApplicable;
  suggestion.spliceable = false;
  suggestion.description = description;
  return suggestion;
}

// ---------------------------------------------------------------------------
// Individual rules.

std::optional<RefactorPlan> check_c001(const PyRegion& region,
                                       unsigned int complexity) {
  if (region.kind != PyRegionKind::If || region.nesting < 2 || region.total < 4)
    return std::nullopt;
  const auto& meta = metadata_for("C001");
  RefactorPlan plan = base_plan(meta, complexity);
  plan.title = "Flatten nested condition block with guard clauses";
  plan.line_start = region.line_start;
  plan.line_end = region.line_end;
  plan.column_start = region.column_start;
  plan.estimated_reduction = region.nesting;
  plan.estimated_complexity_after =
    complexity > region.nesting ? complexity - region.nesting : 0;
  plan.explanation =
    "Deeply nested conditions are hard to follow. Using guard clauses with "
    "early returns reduces cognitive load by keeping the main path at a lower "
    "indentation level.";
  plan.help =
    "Invert the outer condition and exit early - `return` from the function, "
    "or `continue`/`break` when the block sits inside a loop. Move the main "
    "success path one indentation level left. Repeat for inner nested "
    "conditions where safe.";
  return plan;
}

std::vector<const PyRegion*> collect_loop_if_chain(const PyRegion& region) {
  std::vector<const PyRegion*> chain;
  const PyRegion* first = nullptr;
  for (const auto& child : region.children)
    if (child.kind == PyRegionKind::If) {
      first = &child;
      break;
    }
  while (first != nullptr) {
    chain.push_back(first);
    if (first->children.size() == 1 &&
        first->children[0].kind == PyRegionKind::If && !first->has_else &&
        !first->children[0].has_else &&
        first->children[0].line_end == first->line_end) {
      first = &first->children[0];
    } else {
      first = nullptr;
    }
  }
  return chain;
}

std::optional<CodeSuggestion> generate_loop_guard_suggestion(
  const PyRegion& region, const LineIndex& index, TSParser* parser) {
  const auto chain = collect_loop_if_chain(region);
  if (chain.empty()) return std::nullopt;
  const PyRegion* head = chain[0];
  if (region.has_else || head->has_else || head->line_end != region.line_end)
    return std::nullopt;
  const auto lines_opt = span_lines(index, region.line_start, region.line_end);
  if (!lines_opt.has_value()) return std::nullopt;
  const auto& lines = *lines_opt;
  const unsigned int base = region.line_start;
  auto span_idx = [&](unsigned int line) -> std::optional<size_t> {
    if (line < base) return std::nullopt;
    const size_t idx = line - base;
    if (idx >= lines.size()) return std::nullopt;
    return idx;
  };
  std::vector<size_t> headers;
  for (const PyRegion* member : chain) {
    auto idx = span_idx(member->line_start);
    if (!idx.has_value()) return std::nullopt;
    headers.push_back(*idx);
  }
  struct Guard {
    size_t header{0};
    string condition;
    string comment;
  };
  std::vector<Guard> guards;
  for (size_t header : headers) {
    const string line = trim_copy(lines[header]);
    const auto condition = extract_condition_from_line(line);
    const auto comment = header_comment(line);
    if (!condition.has_value() || !comment.has_value()) break;
    guards.push_back(
      Guard{.header = header, .condition = *condition, .comment = *comment});
  }
  if (guards.empty()) return std::nullopt;
  const size_t head_idx = headers[0];
  const string head_prefix = indentation_of(lines[head_idx]);
  // First body line after the loop header.
  size_t header_end = lines.size();
  for (size_t i = 0; i < lines.size(); ++i) {
    if (line_ends_with_statement_colon(lines[i])) {
      header_end = i;
      break;
    }
  }
  std::optional<string_view> body_first;
  if (header_end + 1 < lines.size()) {
    const std::vector<string_view> rest(
      lines.begin() + static_cast<std::ptrdiff_t>(header_end + 1), lines.end());
    body_first = first_code_line(rest);
  }
  if (!body_first.has_value() || indentation_of(*body_first) != head_prefix)
    return std::nullopt;
  std::vector<string_view> after_head(
    lines.begin() + static_cast<std::ptrdiff_t>(head_idx + 1), lines.end());
  if (contains_multiline_string(after_head)) return std::nullopt;

  std::vector<string> body_prefixes;
  for (size_t i = 0; i < guards.size(); ++i) {
    if (i + 1 < headers.size()) {
      body_prefixes.push_back(indentation_of(lines[headers[i + 1]]));
    } else {
      if (guards[i].header + 1 >= lines.size()) return std::nullopt;
      std::vector<string_view> rest(
        lines.begin() + static_cast<std::ptrdiff_t>(guards[i].header + 1),
        lines.end());
      auto first = first_code_line(rest);
      if (!first.has_value()) return std::nullopt;
      body_prefixes.push_back(indentation_of(*first));
    }
  }
  if (headers.size() < guards.size()) {
    // Unreachable: guards only come from headers.
    return std::nullopt;
  }
  for (size_t i = 0; i < guards.size(); ++i) {
    const string header_prefix = indentation_of(lines[headers[i]]);
    const string& body_prefix = body_prefixes[i];
    if (!(body_prefix.size() > header_prefix.size() &&
          body_prefix.starts_with(header_prefix)))
      return std::nullopt;
  }
  const string continue_prefix =
    head_prefix + body_prefixes[0].substr(head_prefix.size());
  std::vector<string> result;
  for (size_t i = 0; i < head_idx && i < lines.size(); ++i)
    result.emplace_back(lines[i]);
  for (size_t i = 0; i < guards.size(); ++i) {
    const string guard_text = negate_condition(guards[i].condition, parser);
    string guard_line = head_prefix;
    guard_line += "if ";
    guard_line += guard_text;
    guard_line.push_back(':');
    guard_line += comment_suffix(guards[i].comment);
    result.push_back(std::move(guard_line));
    result.push_back(continue_prefix + "continue");
    const size_t body_start = guards[i].header + 1;
    const size_t body_end =
      i + 1 < guards.size() ? guards[i + 1].header : lines.size();
    if (body_start > lines.size() || body_end < body_start) return std::nullopt;
    std::vector<string_view> body(
      lines.begin() + static_cast<std::ptrdiff_t>(body_start),
      lines.begin() + static_cast<std::ptrdiff_t>(body_end));
    auto reindented_lines = reindented(body, body_prefixes[i], head_prefix);
    if (!reindented_lines.has_value()) return std::nullopt;
    result.insert(result.end(), reindented_lines->begin(),
                  reindented_lines->end());
  }
  string replacement;
  for (size_t i = 0; i < result.size(); ++i) {
    if (i > 0) replacement.push_back('\n');
    replacement += result[i];
  }
  CodeSuggestion suggestion;
  suggestion.replacement = std::move(replacement);
  suggestion.applicability = Applicability::MachineApplicable;
  suggestion.description = "Convert " + std::to_string(guards.size()) +
                           " nested conditions to continue guards";
  suggestion.spliceable = true;
  return suggestion;
}

std::optional<RefactorPlan> check_c002(const PyRegion& region,
                                       const LineIndex& index,
                                       unsigned int complexity,
                                       TSParser* parser) {
  if (region.kind != PyRegionKind::Loop || region.total < 5)
    return std::nullopt;
  const auto chain = collect_loop_if_chain(region);
  if (chain.empty()) return std::nullopt;
  const unsigned int base_nesting = chain[0]->nesting;
  unsigned int guard_savings = 0;
  for (const PyRegion* member : chain)
    guard_savings += member->nesting - base_nesting;
  const unsigned int remaining_bonus =
    static_cast<unsigned int>(chain.size()) *
    static_cast<unsigned int>(chain.back()->children.size());
  const unsigned int reduction = guard_savings + remaining_bonus;
  if (reduction == 0) return std::nullopt;
  auto suggestion = generate_loop_guard_suggestion(region, index, parser);
  const auto& meta = metadata_for("C002");
  RefactorPlan plan = base_plan(meta, complexity);
  plan.title = "Flatten loop body with continue guards";
  plan.line_start = region.line_start;
  plan.line_end = region.line_end;
  plan.column_start = region.column_start;
  plan.estimated_reduction = reduction;
  plan.estimated_complexity_after =
    complexity > reduction ? complexity - reduction : 0;
  plan.explanation =
    "Nested conditions inside loops add unnecessary indentation. Using "
    "continue guards keeps the main logic at a lower nesting level and makes "
    "the loop easier to follow.";
  if (suggestion.has_value()) {
    plan.suggestion = std::move(*suggestion);
  } else if (chain[0]->line_end != region.line_end) {
    plan.help =
      "A `continue` guard would also skip the statements that follow the "
      "nested block in the loop body. Extract the nested block into a helper "
      "function, or move those statements above it when their order allows.";
  } else {
    plan.help =
      "Add `if <negated condition>: continue` guards at the top of the loop "
      "body for each nested if condition, then dedent the remaining logic by "
      "one level per guard.";
  }
  return plan;
}

std::optional<RefactorPlan> check_c003(const PyRegion& region,
                                       unsigned int complexity) {
  const unsigned int line_count = region.line_end >= region.line_start
                                    ? region.line_end - region.line_start + 1
                                    : 0;
  if (region.total < 6 || line_count < 5) return std::nullopt;
  const unsigned int region_own_cost =
    region.structural + region.nesting + region.boolean;
  const unsigned int reduction =
    region.total > region_own_cost ? region.total - region_own_cost : 0;
  const auto& meta = metadata_for("C003");
  RefactorPlan plan = base_plan(meta, complexity);
  plan.title = "Extract complex block into helper function";
  plan.line_start = region.line_start;
  plan.line_end = region.line_end;
  plan.column_start = region.column_start;
  plan.estimated_reduction = reduction;
  plan.estimated_complexity_after =
    complexity > reduction ? complexity - reduction : 0;
  plan.explanation =
    "Complex code blocks should be extracted into named functions to improve "
    "readability and testability. The extracted function can be given a "
    "descriptive name that explains its purpose.";
  plan.help =
    "Extract lines " + std::to_string(region.line_start) + "-" +
    std::to_string(region.line_end) +
    " into a named helper function. Pass required values as parameters and "
    "return the result needed by the caller.";
  return plan;
}

bool simple_reference_text(const string& text) {
  if (text.empty()) return false;
  size_t start = 0;
  while (start < text.size()) {
    size_t end = start;
    while (
      end < text.size() &&
      (std::isalnum(static_cast<unsigned char>(text[end])) || text[end] == '_'))
      ++end;
    if (end == start) return false;
    if (std::isdigit(static_cast<unsigned char>(text[start]))) return false;
    if (end < text.size() && text[end] != '.') return false;
    if (end < text.size()) ++end;
    start = end;
    if (start == text.size()) break;
  }
  return !text.ends_with('.');
}

bool is_literal_text(const string& text) {
  const string t = trim_copy(text);
  if (t.empty()) return false;
  if (t == "True" || t == "False" || t == "None") return true;
  if ((t.front() == '"' && t.back() == '"') ||
      (t.front() == '\'' && t.back() == '\''))
    return true;
  for (char c : t)
    if (!(std::isdigit(static_cast<unsigned char>(c)) || c == '.' || c == 'e' ||
          c == 'E' || c == '+' || c == '-'))
      return false;
  return true;
}

std::optional<string> equality_dispatch_subject(const string& condition) {
  const string trimmed = trim_copy(condition);
  int depth = 0;
  std::optional<char> quote;
  size_t eq_pos = string::npos;
  size_t eq_len = 0;
  for (size_t i = 0; i + 1 < trimmed.size(); ++i) {
    const char c = trimmed[i];
    if (quote.has_value()) {
      if (c == '\\')
        ++i;
      else if (c == *quote)
        quote.reset();
      continue;
    }
    if (c == '\'' || c == '"') {
      quote = c;
      continue;
    }
    if (c == '(' || c == '[' || c == '{')
      ++depth;
    else if (c == ')' || c == ']' || c == '}')
      --depth;
    if (depth == 0 && trimmed[i] == '=' && trimmed[i + 1] == '=') {
      eq_pos = i;
      eq_len = 2;
      break;
    }
    if (depth == 0 &&
        (trimmed[i] == '<' || trimmed[i] == '>' || trimmed[i] == '!') &&
        trimmed[i + 1] == '=')
      return std::nullopt;
  }
  if (eq_pos == string::npos) return std::nullopt;
  string left = trim_copy(string_view(trimmed).substr(0, eq_pos));
  const string right = trim_copy(string_view(trimmed).substr(eq_pos + eq_len));
  if (!simple_reference_text(left) || !is_literal_text(right))
    return std::nullopt;
  return left;
}

std::optional<string> single_variable_equality_subject(const PyRegion& region,
                                                       const LineIndex& index) {
  const auto lines_opt = span_lines(index, region.line_start, region.line_end);
  if (!lines_opt.has_value() || lines_opt->empty()) return std::nullopt;
  const auto& lines = *lines_opt;
  const unsigned int base_indent = indentation_count(lines[0]);
  std::optional<string> subject;
  unsigned int clause_count = 0;
  for (auto line : lines) {
    if (indentation_count(line) != base_indent) continue;
    const string trimmed = trim_copy(line);
    if (!trimmed.starts_with("if ") && !trimmed.starts_with("elif ")) continue;
    const auto condition = extract_condition_from_line(trimmed);
    if (!condition.has_value()) return std::nullopt;
    const auto clause_subject = equality_dispatch_subject(*condition);
    if (!clause_subject.has_value()) return std::nullopt;
    ++clause_count;
    if (subject.has_value()) {
      if (*subject != *clause_subject) return std::nullopt;
    } else {
      subject = *clause_subject;
    }
  }
  if (clause_count >= 3) return subject;
  return std::nullopt;
}

std::optional<RefactorPlan> check_c004(const PyRegion& region,
                                       const LineIndex& index,
                                       unsigned int complexity) {
  if (region.kind != PyRegionKind::ElifChain || region.elif_count < 3)
    return std::nullopt;
  const unsigned int region_true_total = region.total + region.elif_count;
  const unsigned int branch_estimate = region.elif_count - 1;
  const unsigned int reduction = std::min(
    branch_estimate, region_true_total > 0 ? region_true_total - 1 : 0);
  if (reduction == 0) return std::nullopt;
  string help;
  if (auto subject = single_variable_equality_subject(region, index);
      subject.has_value()) {
    help = "This chain only compares `" + *subject +
           "` against literal values, so it can become `match " + *subject +
           ":` with one `case <value>:` per branch. Unlike an elif chain, a "
           "match statement's cost doesn't grow with the number of cases, so "
           "this actually reduces the measured complexity -- a dispatch "
           "dictionary would not.";
  } else {
    help = "Replace the " + std::to_string(region.elif_count) +
           "-branch chain with a dispatch dictionary mapping cases to handler "
           "functions. Each handler becomes independently testable.";
  }
  const auto& meta = metadata_for("C004");
  RefactorPlan plan = base_plan(meta, complexity);
  plan.title = "Split conditional dispatcher into handlers";
  plan.line_start = region.line_start;
  plan.line_end = region.line_end;
  plan.column_start = region.column_start;
  plan.estimated_reduction = reduction;
  plan.estimated_complexity_after =
    complexity > reduction ? complexity - reduction : 0;
  plan.explanation =
    "Long conditional chains are hard to maintain and extend. Splitting them "
    "into separate handlers makes each case independently testable and the "
    "dispatch logic clearer.";
  plan.help = help;
  return plan;
}

std::optional<RefactorPlan> check_c005(
  const PyRegion& region, const string& source, const LineIndex& index,
  TSParser* parser, const std::set<string>& def_names,
  const FunctionContext* context, const ModuleBindingsInfo& module_bindings,
  unsigned int complexity) {
  if (region.kind != PyRegionKind::BooleanCondition || region.boolean < 2)
    return std::nullopt;
  auto suggestion = generate_predicate_suggestion(
    region, source, index, parser, def_names, context, module_bindings);
  const auto& meta = metadata_for("C005");
  RefactorPlan plan = base_plan(meta, complexity);
  plan.title = "Extract complex condition into named predicate";
  plan.line_start = region.line_start;
  plan.line_end = region.line_end;
  plan.column_start = region.column_start;
  plan.estimated_reduction = region.bool_op_count;
  plan.estimated_complexity_after =
    complexity > region.bool_op_count ? complexity - region.bool_op_count : 0;
  plan.explanation =
    "Complex boolean expressions are hard to understand at a glance. "
    "Extracting them into named predicates makes the code self-documenting "
    "and easier to test.";
  if (suggestion.has_value())
    plan.suggestion = std::move(*suggestion);
  else
    plan.help =
      "Extract this boolean condition into a small named function that "
      "returns a bool, then call that function in place of the inline "
      "expression.";
  return plan;
}

const PyRegion* find_nested_try(const PyRegion& region) {
  for (const auto& child : region.children) {
    if (child.kind == PyRegionKind::Try) return &child;
    if (const auto* found = find_nested_try(child); found != nullptr)
      return found;
  }
  return nullptr;
}

std::optional<RefactorPlan> check_c011(const PyRegion& region,
                                       unsigned int complexity) {
  if (region.kind != PyRegionKind::Try) return std::nullopt;
  const PyRegion* nested = find_nested_try(region);
  if (nested == nullptr) return std::nullopt;
  const unsigned int reduction = std::max(nested->structural, 1u);
  const auto& meta = metadata_for("C011");
  RefactorPlan plan = base_plan(meta, complexity);
  plan.title = "Flatten nested try/except blocks";
  plan.line_start = region.line_start;
  plan.line_end = region.line_end;
  plan.column_start = region.column_start;
  plan.estimated_reduction = reduction;
  plan.estimated_complexity_after =
    complexity > reduction ? complexity - reduction : 0;
  plan.explanation =
    "Nested try/except blocks are confusing and hard to maintain. Consider "
    "merging them or extracting the inner block into a separate function "
    "with its own error handling.";
  plan.help =
    "Review if inner try/except can be merged with outer. Consider using a "
    "single try with multiple except clauses or extract inner try block into "
    "a helper function.";
  return plan;
}

std::vector<const PyRegion*> collect_if_chain(const PyRegion& region) {
  std::vector<const PyRegion*> chain{&region};
  const PyRegion* current = &region;
  while (true) {
    if (current->children.size() != 1) break;
    const PyRegion* child = &current->children[0];
    if (child->kind != PyRegionKind::If) break;
    if (current->has_else || child->has_else) break;
    chain.push_back(child);
    current = child;
  }
  return chain;
}

std::optional<CodeSuggestion> generate_collapsible_if_suggestion_chain(
  const PyRegion& outermost, const PyRegion& innermost,
  const std::vector<string>& conditions, const string& comment,
  const LineIndex& index) {
  const auto outer_opt = index.line_text(outermost.line_start);
  const auto inner_opt = index.line_text(innermost.line_start);
  if (!outer_opt.has_value() || !inner_opt.has_value()) return std::nullopt;
  const string outer_line = string(*outer_opt);
  const string inner_line = string(*inner_opt);
  const unsigned int inner_start = innermost.line_start + 1;
  const unsigned int inner_end_excl = innermost.line_end + 1;
  if (contains_multiline_string_lines(index, inner_start, inner_end_excl))
    return std::nullopt;
  const auto body_opt = span_lines(index, inner_start, innermost.line_end);
  if (!body_opt.has_value()) return std::nullopt;
  auto body_lines = reindented(*body_opt, indentation_of(inner_line),
                               indentation_of(outer_line));
  if (!body_lines.has_value()) return std::nullopt;
  const string combined = combine_conditions_chain(conditions);
  string replacement = indentation_of(outer_line) + "if " + combined + ":" +
                       comment_suffix(comment) + "\n";
  for (size_t i = 0; i < body_lines->size(); ++i) {
    if (i > 0) replacement.push_back('\n');
    replacement += (*body_lines)[i];
  }
  CodeSuggestion suggestion;
  suggestion.replacement = std::move(replacement);
  suggestion.applicability = Applicability::MachineApplicable;
  suggestion.spliceable = true;
  suggestion.description =
    "Merge nested conditions into `if " + combined + ":`";
  return suggestion;
}

std::optional<RefactorPlan> check_c007(const PyRegion& region,
                                       const string& source,
                                       const LineIndex& index, TSParser* parser,
                                       unsigned int complexity) {
  if (region.kind != PyRegionKind::If) return std::nullopt;
  const auto chain = collect_if_chain(region);
  if (chain.size() < 2) return std::nullopt;
  const PyRegion* innermost = chain.back();
  std::vector<string> conditions;
  std::vector<std::optional<string>> comments;
  bool conditions_extracted = true;
  for (const PyRegion* member : chain) {
    const auto line_opt = index.line_text(member->line_start);
    if (!line_opt.has_value()) {
      conditions_extracted = false;
      break;
    }
    const auto condition = extract_condition_from_line(trim_copy(*line_opt));
    const auto comment = header_comment(trim_copy(*line_opt));
    if (condition.has_value()) {
      conditions.push_back(*condition);
      comments.push_back(comment);
    } else {
      conditions_extracted = false;
      break;
    }
  }
  const PyRegion* outermost = chain[0];
  for (size_t i = 0; i < chain.size(); ++i) {
    if (i + 1 == chain.size()) break;
    const PyRegion* member = chain[i];
    const PyRegion* next = chain[i + 1];
    unsigned int body_start = member->line_start + 1;
    const auto start_line_opt = index.line_text(member->line_start);
    if (!start_line_opt.has_value() ||
        !extract_condition_from_line(trim_copy(*start_line_opt)).has_value()) {
      while (body_start < next->line_start) {
        const auto body_line = index.line_text(body_start);
        if (!body_line.has_value()) break;
        if (line_ends_with_statement_colon(*body_line)) {
          ++body_start;
          break;
        }
        ++body_start;
      }
    }
    unsigned int gap_line = body_start;
    while (gap_line < next->line_start) {
      const auto gap_text = index.line_text(gap_line);
      if (!gap_text.has_value()) break;
      if (!trim_copy(*gap_text).empty()) return std::nullopt;
      ++gap_line;
    }
    unsigned int tail_line = next->line_end + 1;
    while (tail_line <= member->line_end) {
      const auto tail_text = index.line_text(tail_line);
      if (!tail_text.has_value()) break;
      if (!trim_copy(*tail_text).empty()) return std::nullopt;
      ++tail_line;
    }
  }

  std::optional<CodeSuggestion> suggestion;
  std::optional<string> help;
  if (conditions_extracted) {
    std::optional<std::vector<string>> collected;
    bool any_none = false;
    std::vector<string> values;
    for (const auto& comment : comments) {
      if (!comment.has_value()) {
        any_none = true;
        break;
      }
      values.push_back(*comment);
    }
    if (any_none) {
      help =
        "Merge the nested if statements into a single `if <outer> and "
        "<inner>:` block, and move the inner body onto its own line below it.";
    } else {
      std::vector<string> written;
      for (const auto& value : values)
        if (!value.empty()) written.push_back(value);
      if (written.size() >= 2) {
        help =
          "Merge the nested if statements into a single `if <outer> and "
          "<inner>:` block, and decide by hand where the comments of the "
          "merged header lines belong.";
      } else {
        const string comment = written.empty() ? string() : written.front();
        suggestion = generate_collapsible_if_suggestion_chain(
          *outermost, *innermost, conditions, comment, index);
        if (!suggestion.has_value()) {
          help =
            "Merge the nested if statements into a single `if <outer> and "
            "<inner>:` block and dedent its body by hand. An automatic "
            "replacement would change a multi-line string literal or could "
            "not keep the indentation of the body consistent.";
        }
      }
    }
  } else {
    help =
      "Merge the nested if statements into a single `if <outer> and "
      "<inner>:` block. The exact condition text could not be extracted "
      "automatically (it may span multiple lines or contain content the "
      "parser could not confidently isolate) - combine the conditions with "
      "`and` manually.";
  }

  const unsigned int old_complexity = region.total;
  unsigned int boolean_count = 0;
  if (conditions_extracted) {
    const string combined = combine_conditions_chain(conditions);
    boolean_count = bool_count_text(parser, combined, region.nesting);
  } else {
    for (const PyRegion* member : chain) boolean_count += member->bool_op_count;
    boolean_count += static_cast<unsigned int>(chain.size()) - 1;
  }
  const unsigned int innermost_own =
    innermost->structural + innermost->nesting + innermost->boolean;
  const unsigned int remaining_cost =
    innermost->total > innermost_own ? innermost->total - innermost_own : 0;
  const unsigned int new_complexity =
    1 + region.nesting + boolean_count + remaining_cost;
  const unsigned int reduction =
    old_complexity > new_complexity ? old_complexity - new_complexity : 0;
  const auto& meta = metadata_for("C007");
  RefactorPlan plan = base_plan(meta, complexity);
  plan.title = chain.size() == 2 ? "Merge nested if statements"
                                 : "Merge " + std::to_string(chain.size()) +
                                     " nested if statements";
  plan.line_start = region.line_start;
  plan.line_end = region.line_end;
  plan.column_start = region.column_start;
  plan.estimated_reduction = reduction;
  plan.estimated_complexity_after =
    complexity > reduction ? complexity - reduction : 0;
  plan.explanation =
    "Nested if statements with a single body can be merged into a single if "
    "with combined conditions using 'and'. This reduces nesting and improves "
    "readability.";
  if (suggestion.has_value())
    plan.suggestion = std::move(*suggestion);
  else if (help.has_value())
    plan.help = *help;
  return plan;
}

// ---------------------------------------------------------------------------
// Plan selection, measurement, and provider.

bool plan_spliceable(const RefactorPlan& plan) {
  return plan.suggestion.has_value() && plan.suggestion->spliceable;
}

unsigned int effectiveness_of(const string& rule_id) {
  return metadata_for(rule_id).effectiveness;
}

void collect_plans(const std::vector<PyRegion>& regions, const string& source,
                   const LineIndex& index, TSParser* parser,
                   const RuleSet& active, const std::set<string>& def_names,
                   const FunctionContext* context,
                   const ModuleBindingsInfo& module_bindings,
                   unsigned int complexity, std::vector<RefactorPlan>& plans) {
  for (const auto& region : regions) {
    auto add_plan = [&](const char* id, std::optional<RefactorPlan> plan) {
      if (plan.has_value() && active.is_active(id))
        plans.push_back(std::move(*plan));
    };
    if (active.is_active("C001"))
      add_plan("C001", check_c001(region, complexity));
    if (active.is_active("C002"))
      add_plan("C002", check_c002(region, index, complexity, parser));
    if (active.is_active("C003"))
      add_plan("C003", check_c003(region, complexity));
    if (active.is_active("C004"))
      add_plan("C004", check_c004(region, index, complexity));
    if (active.is_active("C005"))
      add_plan("C005", check_c005(region, source, index, parser, def_names,
                                  context, module_bindings, complexity));
    if (active.is_active("C011"))
      add_plan("C011", check_c011(region, complexity));
    if (active.is_active("C007"))
      add_plan("C007", check_c007(region, source, index, parser, complexity));
    collect_plans(region.children, source, index, parser, active, def_names,
                  context, module_bindings, complexity, plans);
  }
}

std::string analysis_source_for_measurement(const string& decoded) {
  string out = decoded;
  size_t pos = out.starts_with("\xEF\xBB\xBF") ? 3u : 0u;
  for (int line_no = 0; line_no < 2 && pos < out.size(); ++line_no) {
    size_t end = pos;
    while (end < out.size() && out[end] != '\n' && out[end] != '\r') ++end;
    size_t p = pos;
    while (p < end && (out[p] == ' ' || out[p] == '\t' || out[p] == '\f')) ++p;
    if (p < end && out[p] == '#') {
      for (size_t i = p + 1; i + 6 <= end; ++i) {
        if (out.compare(i, 6, "coding") != 0) continue;
        size_t q = i + 6;
        while (q < end && (out[q] == ' ' || out[q] == '\t')) ++q;
        if (q < end && (out[q] == ':' || out[q] == '=')) {
          out[i] = 'x';
          break;
        }
      }
    }
    if (end >= out.size()) break;
    pos = (out[end] == '\r' && end + 1 < out.size() && out[end + 1] == '\n')
            ? end + 2
            : end + 1;
  }
  return out;
}

std::optional<unsigned int> measure_reduction(const RefactorPlan& plan,
                                              const CodeSuggestion& suggestion,
                                              const string& source,
                                              TSParser* parser,
                                              const RuleFunctionTarget& target,
                                              const LineIndex& index) {
  const auto start_opt = index.byte_of_line(plan.line_start);
  if (!start_opt.has_value()) return std::nullopt;
  const auto end_line_opt = index.byte_of_line(plan.line_end + 1);
  const size_t start = *start_opt;
  const size_t end = end_line_opt.has_value() ? *end_line_opt : source.size();
  if (start > end) return std::nullopt;
  const string newline = [&] {
    const size_t crlf = [&] {
      size_t count = 0;
      for (size_t i = 0; i + 1 < source.size(); ++i)
        if (source[i] == '\r' && source[i + 1] == '\n') ++count;
      return count;
    }();
    size_t lf = 0;
    size_t cr = 0;
    for (size_t i = 0; i < source.size(); ++i) {
      if (source[i] == '\n') {
        if (i > 0 && source[i - 1] == '\r') continue;
        ++lf;
      } else if (source[i] == '\r') {
        if (i + 1 < source.size() && source[i + 1] == '\n') continue;
        ++cr;
      }
    }
    if (cr > lf && cr > crlf) return string("\r");
    if (crlf > lf) return string("\r\n");
    return string("\n");
  }();
  string replacement;
  for (char c : suggestion.replacement) {
    if (c == '\r') continue;
    if (c == '\n')
      replacement += newline;
    else
      replacement.push_back(c);
  }
  while (replacement.size() >= newline.size() && replacement.ends_with(newline))
    replacement.resize(replacement.size() - newline.size());
  if (end < source.size() || source.ends_with('\n') || source.ends_with('\r'))
    replacement += newline;
  string spliced;
  spliced.reserve(source.size() + replacement.size());
  spliced.append(source, 0, start);
  spliced += replacement;
  spliced.append(source, end, source.size() - end);
  try {
    FileAnalysis analysis = analyze_file_complexity(
      analysis_source_for_measurement(spliced), parser, Language::Python,
      target.is_module, true, false, 0);
    if (target.is_module) {
      for (const auto& fn : analysis.functions)
        if (fn.name == "<module>")
          return plan.current_complexity > fn.complexity
                   ? plan.current_complexity - fn.complexity
                   : 0u;
      return std::nullopt;
    }
    const FunctionComplexity* containing = nullptr;
    for (const auto& fn : analysis.functions) {
      if (fn.name == "<module>") continue;
      const unsigned int line_start = fn.row + 1;
      if (line_start <= plan.line_start &&
          (containing == nullptr || line_start > containing->row + 1))
        containing = &fn;
    }
    if (containing == nullptr) return std::nullopt;
    return plan.current_complexity > containing->complexity
             ? plan.current_complexity - containing->complexity
             : 0u;
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

std::pair<std::vector<RefactorPlan>, unsigned int> analyze_regions(
  const std::vector<PyRegion>& regions, const string& source,
  const LineIndex& index, TSParser* parser, const RuleSet& active,
  const std::set<string>& def_names, const FunctionContext* context,
  const ModuleBindingsInfo& module_bindings, const RuleFunctionTarget& target,
  const string& path) {
  (void)path;
  std::vector<RefactorPlan> plans;
  collect_plans(regions, source, index, parser, active, def_names, context,
                module_bindings, target.complexity, plans);
  auto low_reduction = [](const RefactorPlan& plan) {
    return plan.estimated_reduction < 1;
  };
  plans.erase(std::ranges::remove_if(plans, low_reduction).begin(),
              plans.end());
  std::ranges::stable_sort(
    plans, [](const RefactorPlan& a, const RefactorPlan& b) {
      const bool a_splice = plan_spliceable(a);
      const bool b_splice = plan_spliceable(b);
      if (a_splice != b_splice) return a_splice;
      const unsigned int a_eff = effectiveness_of(a.rule_id);
      const unsigned int b_eff = effectiveness_of(b.rule_id);
      if (a_eff != b_eff) return a_eff > b_eff;
      if (a.estimated_reduction != b.estimated_reduction)
        return a.estimated_reduction > b.estimated_reduction;
      return a.line_start < b.line_start;
    });
  std::map<unsigned int, unsigned int> taken;
  std::vector<RefactorPlan> selected;
  for (auto& plan : plans) {
    bool overlaps = false;
    const auto it = taken.upper_bound(plan.line_end);
    if (it != taken.begin()) {
      const auto prev = std::prev(it);
      overlaps = prev->second >= plan.line_start;
    }
    if (overlaps) continue;
    taken[plan.line_start] = plan.line_end;
    selected.push_back(std::move(plan));
  }
  unsigned int additional = selected.size() > 5 ? selected.size() - 5 : 0;
  if (selected.size() > 5) selected.resize(5);
  const size_t before = selected.size();
  for (auto& plan : selected) {
    if (!plan.suggestion.has_value()) continue;
    if (!plan.suggestion->spliceable) continue;
    const auto measured =
      measure_reduction(plan, *plan.suggestion, source, parser, target, index);
    if (!measured.has_value()) continue;
    plan.estimated_reduction = *measured;
    plan.estimated_complexity_after = plan.current_complexity > *measured
                                        ? plan.current_complexity - *measured
                                        : 0;
    plan.reduction_is_measured = true;
  }
  selected.erase(std::ranges::remove_if(selected, low_reduction).begin(),
                 selected.end());
  additional += static_cast<unsigned int>(before - selected.size());
  return {std::move(selected), additional};
}

class PythonRuleProvider final : public ILanguageRuleProvider {
 public:
  [[nodiscard]] Language language() const override { return Language::Python; }

  [[nodiscard]] std::vector<RuleMetadata> rules() const override {
    return python_metadata();
  }

  [[nodiscard]] std::vector<PlannedFunction> analyze(
    const RuleFileRequest& request, const RuleSet& active) const override {
    std::vector<PlannedFunction> results;
    if (request.source == nullptr) return results;
    const string& source = *request.source;
    const LineIndex index(source);
    const LanguageInfo* info = language_info(Language::Python);
    if (info == nullptr) return results;
    TSParser* parser = ts_parser_new();
    if (parser == nullptr) return results;
    ts_parser_set_language(parser, info->grammar("a.py"));
    TSTree* tree = ts_parser_parse_string(parser, nullptr, source.data(),
                                          static_cast<uint32_t>(source.size()));
    if (tree == nullptr) {
      ts_parser_delete(parser);
      return results;
    }
    TSNode root = ts_tree_root_node(tree);
    std::map<unsigned int, FunctionContext> contexts;
    const uint32_t top_count = ts_node_named_child_count(root);
    for (uint32_t i = 0; i < top_count; ++i) {
      TSNode child = ts_node_named_child(root, i);
      if (ts_node_is_extra(child)) continue;
      collect_function_contexts(child, source, index, "", "", TSNode{},
                                contexts, true);
    }
    const auto def_names = collect_def_names(source);
    const ModuleBindingsInfo module_bindings =
      build_module_bindings(root, source);
    for (size_t target_index = 0; target_index < request.functions.size();
         ++target_index) {
      const RuleFunctionTarget& target = request.functions[target_index];
      const RuleSet function_rules = active.without(target.suppressed_rule_ids);
      bool has_active_rule = false;
      for (const auto& meta : python_metadata())
        if (function_rules.is_active(meta.id)) has_active_rule = true;
      if (!has_active_rule) continue;
      std::vector<PyRegion> regions;
      const FunctionContext* context = nullptr;
      if (target.is_module || target.name == "<module>") {
        // Module regions mirror Complexipy's without_definitions(node, true):
        // class bodies stay, and function bodies (including nested ones) are
        // stripped to pass.
        for (uint32_t i = 0; i < top_count; ++i) {
          TSNode child = ts_node_named_child(root, i);
          if (ts_node_is_extra(child)) continue;
          visit_statement(child, 0, source, index, regions, true);
        }
      } else {
        auto it = contexts.find(target.line_start);
        if (it != contexts.end()) {
          context = &it->second;
        } else {
          // Decorated function spans often start on the decorator line; try
          // matching by name among known contexts.
          for (const auto& [line, ctx] : contexts) {
            if (ctx.name == target.name ||
                ctx.name.ends_with("::" + target.name)) {
              context = &ctx;
              break;
            }
          }
        }
        if (context != nullptr) {
          if (auto inner = decorator_inner_body(context->def, source);
              inner.has_value()) {
            visit_suite(*inner, 0, source, index, regions, false);
          } else {
            TSNode body = field(context->def, "body");
            visit_suite(body, 0, source, index, regions, false);
          }
        }
      }
      auto [plans, additional] = analyze_regions(
        regions, source, index, parser, function_rules, def_names, context,
        module_bindings, target, request.path);
      if (plans.empty() && additional == 0) continue;
      PlannedFunction result;
      result.target_index = target_index;
      result.name = target.name;
      result.line_start = target.line_start;
      result.plans = std::move(plans);
      result.additional_plans = additional;
      results.push_back(std::move(result));
    }
    ts_tree_delete(tree);
    ts_parser_delete(parser);
    return results;
  }
};

}  // namespace

std::unique_ptr<ILanguageRuleProvider> make_python_rule_provider() {
  return std::make_unique<PythonRuleProvider>();
}
