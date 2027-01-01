#include "../include/refactor_rules.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <utility>

#include <tree_sitter/api.h>

#include "../include/languages.h"
#include "../include/rules/python_rules.h"
#include "../include/ts_handles.h"

namespace {

std::string trim_upper(std::string value) {
  size_t begin = value.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) return {};
  size_t end = value.find_last_not_of(" \t\r\n");
  value = value.substr(begin, end - begin + 1);
  for (char& c : value)
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return value;
}

std::vector<std::string> split_ids(const std::vector<std::string>& values) {
  std::vector<std::string> out;
  for (const auto& value : values) {
    size_t start = 0;
    while (start <= value.size()) {
      size_t comma = value.find(',', start);
      out.push_back(value.substr(
        start, comma == std::string::npos ? std::string::npos : comma - start));
      if (comma == std::string::npos) break;
      start = comma + 1;
    }
  }
  return out;
}

std::vector<std::string> normalize_ids(const std::vector<std::string>& values) {
  std::vector<std::string> out;
  for (const auto& value : values) {
    std::string id = trim_upper(value);
    if (!id.empty()) out.push_back(std::move(id));
  }
  return out;
}

std::vector<std::string> expand_groups(
  const std::vector<std::string>& ids,
  const std::vector<RuleMetadata>& known_rules) {
  std::vector<std::string> out;
  for (const auto& id : ids) {
    bool expanded = false;
    for (const auto& meta : known_rules) {
      std::string category =
        trim_upper(std::string(rule_category_name(meta.category)));
      if (category == id) {
        out.push_back(trim_upper(meta.id));
        expanded = true;
      }
    }
    if (!expanded) out.push_back(id);
  }
  return out;
}

std::vector<std::string> known_rule_names(
  const std::vector<RuleMetadata>& known_rules) {
  std::vector<std::string> known;
  known.reserve(known_rules.size() + 2);
  for (const auto& meta : known_rules) known.push_back(trim_upper(meta.id));
  known.emplace_back("COMPLEXITY");
  known.emplace_back("READABILITY");
  return known;
}

void append_unique(std::vector<std::string>& out,
                   const std::vector<std::string>& ids) {
  for (const auto& id : ids)
    if (std::ranges::find(out, id) == out.end()) out.push_back(id);
}

std::vector<std::string> collect_unknown_ids(
  const std::vector<std::string>& select_split,
  const std::vector<std::string>& ignore_split,
  const std::vector<std::string>& known) {
  std::vector<std::string> unknown;
  for (const auto* source : {&select_split, &ignore_split}) {
    for (const auto& raw : *source) {
      std::string id = trim_upper(raw);
      if (std::ranges::find(known, id) == known.end()) unknown.push_back(id);
    }
  }
  std::ranges::sort(unknown);
  const auto tail = std::ranges::unique(unknown);
  unknown.erase(tail.begin(), tail.end());
  return unknown;
}

}  // namespace

std::string_view rule_category_name(RuleCategory category) {
  switch (category) {
    case RuleCategory::Complexity:
      return "Complexity";
    case RuleCategory::Readability:
      return "Readability";
  }
  return "Complexity";
}

std::string_view applicability_name(Applicability applicability) {
  switch (applicability) {
    case Applicability::MachineApplicable:
      return "Safe to apply";
    case Applicability::MaybeIncorrect:
      return "Needs review";
    case Applicability::Informational:
      return "Informational";
  }
  return "Informational";
}

std::string_view applicability_wire_name(Applicability applicability) {
  switch (applicability) {
    case Applicability::MachineApplicable:
      return "MachineApplicable";
    case Applicability::MaybeIncorrect:
      return "MaybeIncorrect";
    case Applicability::Informational:
      return "Informational";
  }
  return "Informational";
}

std::string_view applicability_icon(Applicability applicability) {
  switch (applicability) {
    case Applicability::MachineApplicable:
      return "*";
    case Applicability::MaybeIncorrect:
      return "!";
    case Applicability::Informational:
      return "i";
  }
  return "i";
}

std::string_view category_icon(RuleCategory category) {
  switch (category) {
    case RuleCategory::Complexity:
      return "\xE2\x96\xB2";
    case RuleCategory::Readability:
      return "\xE2\x97\x86";
  }
  return "\xE2\x96\xB2";
}

std::string_view category_icon_ascii(RuleCategory category) {
  switch (category) {
    case RuleCategory::Complexity:
      return "^";
    case RuleCategory::Readability:
      return "*";
  }
  return "^";
}

std::pair<RuleSet, std::vector<std::string>> RuleSet::resolve(
  const std::vector<std::string>& select,
  const std::vector<std::string>& ignore,
  const std::vector<RuleMetadata>& known_rules) {
  const auto known = known_rule_names(known_rules);
  auto select_split = split_ids(select);
  auto ignore_split = split_ids(ignore);
  auto select_ids = expand_groups(normalize_ids(select_split), known_rules);
  auto ignore_ids = expand_groups(normalize_ids(ignore_split), known_rules);
  auto unknown = collect_unknown_ids(select_split, ignore_split, known);

  RuleSet set;
  set.has_allowed_ = !select_split.empty();
  if (set.has_allowed_) append_unique(set.allowed_, select_ids);
  append_unique(set.denied_, ignore_ids);
  return {std::move(set), std::move(unknown)};
}

bool RuleSet::is_active(std::string_view rule_id) const {
  std::string id = trim_upper(std::string(rule_id));
  if (has_allowed_ && std::ranges::find(allowed_, id) == allowed_.end())
    return false;
  return std::ranges::find(denied_, id) == denied_.end();
}

bool RuleSet::has_active_rule(const std::vector<std::string>& known_ids) const {
  return std::ranges::any_of(
    known_ids, [&](const std::string& id) { return is_active(id); });
}

RuleSet RuleSet::without(const std::vector<std::string>& rule_ids) const {
  RuleSet out = *this;
  for (const auto& id : normalize_ids(rule_ids))
    if (std::ranges::find(out.denied_, id) == out.denied_.end())
      out.denied_.push_back(id);
  return out;
}

std::string unknown_rule_warning(const std::string& rule_id) {
  if (rule_id.empty())
    return "Empty rule id in select or ignore; it matches no rule.";
  return "Unknown rule id '" + rule_id + "'; it matches no registered rule.";
}

std::string_view no_active_rule_warning() {
  return "No refactoring rule is active after select and ignore.";
}

RuleRegistry::RuleRegistry(
  std::vector<std::unique_ptr<ILanguageRuleProvider>> providers)
    : providers_(std::move(providers)) {}

void RuleRegistry::register_provider(
  std::unique_ptr<ILanguageRuleProvider> provider) {
  if (provider == nullptr) return;
  const Language lang = provider->language();
  for (auto& existing : providers_) {
    if (existing->language() == lang) {
      existing = std::move(provider);
      return;
    }
  }
  providers_.push_back(std::move(provider));
}

std::vector<RuleMetadata> RuleRegistry::registered_rules() const {
  std::vector<RuleMetadata> out;
  for (const auto& provider : providers_)
    for (const auto& meta : provider->rules()) out.push_back(meta);
  return out;
}

std::vector<std::string> RuleRegistry::registered_rule_ids() const {
  std::vector<std::string> out;
  for (const auto& meta : registered_rules()) out.push_back(meta.id);
  return out;
}

std::optional<RuleMetadata> RuleRegistry::metadata(
  std::string_view rule_id) const {
  const std::string needle = trim_upper(std::string(rule_id));
  for (const auto& provider : providers_) {
    for (const auto& meta : provider->rules()) {
      if (trim_upper(meta.id) == needle) return meta;
    }
  }
  return std::nullopt;
}

const ILanguageRuleProvider* RuleRegistry::provider_for(
  Language language) const {
  for (const auto& provider : providers_)
    if (provider->language() == language) return provider.get();
  return nullptr;
}

bool RuleRegistry::supports(Language language) const {
  return provider_for(language) != nullptr;
}

std::vector<PlannedFunction> RuleRegistry::build_plans(
  const RuleFileRequest& request, const RuleSet& active) const {
  const ILanguageRuleProvider* provider = provider_for(request.language);
  if (provider == nullptr) return {};
  return provider->analyze(request, active);
}

const RuleRegistry& default_rule_registry() {
  static const RuleRegistry registry = []() {
    RuleRegistry r;
    r.register_provider(make_python_rule_provider());
    return r;
  }();
  return registry;
}

bool source_parses(std::string_view source, Language language) {
  const LanguageInfo* info = language_info(language);
  if (info == nullptr) return false;
  if (!source_fits_parser(source.size())) return false;
  TsParser parser(ts_parser_new());
  if (!parser) return false;
  if (!ts_parser_set_language(parser.get(), info->grammar("source")))
    return false;
  TsTree tree(ts_parser_parse_string(parser.get(), nullptr, source.data(),
                                     static_cast<uint32_t>(source.size())));
  if (!tree) return false;
  TSNode root = ts_tree_root_node(tree.get());
  return !ts_node_is_error(root) && !ts_node_has_error(root);
}
