#ifndef SNAPSHOT_H
#define SNAPSHOT_H

#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "./cognitive_complexity.h"

using SnapshotKey = std::tuple<std::string, std::string, std::string>;
using SnapshotMap = std::map<SnapshotKey, unsigned int>;

struct SnapshotFile {
  std::string path;
  std::string file_name;
  std::vector<std::pair<std::string, unsigned int>> functions;
};

struct SnapshotEvaluation {
  bool should_run{false};
  bool watermark_success{true};
  bool snapshot_ok{true};
  std::vector<std::string> messages;
  std::optional<SnapshotMap> active_map;
  std::string output_path;
  std::string error;
};

// Loads, creates, checks, and rewrites the snapshot at output_path.
// Paths in the snapshot are resolved from the directory that holds it.
SnapshotEvaluation evaluate_snapshot(bool create, bool ignore, bool persist,
                                     const std::string& output_path,
                                     unsigned int max_complexity_allowed,
                                     const std::vector<FileComplexity>& files);

std::vector<SnapshotFile> merge_snapshot_files(
  const std::vector<SnapshotFile>& existing,
  const std::vector<SnapshotFile>& current);

std::string snapshot_location(const std::string& path,
                              const std::string& file_name);

#endif
