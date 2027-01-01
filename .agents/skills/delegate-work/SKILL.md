---
name: delegate-work
description: >
    Split a Cognity task across subagents, write the briefs, and integrate
    handoffs. Use when work spans several files, needs a language specialist,
    or needs a fresh reviewer. Requires the Pi subagent tool.
---

# Delegate work

Use this skill when the main Pi session should delegate part or all of a task.
Read `.agents/context/workflow.md` before starting.

## 1. Decide whether to delegate

Keep the task in the main session when one agent can finish it with one
focused edit. Delegate when:

- The task needs read-only research across several files.
- The work divides into independent parts with disjoint files.
- A language specialist is needed for Python, JavaScript/TypeScript, C/C++, or
  Rust.
- Tests need a dedicated author.
- The change needs a fresh read-only review after commit, before push or PR.

## 2. Prepare the context pack

Read `AGENTS.md` and the relevant context files yourself first:

- Always: `.agents/context/workflow.md`
- Code ownership: `.agents/context/architecture.md`
- Scoring or builders: `.agents/context/scoring.md`
- Tests or fixtures: `.agents/context/testing.md`

Read the issue body when an issue exists:

```bash
gh issue view <number>
```

Include settled decisions from the issue in the brief. Do not send an agent to
rediscover a decision that the issue already records.

## 3. Write the brief

Each task needs its own brief. Use the template in
`.agents/context/workflow.md`. Include:

- Issue number or exact user request.
- Goal and acceptance criteria.
- Required context files and source paths.
- Allowed paths and owned files.
- Explicit non-goals.
- Verification command and evidence needed.
- Handoff format.

Subagents have isolated context. They do not see the chat. They do load
`AGENTS.md`, project skills, and the repository tree, but they need the task
contract in the task text.

## 4. Run the right roles

Use the `subagent` tool with `agentScope: "both"` (the default) or `"project"`.

| Work | Role |
|---|---|
| Need file map, call path, or issue context | `scout` |
| Python scoring or recursion | `python-parity` |
| JavaScript, TypeScript, or TSX builder | `javascript-builder` |
| C or C++ builder | `c-builder` |
| Rust builder | `rust-builder` |
| Fixtures, rule tables, coverage gate | `test-author` |
| Docs, scripts, tooling, or repo cleanup | `maintainer` |
| Fresh review | `reviewer` |

Use single mode for one role. Use parallel mode for read-only roles or
disjoint writer scopes. Use chain mode when the next agent needs the previous
output, such as `scout` then `python-parity`.

Do not run two writers on `src/cognitive_complexity.cpp`,
`src/builders/gsg_builder_base.*`, `tests/test_harness.h`,
`tests/test_harness.cpp`, `tests/test_complexity.cpp`,
`src/languages.cpp`, `CMakeLists.txt`, or `CHANGELOG.md` at the same time.
Each `tests/test_<area>.cpp` file has its own writer scope.

Example task text for a scout:

```text
Issue: <issue-number>
Goal: map the Python except* path from tree-sitter node to GSG and scoring.
Read: AGENTS.md; .agents/context/architecture.md; .agents/context/scoring.md;
src/builders/python_gsg_builder.cpp; src/cognitive_complexity.cpp; existing
Python rule fixtures and tests.
Do not edit files. Return file paths with line ranges, the missing mapping,
and the first test to add.
```

Example task text for a writer:

```text
Issue: <issue-number>
Goal: score Python except* handlers like except.
Read: AGENTS.md; .agents/context/architecture.md; .agents/context/scoring.md;
.agents/context/testing.md; the issue.
Allowed paths: src/builders/python_gsg_builder.cpp; tests/src/python/;
tests/test_complexity.cpp.
Do not edit fixtures to hide a failure. Do not commit or push.
Verification: scripts/check.sh test, then scripts/check.sh all.
Use the handoff format from .agents/context/workflow.md.
```

## 5. Integrate and verify

1. Read the handoff. Inspect the actual diff and files.
2. Check scope, fixture integrity, and shared-file ownership.
3. Run the targeted test when useful, then run `scripts/check.sh all` on the
   integrated tree.
4. For any push or PR, complete the pre-push review gate in `AGENTS.md`
   with a fresh `reviewer` subagent and the `pre-push-review` skill. The
   reviewer is read-only.

Do not report completion from a subagent's claim alone. The final tree must
pass `scripts/check.sh all` in the main session.

## 6. Report

Use the required final report sections:

- Changed files
- Validation results
- Residual risks
