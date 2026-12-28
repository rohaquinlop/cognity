#ifndef COMPATIBILITY_H
#define COMPATIBILITY_H

// Compatibility identifiers for workflows written for Complexipy 9.0.0.
// These values are stable compatibility contract. Keep them unchanged.
// Cognity code, comments, and documentation use Cognity terms elsewhere.
namespace compatibility {

inline constexpr const char* kName = "complexipy";
inline constexpr const char* kConfigToml = "complexipy.toml";
inline constexpr const char* kDotConfigToml = ".complexipy.toml";
inline constexpr const char* kPyprojectTool = "tool";
inline constexpr const char* kPyprojectSection = "tool.complexipy";
inline constexpr const char* kSnapshotFile = "complexipy-snapshot.json";
inline constexpr const char* kIgnoredJson = "complexipy-ignored.json";
inline constexpr const char* kCacheDirName = ".complexipy_cache";
inline constexpr const char* kResultsCsv = "complexipy-results.csv";
inline constexpr const char* kResultsJson = "complexipy-results.json";
inline constexpr const char* kResultsGitlab = "complexipy-results.gitlab.json";
inline constexpr const char* kResultsSarif = "complexipy-results.sarif";
inline constexpr const char* kCheckName = "complexipy/cognitive-complexity";
inline constexpr const char* kDriverName = "complexipy";
inline constexpr const char* kDriverVersion = "9.0.0";
inline constexpr const char* kDriverUri = "https://complexipy.com/";
inline constexpr const char* kHelpUri =
  "https://complexipy.com/understanding-scores/";
inline constexpr const char* kFindingHashKey = "complexipyFindingHash/v1";
inline constexpr const char* kRuleId = "CC001";
inline constexpr const char* kRuleName = "CognitiveComplexity";
inline constexpr const char* kIgnoreMarker = "complexipy";
inline constexpr const char* kNoqaMarker = "noqa";
inline constexpr const char* kCognityMarker = "cognity";

inline constexpr const char* kCacheTag =
  "Signature: 8a477f597d28d172789f06886806bc55\n"
  "# This file is a cache directory tag created by complexipy.\n"
  "# For information about cache directory tags, see:\n"
  "#\thttps://bford.info/cachedir/spec.html\n";

inline constexpr const char* kCacheReadme =
  "# complexipy cache directory #\n"
  "\n"
  "This directory contains data from complexipy's cache, which stores "
  "previous\n"
  "complexity results so future runs can compare per-function complexity "
  "changes.\n"
  "\n"
  "**Do not** commit this to version control.\n";

}  // namespace compatibility

#endif
