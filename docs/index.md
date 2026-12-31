---
description: Multi-language cognitive complexity analysis with a native CLI, language server, and CI gates.
---

# 🦉 cognity

cognity measures cognitive complexity across supported languages. It parses
source with Tree-sitter, scores every function, and runs as one native binary
for the CLI and the language server.

[Install](start/installation.md) · [First analysis](start/first-run.md) ·
[Commands](run/commands.md) · [Scoring model](reference/scoring.md)

## What it does

- **Multi-language, one shared scoring engine.** Every supported language uses
  the same rules, function identity, and thresholds.
- **Gates for changes.** `--diff`, `--staged`, and snapshots fail only new or
  worse functions. Diff checks pass unchanged code that moves.
- **Refactoring plans.** Python rules suggest guard clauses, helper extraction,
  and predicate extraction. Safe plans apply with `--fix`.
- **One engine for editors and CI.** The language server publishes the same
  threshold diagnostics as the CLI. JSON, CSV, SARIF, and GitLab reports fit
  any pipeline.

## Try it

```bash
pip install cognity
cognity src --max-complexity-allowed 10
```

```text
$ cognity src --plain --max-complexity-allowed 2
src/order.py:1 validate_order 3
```

Functions strictly above the threshold fail the run. Exit codes are `0` for
success, `1` for a threshold failure or run error, and `2` for invalid CLI
arguments.

## Docs

- [Installation](start/installation.md) — every channel and the platform matrix
- [First analysis](start/first-run.md) — read the output and shape the report
- [Languages](start/languages.md) — supported extensions and parser behavior
- [Commands](run/commands.md) — every CLI option and exit code
- [Output formats](run/output.md) — JSON, CSV, SARIF, GitLab, and ordering
- [Settings](run/settings.md) — config discovery, keys, and sections
- [Inline markers](run/markers.md) — suppress functions and report stale markers
- [Diff checks](gate/diff.md) — gate new or worse functions against Git
- [Snapshots](gate/snapshots.md) — baseline an existing codebase
- [Cache](gate/cache.md) — per-function history and delta notes
- [Refactoring rules](refactoring-rules.md) — rules behind `--suggest-refactors`
- [CI](integrate/ci.md) — pipelines, SARIF, and GitLab reports
- [Editors](integrate/editors.md) — LSP setup and diagnostics
- [Complexipy parity](integrate/complexipy.md) — the 9.0.0 compatibility contract
- [Scoring model](reference/scoring.md) — increments, nesting, and exceptions
- [Contribute](develop/contribute.md) — build, tests, and checks
- [Changelog](changelog.md) — released versions and unreleased changes

cognity implements the Cognitive Complexity metric defined by G. Ann Campbell.
The Python score reference is Complexipy 9.0.0. cognity is an independent
project and is not affiliated with or endorsed by SonarSource.
