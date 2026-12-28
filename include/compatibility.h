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

// Cognity-native defaults. Compatibility mode selects the values above.
inline constexpr const char* kCognitySnapshotFile = "cognity-snapshot.json";
inline constexpr const char* kCognityIgnoredJson = "cognity-ignored.json";
inline constexpr const char* kCognityCacheDirName = ".cognity_cache";
inline constexpr const char* kCognityResultsCsv = "cognity-results.csv";
inline constexpr const char* kCognityResultsJson = "cognity-results.json";
inline constexpr const char* kCognityResultsGitlab =
  "cognity-results.gitlab.json";
inline constexpr const char* kCognityResultsSarif = "cognity-results.sarif";
inline constexpr const char* kCognityCheckName = "cognity/cognitive-complexity";
inline constexpr const char* kCognityDriverName = "cognity";
inline constexpr const char* kCognityDriverUri =
  "https://github.com/rohaquinlop/cognity";
inline constexpr const char* kCognityHelpUri =
  "https://github.com/rohaquinlop/cognity/blob/main/README.md";
inline constexpr const char* kCognityFindingHashKey = "cognityFindingHash/v1";

inline constexpr const char* kCognityCacheTag =
  "Signature: 8a477f597d28d172789f06886806bc55\n"
  "# This file is a cache directory tag created by cognity.\n"
  "# For information about cache directory tags, see:\n"
  "#\thttps://bford.info/cachedir/spec.html\n";

inline constexpr const char* kCognityCacheReadme =
  "# cognity cache directory #\n"
  "\n"
  "This directory contains data from cognity's cache, which stores previous\n"
  "complexity results so future runs can compare per-function complexity "
  "changes.\n"
  "\n"
  "**Do not** commit this to version control.\n";

inline const char* snapshot_file(bool compat_complexipy) {
  return compat_complexipy ? kSnapshotFile : kCognitySnapshotFile;
}

inline const char* ignored_json(bool compat_complexipy) {
  return compat_complexipy ? kIgnoredJson : kCognityIgnoredJson;
}

inline const char* cache_dir_name(bool compat_complexipy) {
  return compat_complexipy ? kCacheDirName : kCognityCacheDirName;
}

inline const char* cache_tag(bool compat_complexipy) {
  return compat_complexipy ? kCacheTag : kCognityCacheTag;
}

inline const char* cache_readme(bool compat_complexipy) {
  return compat_complexipy ? kCacheReadme : kCognityCacheReadme;
}

inline const char* check_name(bool compat_complexipy) {
  return compat_complexipy ? kCheckName : kCognityCheckName;
}

inline const char* driver_name(bool compat_complexipy) {
  return compat_complexipy ? kDriverName : kCognityDriverName;
}

inline const char* driver_version(bool compat_complexipy) {
#ifndef COGNITY_VERSION
  constexpr const char* kFallbackVersion = "0.1";
#endif
  if (compat_complexipy) return kDriverVersion;
#ifdef COGNITY_VERSION
  return COGNITY_VERSION;
#else
  return kFallbackVersion;
#endif
}

inline const char* driver_uri(bool compat_complexipy) {
  return compat_complexipy ? kDriverUri : kCognityDriverUri;
}

inline const char* help_uri(bool compat_complexipy) {
  return compat_complexipy ? kHelpUri : kCognityHelpUri;
}

inline const char* finding_hash_key(bool compat_complexipy) {
  return compat_complexipy ? kFindingHashKey : kCognityFindingHashKey;
}

}  // namespace compatibility

#endif
