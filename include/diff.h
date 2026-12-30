#ifndef DIFF_H
#define DIFF_H

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "./cognitive_complexity.h"
#include "./gsg.h"

enum class DiffStatus : std::uint8_t {
  Regressed,
  Improved,
  Unchanged,
  New,
  Removed
};

struct DiffEntry {
  std::string file_path;
  std::string func_name;
  std::optional<unsigned int> old_complexity;
  std::optional<unsigned int> new_complexity;

  [[nodiscard]] DiffStatus status() const;
  [[nodiscard]] long long delta() const;
};

[[nodiscard]] std::string format_change(const DiffEntry& entry,
                                        bool use_unicode);
[[nodiscard]] std::string rule_line(const std::string& title, bool use_unicode);

enum class VerdictKind : std::uint8_t { Passes, Fails, Replaces };

struct Verdict {
  VerdictKind kind{VerdictKind::Passes};
  std::size_t replaces_index{0};
};

struct IgnoredByChange {
  std::string file_path;
  std::string func_name;
  unsigned int line_start{0};
  unsigned int complexity{0};
};

struct DiffReport {
  std::vector<DiffEntry> entries;
  std::vector<IgnoredByChange> ignored_by_change;
};

struct DiffOptions {
  std::string invocation_path{"."};
  std::string git_ref;
  bool staged{false};
  bool enforce{true};
  unsigned int max_complexity_allowed{15};
  bool no_ignore{false};
  std::vector<std::string> paths;
  std::vector<std::string> excludes;
  std::vector<Language> languages;
};

struct DiffResult {
  bool report_available{false};
  bool staged_unavailable{false};
  bool enforce{false};
  std::string git_ref;
  std::string label;
  DiffReport report;
  bool has_verdicts{false};
  std::vector<Verdict> verdicts;
  bool diff_ok{true};
  std::vector<std::string> warnings;
};

// Compares the working tree, or the git index when options.staged is set,
// against options.git_ref. Working-tree analysis is independent of diff mode.
[[nodiscard]] DiffResult compute_run_diff(
  const std::vector<FileComplexity>& files, const DiffOptions& options);

[[nodiscard]] std::vector<Verdict> compute_verdicts(
  const std::vector<DiffEntry>& entries, unsigned int max_complexity_allowed,
  const std::vector<std::optional<std::string>>& entry_bodies,
  const std::map<std::string, std::pair<std::size_t, std::size_t>>&
    body_counts);

[[nodiscard]] std::string render_diff(const DiffResult& result);

#endif
