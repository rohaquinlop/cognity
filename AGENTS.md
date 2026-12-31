# Cognity — agent guide

Cognity computes cognitive complexity per function for Python, JavaScript,
TypeScript/TSX, C, C++, and Rust. Complexipy 9.0.0 is the reference for Python
scores. The SonarSource Cognitive Complexity paper is the reference for all
languages.

Read this file first. Then load only the context packs that the task needs:

- `.agents/context/architecture.md` — data flow, file ownership, and invariants.
- `.agents/context/scoring.md` — paper rules, Complexipy parity, and language decisions.
- `.agents/context/testing.md` — fixtures, rule tables, coverage gate, and proof.
- `.agents/context/workflow.md` — delegation, handoff, review, and issue flow.
- `.agents/context/docs.md` — documentation site, page map, and docs style rules.

## Project status

Cognity is unreleased. Do not label changes as breaking changes or add
`BREAKING CHANGE:` notes to commits, pull requests, issues, or docs. There is
no released Cognity API, output format, or config contract to preserve.

## Sources of truth

Use this order when instructions conflict:

1. Explicit user instruction.
2. Open issue or pull request contract.
3. Complexipy 9.0.0 behavior for Python scores.
4. The Cognitive Complexity paper for other languages.
5. Repository rules in this file and the linked context packs.

Do not guess reference behavior. Read the code, run the oracle, or ask one
focused question. Do not list assumptions.

## Prerequisites

- CMake ≥ 3.16, a C++23 compiler, git
- `uv` — runs the pinned clang tools (`uvx clang-format@23.1.5`,
  `uvx clang-tidy@23.1.4`, see `scripts/lib/tools.sh`)
- `complexipy` 9.0.0 for Python parity checks. Check `complexipy --version`.
  Use `uvx complexipy@9.0.0 ...` when no matching binary is on `PATH`.

## Commands

Always use `scripts/check.sh`. CI, Pi agents, and humans run the same commands.

| Command | What it does |
|---|---|
| `scripts/check.sh format` | clang-format check on `src/`, `include/`, `tests/` |
| `scripts/check.sh format-fix` | apply clang-format to the same files |
| `scripts/check.sh build` | configure + build in `build/check` (Debug) |
| `scripts/check.sh test` | build + `ctest` |
| `scripts/check.sh complexity` | report the top functions above 15 and fail when any function exceeds 15 |
| `scripts/check.sh lint` | clang-tidy on lines changed vs merge-base with `origin/main` |
| `scripts/check.sh all` | format, test, complexity, lint |

Exit codes: `0` pass, `1` a check failed, `2` usage error, `3` environment
problem (configure or fetch failed, missing tool, lint base not found — run
`git fetch origin`).

Run the binary: `build/check/cognity <paths> [-l py,js] [-mx N]`.

**Done means `scripts/check.sh all` exits 0.** Report the command, exit code,
and failures. Do not describe a check as passed without running it. If a check
cannot run, report exit code `3` and the cause.

## Workflow

1. Read the issue or pull request first when the task names one
   (`gh issue view <n>`). Read settled decisions in the issue body.
2. Run `git status --short` and preserve unrelated changes. Do not reset,
   amend, or overwrite another agent's work.
3. Reproduce the current behavior before editing. For Python, capture the
   Complexipy 9.0.0 score. For other languages, capture the current Cognity
   score and the paper rule.
4. Find the owning file in `.agents/context/architecture.md`. Put
   language-independent rules in `src/cognitive_complexity.cpp` first. Change
   a builder only when the language emits different GSG nodes.
5. Add or update tests. Never edit a fixture to make a test pass. Never format
   fixtures under `tests/src/`.
6. Update `CHANGELOG.md` under `Unreleased` for user-visible changes. Match
   the existing `### Added`, `### Changed`, and `### Fixed` subsections and end
   each entry with a `(#<issue>, ...)` reference group for linked issues; omit
   the reference group when there is no linked issue. Skip internal-only
   changes. The lead owns this edit unless the lead hands it to one writer.
7. Run `scripts/check.sh all`. Fix failures before reporting done.
8. Do not commit or push unless the user asks. Leave the diff clean and
   reviewable.
9. Before any push or pull request, complete the pre-push review gate below.
10. End with a compact report: changed files, validation results, residual
    risks. Keep the same headings in every report.

If a task needs a product decision, ask one short question. Do not choose a
user-facing default or scoring rule without agreement.

## Pre-push review gate

This gate applies before any push or pull request.

- Commit locally before review. The first review covers `HEAD` against the target branch merge base.
- Run `scripts/check.sh all` and a fresh `reviewer` subagent with the `pre-push-review` skill at the current `HEAD`.
- The main Pi session calls the `subagent` tool. Subagents do not call subagents.
- Label each finding as blocking or non-blocking. The lead makes the final triage.
- A blocking finding is a contract violation, wrong behavior, regression, or shared-path risk.
- A non-blocking finding is an edge case outside the contract, cleanup, or a pre-existing problem.
- Fix blocking findings, rerun `scripts/check.sh all`, commit, and rerun a fresh review at the new `HEAD`.
- If `HEAD` changes for any reason after review, rerun a fresh review at the new `HEAD`.
- For a follow-up review, pass the last reviewed SHA, prior findings, and target branch.
- Ask the reviewer to review `<last-reviewed-sha>..HEAD` plus affected callers and invariants.
- Record new findings outside that follow-up scope as deferred. Blocking findings inside it still block the push.
- After two finding rounds, check convergence. Escalate if findings do not shrink or scope grows.
- At escalation, ask the user to continue, split the change, or defer non-blocking findings.
- If many necessary fixes remain, split the branch or issue. Review each part with its own gate.
- Stop when no blocking finding remains at the current `HEAD`. Record deferred findings.
- Do not push or open a pull request while a blocking finding is open at the current `HEAD`.
- Record the reviewed SHA/tree, scope endpoints, result, and deferred findings in the PR body and final report.

## Architecture

```
file → sourcing.cpp (language by extension, ignore files, excludes)
     → tree-sitter parse
     → per-language builder (src/builders/*) → GSG (include/gsg.h)
     → compute_cognitive_complexity_gsg (src/cognitive_complexity.cpp) → score per function
     → output.cpp (text / JSON / CSV)
```

- `include/gsg.h`: `GSGNodeKind`, `GSGNode` (`kind`, `name`, `loc`,
  `addl_cost`, `children`), `Language`, `SourceLoc`, and `IBuilder`.
- `src/builders/gsg_builder_base.cpp`: shared expression and statement rules
  driven by per-language specs. `ExprBuilderBase` owns boolean sequences and
  parentheses. `StmtBuilderBase` owns if/else-if, loops, switch, try/ternary,
  jumps, and default walking. Python uses only `ExprBuilderBase`; JavaScript,
  TypeScript, C, C++, and Rust use `StmtBuilderBase`.
- `src/builders/python_gsg_builder.cpp`, `javascript_gsg_builder.cpp`,
  `c_gsg_builder.cpp`, and `rust_gsg_builder.cpp` hold language special cases.
- `src/cognitive_complexity.cpp` holds the language-independent scoring rules
  (increments and nesting).
- `src/languages.cpp` is the single language registry. Each `Language` value
  needs one complete entry. A `static_assert` fails the build otherwise.
- `src/builders/*_recursion.cpp` and `src/recursion.cpp` resolve recursion
  cycles per language and find strongly connected components.
- `src/sourcing.cpp`, `src/gitignore.cpp`, `src/config.cpp`,
  `src/cli_arguments.cpp`, `src/output.cpp`, and `src/console.cpp` own file
  discovery, config, CLI, and output.

Before editing a shared file, read `.agents/context/architecture.md` and
check which other roles or agents own it.

## Non-negotiables

- Python expected values come from Complexipy. When Cognity and Complexipy
  disagree, Cognity is wrong unless the user says otherwise.
- The scoring algorithm is language-independent. Builders emit GSG nodes;
  shared algorithms score them.
- `addl_cost` carries expression costs such as boolean-operator sequences.
  It is not a substitute for a missing GSG node.
- Never edit a fixture to make a test pass. Change an expected value only when
  the scoring rule changes on purpose. Name the rule in the commit message.
- Keep the coverage gate complete. `coverage_cases()` checks every grammar
  statement type plus extra clause and preprocessor types. `construct_cases()`
  checks clause and expression fixture scores. The gate does not prove the
  builder scores the node correctly.
- A new `.cpp` file goes in every CMake target that compiles it. `cognity`
  lists all sources; `cognity_tests` excludes `main.cpp`, `output.cpp`, and
  `sourcing.cpp`.
- Use relative includes (`"../include/x.h"`).
- CI builds and tests on Linux, macOS, and Windows with MSVC. Avoid POSIX-only
  APIs and compiler-specific extensions.
- Do not change user-facing CLI text unless the task is about it.
- Do not hand-format C/C++ source. Run `scripts/check.sh format-fix` after
  C/C++ edits.
- Pi loads `AGENTS.md`. Pi discovers skills from `.agents/skills/`. The Pi
  `subagent` extension loads project roles from `.agents/agents/`. Keep those
  paths canonical; do not add duplicate copies of agent resources.

## Delegation

Use the roles in `.agents/agents/` when a task has distinct research,
language, test, or review work. The main agent is the lead. The lead owns the
final diff, integration, and final report.

| Role | Use for | Writes |
|---|---|---|
| `scout` | Read-only reconnaissance, call-path tracing, missing-context checks | No |
| `python-parity` | Python scoring, Python recursion, Complexipy 9.0.0 checks | Yes |
| `javascript-builder` | JavaScript, TypeScript, and TSX builders and recursion | Yes |
| `c-builder` | C and C++ builders, preprocessor rules, and recursion | Yes |
| `rust-builder` | Rust builders, expression rules, and recursion | Yes |
| `test-author` | Fixtures, rule tables, coverage gate, and test gaps | Yes |
| `maintainer` | Docs, scripts, build/tooling cleanup, and resource hygiene | Yes |
| `reviewer` | Fresh read-only review after commit, before push or PR | No |

Rules for delegation:

- Run read-only roles in parallel. Keep one writer per shared file.
- Do not send two writers to `src/cognitive_complexity.cpp`,
  `src/builders/gsg_builder_base.*`, `tests/test_complexity.cpp`,
  `src/languages.cpp`, `CMakeLists.txt`, or `CHANGELOG.md` at the same time.
- Give every agent a brief with the issue or contract, goal, scope, allowed
  paths, context files to read, constraints, verification, and return format.
- Require evidence. A handoff must list files changed, commands run, results,
  and open risks.
- The lead verifies the integration and runs `scripts/check.sh all` again. Do
  not trust a subagent's test claim without checking the final tree.
- Subagents do not commit, push, edit issues, or edit pull requests unless the
  lead explicitly gives that task.

The full brief and handoff templates are in
`.agents/context/workflow.md` and `.agents/skills/delegate-work/SKILL.md`.

## Skills

Pi discovers skills from `.agents/skills/`. The skill files are project
resources; read the skill before running its workflow.

- `git-commit` — inspect, group, and commit changes.
- `create-pr` — build a PR title and body from the branch diff.
- `delegate-work` — split work across the roles and integrate handoffs.
- `pre-push-review` — run the mandatory local review before push or PR.
- `scoring-change` — implement or fix a scoring rule with fixture proof.

## Pi setup

- Pi loads this `AGENTS.md` file automatically. It discovers project skills
  from `.agents/skills/`.
- The `subagent` extension is global (`~/.pi/agent/extensions/subagent/`)
  and loads project roles from `.agents/agents/`. Install it from the Pi
  configuration repository (`https://github.com/rohaquinlop/my-pi-config`),
  which also provides `agent/agents/reviewer.md`; the extension needs
  `.agents/agents/` project-role discovery and `readonly: true` support for
  `readonly_bash`. This repository does not vendor a copy; a local copy
  conflicts with the global extension's `subagent` tool. The main session
  calls the `subagent` tool with `agentScope: "project"` or `"both"`.
  Subagents do not call subagents.
- Subagents have isolated context. They load `AGENTS.md` and project skills,
  but they do not see the chat. Put the task contract in every task.
- Pi has no automatic format or stop hook here. Run
  `scripts/check.sh format-fix` after editing C/C++ files. Run
  `scripts/check.sh all` before reporting done.
