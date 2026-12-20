---
name: scoring-change
description: >
    Implement or fix a cognitive complexity rule in Cognity. Use for scoring
    changes, builder node mappings, recursion changes, expected fixture
    values, and Python parity work.
---

# Scoring change

Use this skill for any change that affects a complexity score or a recursion
increment.

## 1. Load the contract

Read `AGENTS.md`, then:

- `.agents/context/architecture.md`
- `.agents/context/scoring.md`
- `.agents/context/testing.md`
- The linked issue or PR, including its evidence and decisions.

For Python issues, check the Complexipy version:

```bash
complexipy --version
# or
uvx complexipy@9.0.0 --version
```

Use version 9.0.0. An older package can be installed beside a newer CLI
binary. Do not trust an unversioned result.

## 2. Reproduce the gap

Capture the current score with Cognity:

```bash
scripts/check.sh test
build/check/cognity <path> --output-json
```

Use a small fixture or temporary source file. Capture the expected score:

- Python: run Complexipy 9.0.0 with the same flags.
- Other languages: apply the paper rule and name the construct.

State the rule in one sentence. If the rule or language mapping is not
settled, stop and ask one question.

## 3. Find the right layer

Use `.agents/context/architecture.md` to choose the change point.

- Scoring rule for all languages: `src/cognitive_complexity.cpp`.
- Shared statement or expression shape: `src/builders/gsg_builder_base.cpp`.
- Language-specific node mapping: the matching builder and its spec.
- Same-file recursion: the matching `*_recursion.cpp` and
  `src/recursion.cpp`.
- Language registration: `src/languages.cpp` and `CMakeLists.txt`.

Do not add a language special case to the shared scoring function when the
language can emit the correct GSG node.

## 4. Add proof before or with the fix

- Add a fixture under `tests/src/<lang>/`.
- Add a total row or a strict rule-case entry.
- Make the new case fail before the fix when practical.
- Cover nesting and non-nesting forms.
- Do not edit an existing fixture to make a test pass.
- Do not format fixtures.
- For clause, header, or expression rules, add a rule fixture. The statement
  coverage gate does not see those rules.
- For a new statement node type, add it to `mapped` or `no_score` in
  `coverage_cases()`.

## 5. Implement

Keep the diff small. Change one owner at a time. Preserve unrelated behavior.

For Python, compare per-function scores and total against Complexipy 9.0.0.
For other languages, verify paper conformance and cross-language consistency.
Do not change user-facing CLI text in a scoring change.

## 6. Verify

Run:

```bash
scripts/check.sh test
scripts/check.sh all
```

Pi has no automatic format hook. Run `scripts/check.sh format-fix`
after editing C/C++ files. If the check exits `3`, report the environment
problem and do not claim a pass.

Report the exact commands, exit codes, fixture changes, and residual risks.
