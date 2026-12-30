#ifndef C_GSG_BUILDER_H
#define C_GSG_BUILDER_H

#include "../../include/builders/gsg_builder_base.h"

// Minimal C/C++ builder (reused for both languages)
class CLikeGSGBuilder : public StmtBuilderBase {
 public:
  explicit CLikeGSGBuilder(bool cpp = false);

  std::vector<GSGNode> build_functions(TSNode root, const std::string& source,
                                       bool include_ignored) override;
  GSGNode build_module(TSNode root, const std::string& source,
                       bool check_script) override;

  std::vector<RecursiveDef> recursive_defs(TSNode root,
                                           const std::string& src) override;
  [[nodiscard]] std::vector<IgnoreHit> ignore_hits() const override {
    return ignore_hits_;
  }

 protected:
  bool collect_function_like(TSNode n, const std::string& src,
                             GSGNode& into) override;
  bool build_known_statement(TSNode s, const std::string& src,
                             std::vector<GSGNode>& out) override;

 private:
  IgnoreScanner* scanner_{nullptr};
  bool cpp_;
  bool include_ignored_functions_{false};

  static std::string function_name_from_declarator(TSNode decl,
                                                   const std::string& src);

  void collect_functions_in_scope(TSNode n, const std::string& src,
                                  const std::string& qual,
                                  std::vector<GSGNode>& out);
  void collect_function_child(TSNode ch, const std::string& src,
                              const std::string& qual,
                              std::vector<GSGNode>& out);
  void collect_preproc_functions(TSNode n, const std::string& src,
                                 const std::string& qual,
                                 std::vector<GSGNode>& out);
  [[nodiscard]] bool has_scored_function(TSNode n);
  std::vector<GSGNode> build_functions_with_ignored(TSNode root,
                                                    const std::string& src,
                                                    bool include_ignored);
  GSGNode build_function(TSNode n, const std::string& src);
  GSGNode build_function(TSNode n, const std::string& src,
                         const std::string& qual);
  void collect_constructor_initializers(TSNode list, const std::string& src,
                                        std::vector<GSGNode>& out);
  void build_preproc(TSNode n, const std::string& src,
                     std::vector<GSGNode>& out, GSGNodeKind kind);
  GSGNode build_lambda(TSNode n, const std::string& src);
  void build_module_nodes(TSNode n, const std::string& src,
                          std::vector<GSGNode>& out, bool check_script,
                          bool include_values = true,
                          bool score_condition = true);
  GSGNode build_module_class(TSNode n, const std::string& src,
                             bool check_script);
  void collect_default_args(TSNode n, const std::string& src, GSGNode& header);
  void collect_decl_values(TSNode n, const std::string& src,
                           std::vector<GSGNode>& out);
  void process_module_declaration(TSNode decl, const std::string& src,
                                  std::vector<GSGNode>& out,
                                  bool include_values, bool check_script);
  void emit_default_header(TSNode n, const std::string& src,
                           std::vector<GSGNode>& out);
  void build_module_preproc(TSNode n, const std::string& src,
                            std::vector<GSGNode>& out, GSGNodeKind kind,
                            bool check_script, bool include_values = true,
                            bool score_condition = true,
                            bool suppress_chain = false);
  TSNode module_guard_{};
  std::vector<IgnoreHit> ignore_hits_;
};

#endif
