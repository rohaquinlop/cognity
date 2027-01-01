# Testing and proof

Load this file before editing tests, adding a fixture, or claiming a change
works.

## Test layout

The shared harness is `tests/test_harness.h` and `tests/test_harness.cpp`.
`tests/test_complexity.cpp` holds `main()` and the fixture totals. Area
test sources are `tests/test_rules.cpp`, `tests/test_recursion.cpp`,
`tests/test_config.cpp`, `tests/test_cache.cpp`, `tests/test_cli.cpp`,
`tests/test_fix.cpp`, `tests/test_output.cpp`, `tests/test_sourcing.cpp`,
and `tests/test_misc.cpp`.

- `file_totals` in `tests/test_complexity.cpp` `main()`: each fixture's
  expected total complexity, with its language.
- `rule_cases()` in `tests/test_rules.cpp`: the rule fixtures
  `tests/src/<lang>/test_rules.<ext>`, one function per rule, with the
  expected score per function. A missing, unexpected, duplicated, or wrongly
  scored function fails the test.
- `coverage_cases()` in `tests/test_rules.cpp`: the grammar coverage gate.
  For each language it reads `node-types.json`, expands statement supertypes,
  adds `extra_types`, and expands `extra_prefixes` (for example C/C++
  `preproc_`). Every resulting type must be in `mapped` or `no_score`. A type
  in neither, in both, or absent from the grammar fails.
- `construct_cases()` in `tests/test_rules.cpp`: a fixture table for clause
  and expression rules that the statement gate cannot see. Each entry names
  a fixture function and its expected complexity.
- `module_cases()` in `tests/test_rules.cpp`: the module and script module
  fixture totals, including their script line costs.

The recursion case tables (`recursion_cases()`, `c_recursion_cases()`,
`rust_recursion_cases()`) live in `tests/test_recursion.cpp`.

Fixtures live in `tests/src/<lang>/`. They are analyzer inputs:

- Never edit a fixture to make a test pass.
- Never format them. `tests/src/.clang-format` disables formatting for a
  reason.
- Add a new fixture file or a new function in an existing rule fixture when
  adding a rule case.
- A rule fixture function needs one entry in the owning `rule_cases()` map.
  The map is strict about missing and unexpected names.

## Adding a case

For a file total case:

1. Add `tests/src/<lang>/<fixture>.<ext>`.
2. Add its path, language, and total to `file_totals`.
3. Run `scripts/check.sh test`.

For a rule case:

1. Add one function per rule to `tests/src/<lang>/test_rules.<ext>`.
2. Add its name and expected score to the language's `rule_cases()` map.
3. Run `scripts/check.sh test`.

For a new language:

1. Add the `Language` value and full registry entry.
2. Add the grammar pin and CMake target.
3. Add the builder and recursion resolver.
4. Add `tests/src/<lang>/` fixtures and the test table rows.
5. Add the `COGNITY_NODE_TYPES_*` macro and `coverage_cases()` row.
6. Add tokens, paths, and comment types to the registry tests.
7. Run `scripts/check.sh all`.

## Proof standard

- Reproduce the defect or missing rule before editing. Capture the current
  score and the expected score.
- For Python, compare against Complexipy 9.0.0. Check the version first.
  Compare per-function scores and total. Use the same ignore and script flags
  on both tools.
- For other languages, state the paper rule and the language construct
  mapping. Capture the current score and the expected score.
- Add a test that fails before the fix and passes after it. If the old code
  cannot express the case, state why and add a companion regression case.
- Do not change an expected value to fit new output. Change it only when the
  scoring rule changes on purpose. Name the rule in the commit message.
- The grammar coverage gate does not prove scoring correctness. Add a rule
  fixture for clause, header, and expression rules the gate cannot see, and
  add it to `construct_cases()` when the node is not reachable by the gate.
- Check nested and non-nested forms when nesting changes. Check siblings and
  false positives when a new node is classified.

## Validation commands

- Targeted build and test: `scripts/check.sh test`.
- Full gate: `scripts/check.sh all`.
- Format edited C/C++ files: `scripts/check.sh format-fix`. Pi has no automatic
  format hook, so run this after editing C/C++ source.
- Lint needs a merge-base with `origin/main`. Run `git fetch origin` when the
  lint base is missing.
- Exit `3` is an environment problem, not a code failure. Report the exact
  cause. Do not claim checks passed when they did not run.
- CI tests Linux, macOS, and Windows. Avoid POSIX-only APIs and path
  assumptions. Check Windows path handling when changing sourcing, config, or
  output.

## Reporting

Report the exact commands and exit codes. Report failures with the failing
case or assertion. Keep the final report in three sections:

- Changed files
- Validation results
- Residual risks
