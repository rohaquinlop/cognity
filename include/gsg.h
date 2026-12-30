#ifndef GSG_H
#define GSG_H

#include <tree_sitter/api.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Supported languages. Add new values between Unknown and Count.
enum class Language {
  Unknown,
  Python,
  C,
  Cpp,
  JavaScript,
  TypeScript,
  Rust,
  Count,
};

inline constexpr std::array<std::string_view, 1> kDefaultCommentTypes = {
  "comment"};

inline bool is_comment_type(std::span<const std::string_view> comment_types,
                            std::string_view ty) {
  return std::ranges::find(comment_types, ty) != comment_types.end();
}

// General Syntax Graph node kinds
enum class GSGNodeKind {
  Root,
  Module,
  Class,
  Function,
  Block,
  Header,
  If,
  ElseIf,
  Else,
  For,
  While,
  DoWhile,
  Switch,
  Case,
  With,
  Except,
  Expr,
  Try,
  Catch,
  Finally,
  Ternary,
  Return,
  Break,
  Continue,
  Jump,
  Unknown,
};

struct SourceLoc {
  unsigned int row{0};
  unsigned int start_col{0};
  unsigned int end_col{0};
  uint32_t start_byte{0};
  uint32_t end_byte{0};
};

struct RecursiveDef {
  uint32_t def_start_byte{0};
  SourceLoc call{};
};

struct IgnoreHit {
  uint32_t def_start_byte{0};
  unsigned int def_row{0};
  unsigned int marker_row{0};
  std::string comment;
  std::vector<std::string> rules{};
  bool whole_function{true};
};

struct GSGNode {
  GSGNodeKind kind{GSGNodeKind::Unknown};
  std::string name{};         // for functions/classes/cases
  SourceLoc loc{};            // for line-complexity mapping
  unsigned int addl_cost{0};  // extra cost (e.g., boolean operator changes)
  bool ignored{false};        // function skipped by an inline ignore marker
  std::vector<GSGNode> children{};
};

struct IBuilder {
  virtual ~IBuilder() = default;
  // Build function-level GSG nodes found in the file/module root. When
  // include_ignored is true, ignored functions are built and marked instead of
  // skipped.
  virtual std::vector<GSGNode> build_functions(TSNode root,
                                               const std::string& source,
                                               bool include_ignored) = 0;
  // Build the module-scope GSG. Function bodies are omitted; class bodies are
  // included only when check_script is true.
  virtual GSGNode build_module(TSNode root, const std::string& source,
                               bool check_script) = 0;
  virtual std::vector<RecursiveDef> recursive_defs(TSNode /*root*/,
                                                   const std::string& /*src*/) {
    return {};
  }
  [[nodiscard]] virtual std::vector<IgnoreHit> ignore_hits() const {
    return {};
  }
  // Implementations must return a view over storage with static duration
  // (for example a static constexpr array), never over builder member storage.
  [[nodiscard]] virtual std::span<const std::string_view> comment_types()
    const {
    return kDefaultCommentTypes;
  }
};

#endif
