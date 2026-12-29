---
description: Cognity measures cognitive complexity for Python, JavaScript, TypeScript, C, and C++ with a native CLI and language server.
---

# Cognity

<div class="cog-hero" markdown>
<p class="cog-eyebrow">Native cognitive complexity analysis</p>
<p class="cog-lede">Cognity parses Python, JavaScript, TypeScript, C, and C++ with Tree-sitter, scores every function, and gates only what a change makes worse. One binary runs the CLI and the language server.</p>
<p class="cog-actions"><a class="cog-button" href="start/installation/">Install Cognity</a> <a class="cog-button cog-button--ghost" href="start/first-run/">Run the first analysis</a></p>
</div>

## What you get

<div class="cog-grid" markdown>
<div class="cog-card" markdown>

### One analyzer for five languages

Score Python, JavaScript, TypeScript/TSX, C, and C++ with the same rule set and the same function identity.

</div>
<div class="cog-card" markdown>

### Gates for changes

Use `--diff`, `--staged`, and snapshots to fail only new or worse functions. Diff checks pass unchanged code that moves.

</div>
<div class="cog-card" markdown>

### Refactoring plans

Python rules suggest guard clauses, helper extraction, and predicate extraction. Safe plans can apply with `--fix`.

</div>
<div class="cog-card" markdown>

### One engine for editors and CI

The language server publishes the same threshold diagnostics as the CLI. JSON, CSV, SARIF, and GitLab reports fit any pipeline.

</div>
</div>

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

## Where to go next

- [Install Cognity](start/installation.md) for every channel and the platform matrix.
- [Run the first analysis](start/first-run.md) to read the output and shape the report.
- [Check supported languages](start/languages.md) and file extensions.
- [Gate a change](gate/diff.md) with diff checks, snapshots, and the cache.
- [Connect CI and editors](integrate/ci.md) with reports and the language server.
- [Read the scoring model](reference/scoring.md) for the rules behind each score.

<p class="cog-note">Cognity implements the Cognitive Complexity metric defined
by G. Ann Campbell. The Python score reference is Complexipy 9.0.0. Cognity is
an independent project and is not affiliated with or endorsed by
SonarSource.</p>
