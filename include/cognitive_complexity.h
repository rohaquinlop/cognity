#ifndef COGNITIVE_COMPLEXITY_H
#define COGNITIVE_COMPLEXITY_H

#ifdef __linux__
#include <cstring>
#endif

#include <tree_sitter/api.h>

#include <vector>

#include "./gsg.h"
#include "./refactor_rules.h"

struct LineComplexity {
  unsigned int row;
  unsigned int start_col;
  unsigned int end_col;
  unsigned int complexity;
};

struct FunctionComplexity {
  std::string name;
  unsigned int complexity;
  unsigned int row;
  unsigned int start_col;
  unsigned int end_col;
  std::vector<LineComplexity> lines;
  unsigned int end_row{0};
  std::vector<std::string> suppressed_rule_ids;
  std::vector<RefactorPlan> refactor_plans;
  unsigned int additional_refactor_plans{0};
};

struct FileComplexity {
  std::string path;
  std::string file_name;
  std::vector<FunctionComplexity> functions;
};

struct CodeComplexity {
  std::vector<FunctionComplexity> functions;
};

struct IgnoredLocation {
  unsigned int line{0};
  std::string comment;
};

struct RemovableIgnore {
  unsigned int line{0};
  std::string comment;
  std::string function;
  unsigned int complexity{0};
};

struct FileAnalysis {
  std::vector<FunctionComplexity> functions;
  unsigned int module_complexity{0};
  unsigned int complexity{0};
  std::vector<IgnoredLocation> ignored_locations;
  std::vector<RemovableIgnore> removable_ignores;
};

FileAnalysis analyze_file_complexity(const std::string&, TSParser*, Language,
                                     bool check_script = false,
                                     bool no_ignore = false,
                                     bool collect_ignores = false,
                                     unsigned int max_complexity_allowed = 15);

// Analyze parse-ready decoded text. `analyze_file_complexity` decodes bytes
// and delegates here; callers that already hold decoded text use this.
FileAnalysis analyze_decoded_complexity(
  const std::string&, TSParser*, Language, bool check_script = false,
  bool no_ignore = false, bool collect_ignores = false,
  unsigned int max_complexity_allowed = 15);

std::vector<FunctionComplexity> functions_complexity_file(
  const std::string&, TSParser*, Language, bool check_script = false,
  bool no_ignore = false);

std::pair<unsigned int, std::vector<LineComplexity>>
compute_cognitive_complexity_gsg(const GSGNode&, int);

#endif
