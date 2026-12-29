# Diff and Snapshots

Cognity can gate a change instead of gating the whole codebase. Diff checks
compare each function with a git reference. Snapshot baselines record the
current state of an existing codebase.

## Complexity diff

```bash
# Compare the working tree with a git reference
cognity src --diff HEAD~1

# Show the diff table without the gate
cognity src --diff-only main

# Compare staged changes
cognity src --staged
```

`--diff <ref>` compares the working tree against a git reference and exits 1
for a NEW or REGRESSED function above the threshold. A file move or function
rename passes when the body is unchanged and the removed function is at least
as complex.

`--diff-only <ref>` shows the same report without the diff gate. The normal
threshold still decides the exit code. When both `--diff` and `--diff-only` are
set, Cognity warns and uses `--diff-only`.

`--staged` compares the git index against `HEAD` or the selected reference.
Outside a git repository it warns and skips enforcement, so the run does not
fail on the threshold.

### Nested repositories

Nested repositories compare at the gitlink commit the outer repository pins.
Unpinned nested repositories and missing pinned commits warn and report as NEW.
Nested repository detection uses the outer resolved commit, not the current
index: untracked or index-removed nested repositories use the outer gitlink pin
or warn as unpinned.

### Missing git or references

Without git, or with a missing reference, Cognity prints a warning and treats
the affected functions as NEW. Git warnings for unresolved files, nested
repository pins, and missing references go to stderr.

### Function keys and reports

`--diff` and `--staged` use the function keys `name`, `name#2`, and `name#3` in
source order for duplicate names, including property getters and setters.

`--failed` lists only functions the active gate fails. Console rows mark
functions above the threshold that pass a gate as `ALLOWED`. Diff runs add
`baselineState` to SARIF results. When the diff decides the exit code, SARIF
levels and GitLab severities mark failing and allowed findings. JSON and CSV
keep their current schema.

`--diff` and `--diff-only` compare every supported language. Ignore marker
stripping in diff comparisons uses `#`, `//`, and `/* */` comment syntax.

### Config defaults

```toml
[diff]
branch = "main" # default reference for --diff and --diff-only
staged = true # compare staged changes by default
```

`branch = ""` disables the section, including `staged`. CLI flags override
config values. Only `[diff] branch` and `[diff] staged` apply from config;
top-level `staged` and `diff_only` keys are ignored. `snapshot-create = true`,
`[diff] branch`, and `[diff] staged` print a warning when they change the
exit-code gate, unless the matching CLI flag, `--config`, or `--isolated` pins
the run. See [Configuration](configuration.md).

## Snapshot baselines

```bash
# Record functions above the threshold
cognity src --snapshot-create --max-complexity-allowed 15

# Skip snapshot comparison
cognity src --snapshot-ignore
```

`--snapshot-create` writes `cognity-snapshot.json` with functions above the
threshold. `--compat complexipy` restores `complexipy-snapshot.json`.

Snapshots keep entries for files outside the run, drop deleted files on
rewrite, and key duplicate function names as `name#2`, `name#3`.
`--snapshot-ignore` skips snapshot comparison and rewriting, falling back to
the absolute threshold.

## Cache

```bash
cognity src --cache-dir .cache/cognity
```

`--cache-dir` selects the per-function cache directory. The default is
`.cognity_cache`; `--compat complexipy` restores `.complexipy_cache`.

Cache data lives in `<dir>/v/cache/functions` with `.gitignore`,
`CACHEDIR.TAG`, and `README.md` support files. Cache support files use Cognity
text by default, and compatibility mode restores the legacy Complexipy text.

Previous complexity appears in console output as a delta note. All supported
languages use the same function identity rules.

Config `snapshot-create`, `snapshot-ignore`, and `cache-dir` apply from config.
Config `cache-dir` must stay inside the invocation directory; pass paths outside
it on the command line.
