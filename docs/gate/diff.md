# Diff checks

A diff check compares each function with a Git reference. It fails only
functions that a change makes new or worse, so an existing codebase can pass
while new code follows the threshold.

```bash
# Working tree against a Git reference
cognity src --diff HEAD~1

# Working tree against a branch
cognity src --diff main

# Diff table only, no diff gate
cognity src --diff-only main

# Staged changes against HEAD or the selected reference
cognity src --staged
```

## What fails

`--diff <ref>` exits 1 for a NEW or REGRESSED function above the threshold. A
file move or function rename passes when the body is unchanged and the removed
function is at least as complex.

`--diff-only <ref>` prints the diff table but does not apply the diff gate. The
normal threshold gate still decides the exit code. When both `--diff` and
`--diff-only` are set, Cognity warns and uses `--diff-only`.

`--staged` compares the Git index with `HEAD` or the selected reference. Outside
a Git repository it warns and skips enforcement, so the staged diff does not
decide the exit code.

## Function identity

Diff checks key duplicate function names as `name`, `name#2`, and `name#3` in
source order. This includes property getters and setters. Every supported
language uses the same keys.

Ignore marker stripping in diff comparisons follows each language's comment
syntax: `#`, `//`, and `/* */`.

## Nested repositories and missing references

Nested repositories compare at the Git link commit the outer repository pins.
An unpinned nested repository, or a missing pinned commit, warns and reports as
NEW. Detection uses the outer resolved commit, not the current index. Untracked
or index-removed nested repositories use the outer Git pin, or warn as
unpinned.

Cognity warns when Git is missing or a reference cannot be resolved. Affected
functions report as NEW. Git warnings go to stderr.

## Reports

`--failed` lists only functions the active gate fails. Console rows mark
functions above the threshold that pass a gate as `PASSED (ALLOWED)`.

Diff runs add `baselineState` to SARIF results. When the diff decides the exit
code, SARIF levels and GitLab severities mark failing and allowed findings.
JSON and CSV keep their current schema. See
[Output formats](../run/output.md).

## Config defaults

```toml
[diff]
branch = "main" # default reference for --diff and --diff-only
staged = true # compare staged changes by default
```

`branch = ""` disables the section, including `staged`. Only `[diff] branch`
and `[diff] staged` apply from config; top-level `staged` and `diff_only` keys
are ignored. These settings print a warning when they change the exit-code
gate, unless the matching CLI flag or `--isolated` pins the run. See
[Settings](../run/settings.md).

For a baseline that does not need a Git reference, use
[Snapshots](snapshots.md). For a CI job, see [CI](../integrate/ci.md).
