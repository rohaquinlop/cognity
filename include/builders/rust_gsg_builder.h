#ifndef RUST_GSG_BUILDER_H
#define RUST_GSG_BUILDER_H

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "../../include/builders/gsg_builder_base.h"

class RustGSGBuilder : public StmtBuilderBase {
 public:
  RustGSGBuilder();

  std::vector<GSGNode> build_functions(TSNode root,
                                       const std::string& source) override;
  GSGNode build_module(TSNode root, const std::string& source,
                       bool check_script) override;

  std::vector<RecursiveDef> recursive_defs(TSNode root,
                                           const std::string& src) override;
  [[nodiscard]] std::vector<IgnoreHit> ignore_hits() const override {
    return ignore_hits_;
  }
  [[nodiscard]] std::span<const std::string_view> comment_types()
    const override {
    return kRustCommentTypes;
  }
  [[nodiscard]] static std::string type_path_text(TSNode type_node,
                                                  const std::string& src);

 protected:
  bool collect_special(TSNode n, const std::string& src, GSGNode& into,
                       bool is_root) override;
  bool collect_function_like(TSNode n, const std::string& src,
                             GSGNode& into) override;
  bool build_known_statement(TSNode s, const std::string& src,
                             std::vector<GSGNode>& out) override;

 private:
  static constexpr std::array<std::string_view, 2> kRustCommentTypes = {
    "line_comment", "block_comment"};

  std::vector<GSGNode> build_functions_with_ignored(TSNode root,
                                                    const std::string& src,
                                                    bool include_ignored);
  void collect_functions_in_scope(TSNode n, const std::string& src,
                                  const std::string& qual,
                                  std::vector<GSGNode>& out);
  void collect_function_child(TSNode ch, const std::string& src,
                              const std::string& qual,
                              std::vector<GSGNode>& out);
  [[nodiscard]] unsigned attribute_start_row(TSNode def) const;
  [[nodiscard]] bool not_ignored(TSNode def, unsigned start_row) const;
  GSGNode build_function(TSNode n, const std::string& src,
                         const std::string& qual);
  GSGNode build_function_body(TSNode n, const std::string& src);
  GSGNode build_closure(TSNode n, const std::string& src);
  GSGNode build_block_like_function(TSNode n, const std::string& src,
                                    const std::string& prefix);
  void build_module_scope(TSNode n, const std::string& src,
                          std::vector<GSGNode>& out, bool check_script,
                          bool include_values);
  void build_module_item(TSNode n, const std::string& src,
                         std::vector<GSGNode>& out, bool check_script,
                         bool include_values);
  void build_module_const(TSNode n, const std::string& src,
                          std::vector<GSGNode>& out);
  void build_module_container(TSNode n, const std::string& src,
                              std::vector<GSGNode>& out, bool check_script,
                              bool include_values);
  void build_enum_values(TSNode n, const std::string& src,
                         std::vector<GSGNode>& out);
  void build_match(TSNode n, const std::string& src, std::vector<GSGNode>& out);
  GSGNode build_match_arm(TSNode arm, const std::string& src);
  void build_let(TSNode s, const std::string& src, std::vector<GSGNode>& out);
  void build_jump_like(TSNode s, const std::string& src,
                       std::vector<GSGNode>& out);
  IgnoreScanner* scanner_{nullptr};
  std::vector<IgnoreHit> ignore_hits_;
};

#endif
