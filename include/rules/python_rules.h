#ifndef PYTHON_RULES_H
#define PYTHON_RULES_H

#include <memory>

#include "../refactor_rules.h"

// Registers the Python refactoring rules compatible with Complexipy 9.0.0.
[[nodiscard]] std::unique_ptr<ILanguageRuleProvider>
make_python_rule_provider();

#endif
