#ifndef REFACTOR_RULES_H
#define REFACTOR_RULES_H

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "./gsg.h"

// Language-neutral refactoring rule and plan model. Language-specific rule
// providers implement ILanguageRuleProvider and register with RuleRegistry;
// no Python syntax or parser types belong in these shared types.

enum class RuleCategory : std::uint8_t { Complexity, Readability };

enum class Applicability : std::uint8_t {
  MachineApplicable,
  MaybeIncorrect,
  Informational,
};

[[nodiscard]] std::string_view rule_category_name(RuleCategory category);
[[nodiscard]] std::string_view applicability_name(Applicability applicability);
[[nodiscard]] std::string_view applicability_wire_name(
  Applicability applicability);
[[nodiscard]] std::string_view applicability_icon(Applicability applicability);
[[nodiscard]] std::string_view category_icon(RuleCategory category);
[[nodiscard]] std::string_view category_icon_ascii(RuleCategory category);

struct RuleMetadata {
  std::string id;
  std::string name;
  RuleCategory category{RuleCategory::Complexity};
  std::string description;
  Applicability applicability{Applicability::Informational};
  std::uint8_t effectiveness{1};
  std::string doc_url;
};

struct CodeInsertion {
  unsigned int before_line{1};
  std::string text;
};

struct CodeSuggestion {
  std::string replacement;
  Applicability applicability{Applicability::Informational};
  std::string description;
  bool spliceable{false};
  std::vector<CodeInsertion> insertions;
};

struct RefactorPlan {
  std::string kind;
  std::string title;
  unsigned int line_start{0};
  unsigned int line_end{0};
  unsigned int column_start{0};
  unsigned int current_complexity{0};
  unsigned int estimated_reduction{0};
  unsigned int estimated_complexity_after{0};
  bool reduction_is_measured{false};
  std::string rule_id;
  RuleCategory category{RuleCategory::Complexity};
  Applicability applicability{Applicability::Informational};
  std::string description;
  std::string explanation;
  std::vector<std::string> references;
  std::optional<CodeSuggestion> suggestion;
  std::optional<std::string> help;
  std::string doc_url;
};

// A rule selection over a registry: an empty select list means every
// registered rule is active; a non-empty select list with no matching rule
// selects nothing. `denied` always wins over `allowed`. Ids and group names
// are trimmed and compared case-insensitively; comma-separated ids are split.
class RuleSet {
 public:
  RuleSet() = default;

  static std::pair<RuleSet, std::vector<std::string>> resolve(
    const std::vector<std::string>& select,
    const std::vector<std::string>& ignore,
    const std::vector<RuleMetadata>& known_rules);

  [[nodiscard]] bool is_active(std::string_view rule_id) const;
  [[nodiscard]] bool has_active_rule(
    const std::vector<std::string>& known_ids) const;
  [[nodiscard]] RuleSet without(const std::vector<std::string>& rule_ids) const;

 private:
  bool has_allowed_ = false;
  std::vector<std::string> allowed_;
  std::vector<std::string> denied_;
};

[[nodiscard]] std::string unknown_rule_warning(const std::string& rule_id);
[[nodiscard]] std::string_view no_active_rule_warning();

// A language-neutral snapshot of one function passed to a rule provider.
struct RuleFunctionTarget {
  std::string name;
  unsigned int line_start{0};    // 1-based source line
  unsigned int line_end{0};      // 1-based source line
  unsigned int column_start{0};  // 1-based source column
  unsigned int complexity{0};
  bool is_module{false};
  std::vector<std::string> suppressed_rule_ids;
};

struct RuleFileRequest {
  Language language{Language::Unknown};
  std::string path;
  // Decoded, normalized source text; null when the file could not be decoded.
  const std::string* source{nullptr};
  std::vector<RuleFunctionTarget> functions;
};

struct PlannedFunction {
  std::size_t target_index{0};
  std::string name;
  unsigned int line_start{0};
  std::vector<RefactorPlan> plans;
  unsigned int additional_plans{0};
};

// Extension point for future languages. A provider owns its metadata and
// translates language syntax into language-neutral RefactorPlan values. A
// language without a registered provider is inert: it produces no plans and
// rule flags never error for it.
class ILanguageRuleProvider {
 public:
  virtual ~ILanguageRuleProvider() = default;
  [[nodiscard]] virtual Language language() const = 0;
  [[nodiscard]] virtual std::vector<RuleMetadata> rules() const = 0;
  [[nodiscard]] virtual std::vector<PlannedFunction> analyze(
    const RuleFileRequest& request, const RuleSet& active) const = 0;
};

class RuleRegistry {
 public:
  RuleRegistry() = default;
  explicit RuleRegistry(
    std::vector<std::unique_ptr<ILanguageRuleProvider>> providers);

  void register_provider(std::unique_ptr<ILanguageRuleProvider> provider);

  [[nodiscard]] std::vector<RuleMetadata> registered_rules() const;
  [[nodiscard]] std::vector<std::string> registered_rule_ids() const;
  [[nodiscard]] std::optional<RuleMetadata> metadata(
    std::string_view rule_id) const;
  [[nodiscard]] const ILanguageRuleProvider* provider_for(
    Language language) const;
  [[nodiscard]] bool supports(Language language) const;

  [[nodiscard]] std::vector<PlannedFunction> build_plans(
    const RuleFileRequest& request, const RuleSet& active) const;

 private:
  std::vector<std::unique_ptr<ILanguageRuleProvider>> providers_;
};

// Default registry with the Python rule provider registered. Future languages
// register their provider here without changing shared rule types.
[[nodiscard]] const RuleRegistry& default_rule_registry();

// Returns true when the source parses as the given language. Used by the fix
// engine before a patched source is accepted or written.
[[nodiscard]] bool source_parses(std::string_view source, Language language);

#endif
