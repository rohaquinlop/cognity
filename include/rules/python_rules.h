#ifndef PYTHON_RULES_H
#define PYTHON_RULES_H

#include <memory>

#include "../refactor_rules.h"

// Registers the Python refactoring rules compatible with the reference
// implementation.
[[nodiscard]] std::unique_ptr<ILanguageRuleProvider>
make_python_rule_provider();

#endif
