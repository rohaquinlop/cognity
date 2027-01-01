#include <algorithm>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "../include/analysis_runner.h"
#include "../include/cache.h"
#include "../include/cli_arguments.h"
#include "../include/cli_helpers.h"
#include "../include/cognitive_complexity.h"
#include "../include/compatibility.h"
#include "../include/config.h"
#include "../include/diff.h"
#include "../include/file_operations.h"
#include "../include/fix_engine.h"
#include "../include/function_identity.h"
#include "../include/languages.h"
#include "../include/lsp_server.h"
#include "../include/main_internal.h"
#include "../include/output.h"
#include "../include/refactor_rules.h"
#include "../include/snapshot.h"
#include "../include/sourcing.h"
#include "../include/ts_handles.h"

namespace main_detail {

struct FixTarget {
  size_t state_index{0};
  std::string display;
  std::string path;
  Language lang{Language::Unknown};
  std::string text;
  std::string unnormalized;
  std::string normalized;
  std::vector<RefactorPlan> plans;
  bool changed{false};
  bool wrote{false};
  LineMap line_map{0};
  std::set<std::tuple<std::string, unsigned int, unsigned int>> reported_skips;
};

std::vector<RefactorPlan> plans_above_threshold(
  const std::vector<FunctionComplexity>& functions, unsigned int max_allowed) {
  std::vector<RefactorPlan> plans;
  for (const auto& fn : functions) {
    if (fn.complexity <= max_allowed) continue;
    plans.insert(plans.end(), fn.refactor_plans.begin(),
                 fn.refactor_plans.end());
  }
  return plans;
}

void register_report_line_map(LineMap& map, const FixReport& report) {
  struct EditInfo {
    unsigned int line_start;
    unsigned int removed;
    unsigned int added;
  };
  std::vector<EditInfo> edits;
  for (const auto& fix : report.applied) {
    for (const auto& insertion : fix.insertions) {
      edits.push_back(EditInfo{
        .line_start = insertion.before_line,
        .removed = 0,
        .added = insertion.text.empty() ? 0u : line_count_of(insertion.text),
      });
    }
    edits.push_back(EditInfo{
      .line_start = fix.line_start,
      .removed = fix.line_end - fix.line_start + 1,
      .added = fix.replacement.empty() ? 0u : line_count_of(fix.replacement),
    });
  }
  std::ranges::stable_sort(edits, [](const EditInfo& a, const EditInfo& b) {
    if (a.line_start != b.line_start) return a.line_start < b.line_start;
    return a.removed < b.removed;
  });
  for (auto& edit : std::views::reverse(edits))
    map.register_edit(edit.line_start, edit.removed, edit.added);
}

void append_fix_summary_if_present(std::vector<std::string>& parts,
                                   const FixTarget& target,
                                   const FixReport& report, bool fix_color) {
  const std::string summary =
    format_fix_summary(target.display, report, fix_color, target.line_map);
  if (!summary.empty()) parts.push_back(summary);
}

void filter_fix_skips(FixTarget& target, FixReport& report) {
  std::vector<SkippedFix> filtered_skips;
  for (const auto& skipped : report.skipped) {
    const auto span =
      target.line_map.original_span(skipped.line_start, skipped.line_end);
    const auto key = std::make_tuple(skipped.rule_id, span.first, span.second);
    if (target.reported_skips.insert(key).second)
      filtered_skips.push_back(skipped);
  }
  report.skipped = std::move(filtered_skips);
}

struct FixContext {
  TSParser* parser;
  const CLI_ARGUMENTS& cli_args;
  bool collect_ignores;
  unsigned int max_allowed;
  const RuleSet& rule_set;
  bool& had_failure;
  std::vector<FileState>& file_states;
  std::vector<IgnoredRow>& ignored_rows;
  std::vector<RemovableRow>& removable_rows;
  std::string& fix_console;
  bool dry_run;
  bool fix_color;
  std::string invocation_root;
  std::vector<FixTarget> targets;
  std::vector<std::string> parts;
  bool applied_any{false};
};

void collect_fix_targets(FixContext& ctx) {
  for (size_t i = 0; i < ctx.file_states.size(); ++i) {
    auto& state = ctx.file_states[i];
    auto plans =
      plans_above_threshold(state.analysis.functions, ctx.max_allowed);
    if (plans.empty()) continue;
    std::string raw_text;
    std::string read_error;
    if (!read_fix_target_file(state.original_path, ctx.invocation_root,
                              raw_text, read_error)) {
      cli_helpers::print_error("Failed to read " + state.path + ": " +
                               read_error);
      ctx.had_failure = true;
      continue;
    }
    if (raw_text != state.raw) {
      cli_helpers::print_error(
        "Failed to read " + state.path +
        ": the file changed on disk since cognity read it");
      ctx.had_failure = true;
      continue;
    }
    FixTarget target;
    target.state_index = i;
    target.display = state.path;
    target.path = state.original_path;
    target.lang = state.lang;
    target.text = std::move(raw_text);
    target.unnormalized = state.unnormalized;
    target.normalized = state.decoded;
    target.plans = std::move(plans);
    target.line_map = LineMap(line_count_of(target.text));
    ctx.targets.push_back(std::move(target));
  }
}

bool apply_fix_pass_target(FixContext& ctx, FixTarget& target,
                           unsigned int pass) {
  if (target.plans.empty()) return false;
  SourceValidator validator = [&](const std::string& patched) {
    try {
      return source_parses(decode_source(patched, target.lang), target.lang);
    } catch (const std::runtime_error&) {
      return false;
    }
  };
  FixReport report = apply_fixes_to_raw_source(target.text, target.unnormalized,
                                               target.normalized, target.lang,
                                               target.plans, validator);
  filter_fix_skips(target, report);
  if (report.applied.empty()) {
    if (!ctx.dry_run)
      append_fix_summary_if_present(ctx.parts, target, report, ctx.fix_color);
    target.plans.clear();
    return false;
  }
  if (!ctx.dry_run) {
    std::string write_error;
    if (!write_fix_target_file(target.path, ctx.invocation_root, target.text,
                               report.patched, write_error)) {
      cli_helpers::print_error("Failed to write " + target.display + ": " +
                               write_error);
      ctx.had_failure = true;
      target.plans.clear();
      return false;
    }
    target.wrote = true;
  }
  ctx.applied_any = true;
  target.changed = true;
  if (pass > 0) ctx.parts.push_back(fix_pass_label(pass + 1, ctx.fix_color));
  ctx.parts.push_back(
    format_fix_diff(target.display, target.text, report, ctx.fix_color));
  if (!ctx.dry_run)
    append_fix_summary_if_present(ctx.parts, target, report, ctx.fix_color);
  register_report_line_map(target.line_map, report);
  target.text = report.patched;
  return true;
}

void refresh_fix_target(FixContext& ctx, FixTarget& target) {
  if (!target.changed) return;
  try {
    if (!ts_parser_set_language(
          ctx.parser, language_info(target.lang)->grammar(target.display)))
      throw std::runtime_error("cannot load the language grammar");
    SourceDecoding decoding = decode_source_pair(target.text, target.lang);
    const std::string& decoded_text = decoding.normalized;
    FileAnalysis fresh = analyze_normalized_complexity(
      decoded_text, ctx.parser, target.lang, ctx.cli_args.check_script,
      ctx.cli_args.no_ignore, false, ctx.max_allowed);
    attach_plans_to_functions(target.lang, target.display, decoded_text,
                              fresh.functions, ctx.rule_set);
    target.plans = plans_above_threshold(fresh.functions, ctx.max_allowed);
    target.unnormalized = std::move(decoding.decoded);
    target.normalized = decoding.normalized;
  } catch (const std::runtime_error&) {
    target.plans.clear();
  }
  target.changed = false;
}

void run_fix_passes(FixContext& ctx) {
  for (unsigned int pass = 0; pass < 8; ++pass) {
    bool changed = false;
    for (auto& target : ctx.targets) {
      if (apply_fix_pass_target(ctx, target, pass)) changed = true;
    }
    if (!changed) break;
    for (auto& target : ctx.targets) refresh_fix_target(ctx, target);
  }
}

void join_fix_parts(FixContext& ctx) {
  if (!ctx.applied_any) ctx.parts.emplace_back(no_fixes_output());
  for (size_t i = 0; i < ctx.parts.size(); ++i) {
    if (i > 0) ctx.fix_console.push_back('\n');
    ctx.fix_console += ctx.parts[i];
  }
}

void erase_ignored_rows_for_path(std::vector<IgnoredRow>& rows,
                                 const std::string& path) {
  auto tail = std::ranges::remove_if(
    rows, [&](const IgnoredRow& row) { return row.path == path; });
  rows.erase(tail.begin(), tail.end());
}

void erase_removable_rows_for_path(std::vector<RemovableRow>& rows,
                                   const std::string& path) {
  auto tail = std::ranges::remove_if(
    rows, [&](const RemovableRow& row) { return row.path == path; });
  rows.erase(tail.begin(), tail.end());
}

void replace_path_ignores(FixContext& ctx, const FileState& state,
                          const FileAnalysis& fresh) {
  erase_ignored_rows_for_path(ctx.ignored_rows, state.path);
  erase_removable_rows_for_path(ctx.removable_rows, state.path);
  append_ignored_rows(state.path, fresh, ctx.ignored_rows, ctx.removable_rows);
}

void update_written_state(FixContext& ctx, FixTarget& target) {
  auto& state = ctx.file_states[target.state_index];
  state.raw = target.text;
  try {
    SourceDecoding decoding = decode_source_pair(state.raw, state.lang);
    state.unnormalized = std::move(decoding.decoded);
    state.decoded = std::move(decoding.normalized);
    if (!ts_parser_set_language(ctx.parser,
                                language_info(state.lang)->grammar(state.path)))
      throw std::runtime_error("cannot load the language grammar");
    FileAnalysis fresh = analyze_normalized_complexity(
      state.decoded, ctx.parser, state.lang, ctx.cli_args.check_script,
      ctx.cli_args.no_ignore, ctx.collect_ignores, ctx.max_allowed);
    if (ctx.cli_args.suggest_refactors)
      attach_plans_to_functions(state.lang, state.path, state.decoded,
                                fresh.functions, ctx.rule_set);
    if (ctx.collect_ignores) replace_path_ignores(ctx, state, fresh);
    state.analysis = std::move(fresh);
  } catch (const std::runtime_error& e) {
    cli_helpers::print_error("Failed to process " + state.path + ": " +
                             e.what());
    ctx.had_failure = true;
  }
}

void update_written_files(FixContext& ctx) {
  if (ctx.dry_run) return;
  for (auto& target : ctx.targets) {
    if (!target.wrote) continue;
    update_written_state(ctx, target);
  }
}

void run_fix_phase(TSParser* parser, const CLI_ARGUMENTS& cli_args,
                   bool collect_ignores, unsigned int max_allowed,
                   const RuleSet& rule_set, const RuleRegistry& rule_registry,
                   bool& had_failure, std::vector<FileState>& file_states,
                   std::vector<IgnoredRow>& ignored_rows,
                   std::vector<RemovableRow>& removable_rows,
                   std::string& fix_console) {
  const bool do_fix = cli_args.fix || cli_args.dry_run;
  const bool has_rule_provider = std::ranges::any_of(
    file_states,
    [&](const FileState& state) { return rule_registry.supports(state.lang); });
  if (!do_fix || !has_rule_provider) return;
  const bool fix_color =
    cli_args.color == ColorMode::Yes && !cli_args.plain && !cli_args.quiet;
  std::error_code root_ec;
  const std::string invocation_root =
    std::filesystem::current_path(root_ec).string();
  FixContext ctx{.parser = parser,
                 .cli_args = cli_args,
                 .collect_ignores = collect_ignores,
                 .max_allowed = max_allowed,
                 .rule_set = rule_set,
                 .had_failure = had_failure,
                 .file_states = file_states,
                 .ignored_rows = ignored_rows,
                 .removable_rows = removable_rows,
                 .fix_console = fix_console,
                 .dry_run = cli_args.dry_run,
                 .fix_color = fix_color,
                 .invocation_root = invocation_root};
  collect_fix_targets(ctx);
  run_fix_passes(ctx);
  join_fix_parts(ctx);
  update_written_files(ctx);
}

}  // namespace main_detail
