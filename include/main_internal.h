#ifndef MAIN_INTERNAL_H
#define MAIN_INTERNAL_H

#include <string>
#include <vector>

#include "./analysis_runner.h"
#include "./cli_arguments.h"
#include "./fix_engine.h"
#include "./refactor_rules.h"
#include "./ts_handles.h"

namespace main_detail {

void run_fix_phase(TSParser* parser, const CLI_ARGUMENTS& cli_args,
                   bool collect_ignores, unsigned int max_allowed,
                   const RuleSet& rule_set, const RuleRegistry& rule_registry,
                   bool& had_failure, std::vector<FileState>& file_states,
                   std::vector<IgnoredRow>& ignored_rows,
                   std::vector<RemovableRow>& removable_rows,
                   std::string& fix_console);

}  // namespace main_detail

#endif
