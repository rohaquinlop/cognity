#ifndef JAVASCRIPT_GSG_BUILDER_H
#define JAVASCRIPT_GSG_BUILDER_H

#include "../../include/builders/gsg_builder_base.h"

class JavaScriptGSGBuilder : public StmtBuilderBase {
 public:
  JavaScriptGSGBuilder();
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
  static std::string_view name_of(TSNode n, const std::string& src);

  void collect_units(TSNode n, const std::string& src, const std::string& qual,
                     std::vector<GSGNode>& funcs,
                     unsigned decorator_row = UINT32_MAX);
  void collect_children(TSNode n, const std::string& src,
                        const std::string& qual, std::vector<GSGNode>& funcs);
  void collect_value(TSNode v, const std::string& src, const std::string& name,
                     std::vector<GSGNode>& funcs,
                     unsigned start_row_override = UINT32_MAX);
  void collect_container(TSNode n, const std::string& src,
                         const std::string& qual, std::vector<GSGNode>& funcs);
  GSGNode build_function(TSNode n, const std::string& src);
  GSGNode build_function_expr(TSNode n, const std::string& src);
  [[nodiscard]] bool is_declarative_function(TSNode n) const;
  void collect_defaults(TSNode params, const std::string& src, GSGNode& into);
  void collect_decorators(TSNode n, const std::string& src, GSGNode& into);
  void collect_function_header(TSNode n, const std::string& src,
                               const std::vector<TSNode>& decorators,
                               GSGNode& into);
  GSGNode build_class_node(TSNode n, const std::string& src, bool module_mode,
                           bool check_script);
  void emit_function_header(std::vector<GSGNode>& out, GSGNode header,
                            TSNode loc_node);
  bool handle_module_export(TSNode n, const std::string& src,
                            std::vector<GSGNode>& out);
  IgnoreScanner* scanner_{nullptr};
  bool module_mode_{false};
  bool module_check_script_{false};
  bool flatten_nested_functions_{false};
  bool include_ignored_functions_{false};
  std::vector<IgnoreHit> ignore_hits_;
};

#endif
