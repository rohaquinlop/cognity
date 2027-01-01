# Workflow, delegation, and handoff

Load this file before splitting work, starting subagents, or handing a task to
another agent.

## Lead responsibilities

The main Pi session is the lead. The lead owns the task, the final diff, the
integration, and the final report.

- Read the issue or contract and the linked decisions first.
- Reproduce or inspect the current behavior before delegating.
- Split work only when the parts are independent or need a specialist.
- Give each agent a brief with enough context to work without the chat.
- Keep one writer per shared file.
- Review every handoff and inspect the resulting diff.
- Update `CHANGELOG.md` under `Unreleased` for user-visible changes during
  integration; the lead owns it unless handing it to one writer.
- Run `scripts/check.sh all` on the integrated tree before reporting done.
- Do not commit, push, or edit issues unless the user asks.
- Follow the pre-push review gate in `AGENTS.md`.

## Pi setup

Pi loads `AGENTS.md` automatically. It discovers project skills from
`.agents/skills/`.

The global Pi `subagent` extension loads project roles from
`.agents/agents/`. The `subagent` tool supports:

- Single mode: `{ agent, task }`
- Parallel mode: `{ tasks: [...] }`
- Chain mode: `{ chain: [...] }`

Use `agentScope: "both"` (the default in this repo) or `"project"`. The
repository must be trusted in Pi. Subagents run in isolated Pi processes and
automatically load `AGENTS.md` and project skills.

Subagents do not see this chat. Put the task contract, issue number, required
reads, scope, and expected output in the task text.

## When to delegate

Delegate when:

- Research spans several files and the main context should stay focused.
- The task needs a language specialist (Python, JavaScript/TypeScript, C/C++,
  Rust).
- Test design is separate from implementation.
- A fresh reviewer inspects the committed change before push or PR.
- Several read-only investigations can run in parallel.

Do not delegate a tiny single-file edit. Do not split work across agents when
they need the same file at the same time.

## Role selection

| Role | Use when | Main outputs |
|---|---|---|
| `scout` | Need a call path, file map, or missing context | Findings, file paths, evidence, next read |
| `python-parity` | Python scoring, Python recursion, Complexipy checks | Diff, tests, oracle evidence |
| `javascript-builder` | JavaScript, TypeScript, or TSX rules | Diff, tests, paper mapping |
| `c-builder` | C or C++ rules, preprocessor, recursion | Diff, tests, paper mapping |
| `rust-builder` | Rust rules, expression forms, recursion | Diff, tests, paper mapping |
| `test-author` | Fixtures, rule tables, coverage gate, test gaps | New tests, failing/passing evidence |
| `maintainer` | Docs, scripts, tooling, and repo cleanup | Clean diff, deleted/renamed paths |
| `reviewer` | Fresh review of a committed change | Findings in `pre-push-review` format, no edits |

## Shared files and write locks

Do not assign two writers to these files at the same time. The lead owns them
unless the lead hands one to a single agent:

- `src/cognitive_complexity.cpp`
- `src/builders/gsg_builder_base.cpp` and `.h`
- `tests/test_harness.h` and `tests/test_harness.cpp`
- `tests/test_complexity.cpp`
- `src/languages.cpp`
- `CMakeLists.txt`
- `CHANGELOG.md`

Each `tests/test_<area>.cpp` file has its own writer scope.

Read-only scouts and reviewers can run in parallel with one writer. Parallel
writers must own disjoint file sets.

## Brief template

Give every subagent a brief with these fields:

```text
Issue or contract: #<n> or exact user request
Goal: one sentence with the expected behavior
Context files: AGENTS.md plus the relevant .agents/context/* files
Read first: issue body, decision sections, relevant tests and source paths
Scope: what to change and what not to change
Allowed paths: exact files or directories
Constraints: fixture policy, shared-file rules, no commit or push
Verification: commands to run and evidence to return
Return: handoff fields below
```

For a read-only role, state `Do not edit files` and list the questions to
answer. Include the issue body and settled decisions in the brief; the
reviewer's `readonly_bash` tool cannot run `gh issue view`. For a writer role,
state the owned files and the acceptance command.

## Handoff template

Every writer subagent returns:

```text
Status: done | blocked | needs decision
Files changed: path and one-line change each, or none
Findings and evidence: exact commands, scores, line references
Verification: command, exit code, result
Open risks: unresolved edge cases or follow-up issues
Next read or next step: one concrete action for the lead
```

Read-only roles return the format defined by their role or the invoked skill.

If a subagent is blocked, it must state what it tried and what it needs. It
must not invent test results or silently skip a check.

## Integration and review

1. Read the handoff and inspect the diff. Do not accept a summary alone.
2. Check that the agent stayed inside its allowed paths.
3. Check that fixtures were not edited to fit the result.
4. Run the relevant targeted test, then `scripts/check.sh all`.
5. Commit locally when the user asks.
6. Before push or PR, complete the pre-push review gate in `AGENTS.md` with a
   fresh `reviewer` subagent and the `pre-push-review` skill.

If the change needs a product decision, stop and ask the user one short
question. Do not let an agent choose a scoring rule or user-facing default.

## Issue and PR flow

- Read the linked issue with `gh issue view <n>` before implementing.
- Check the full issue body and settled decisions. Earlier chat may be
  compacted.
- Use the `git-commit` skill before committing. Commit only when asked.
- Before any push or PR, complete the pre-push review gate in `AGENTS.md`.
- Use the `create-pr` skill when asked to open a pull request. Include the
  review result in the PR body.
- Keep issue and PR text in normal prose. Do not include AI footers.

## CI behavior

- `ci.yml` detects changed files and skips the C/C++ build matrix and lint jobs
  for docs-only changes.
- Apply the `ci:skip` label to a pull request to skip the heavy CI jobs.
- Apply the `ci:full` label to a docs-only pull request to force the heavy CI
  jobs.
- Keep workflow actions pinned to commit SHAs with a version comment.
- `actionlint` and `zizmor` run in the `Workflow checks` job. zizmor gates at
  medium severity or higher.
