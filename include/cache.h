#ifndef CACHE_H
#define CACHE_H

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "./cognitive_complexity.h"

using PreviousFunctions =
  std::map<std::tuple<std::string, std::string, std::string>, unsigned int>;

// Returns the per-function complexities the previous run on the same targets
// stored, and stores this run's. The store keeps every other entry.
std::optional<PreviousFunctions> remember_previous_functions(
  const std::string& invocation_path, const std::vector<std::string>& targets,
  const std::vector<FileComplexity>& files,
  const std::optional<std::string>& cache_dir, bool compat_complexipy = false);

// Explicit max_cache_bytes lets tests drive the byte-limit cache paths.
std::optional<PreviousFunctions> remember_previous_functions(
  const std::string& invocation_path, const std::vector<std::string>& targets,
  const std::vector<FileComplexity>& files,
  const std::optional<std::string>& cache_dir, bool compat_complexipy,
  std::size_t max_cache_bytes);

// BLAKE2b-128 hex digest used for cache keys, exposed for tests.
std::string blake2b_128_hex(const std::string& input);

#endif
