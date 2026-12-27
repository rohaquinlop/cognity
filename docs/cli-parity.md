# CLI parity with Complexipy 9.0.0

This table tracks the Complexipy 9.0.0 CLI options against Cognity. The status
values are **port** (same name and behavior), **adapt** (name or parsing is
ported; behavior differs or is owned by another issue), and **skip** (not
ported). Deferred behavior names its owning issue.

## Complexipy 9.0.0 options

| Complexipy option | Status | Notes |
|---|---|---|
| `[PATHS]...` | port | Paths are scanned recursively; unsupported extensions are skipped. |
| `-e, --exclude <EXCLUDE>` | port | Repeatable comma-separated list. Cognity keeps `-x` as an old alias. |
| `--select <SELECT>` | port | Selects rule IDs or groups (`complexity`, `readability`), case-insensitively. Python rules only; inert on non-Python languages. |
| `--ignore <IGNORE>` | port | Ignores rule IDs or groups (`complexity`, `readability`), case-insensitively, and wins over `--select`. Python rules only; inert on non-Python languages. |
| `--max-complexity-allowed <N>` | port | Cognity keeps `--max-complexity` and `-mx` as old aliases. |
| `--snapshot-create[=bool]` | port | Writes `complexipy-snapshot.json` with functions above the threshold. Preserves entries for files outside the run, drops deleted files on rewrite, and keys duplicate names as `name#2`, `name#3`. |
| `--snapshot-ignore[=bool]` | port | Skips snapshot comparison and rewriting, falling back to the absolute threshold. |
| `-q, --quiet[=bool]` | port | Supports `--quiet=false` and short boolean forms. |
| `-i, --ignore-complexity[=bool]` | port | Supports equals-form boolean overrides. |
| `-f, --failed[=bool]` | port | Filters console, JSON, and CSV output to functions over the threshold. |
| `-C, --color <auto|yes|no>` | port | Controls ANSI output; `--plain` disables color. |
| `-s, --sort <asc|desc|file_name>` | adapt | Cognity accepts the old `name` alias for `file_name` and defaults to `asc`. JSON, GitLab, and SARIF keep stored order. CSV sorts by complexity; `asc` keeps stable tie order and `desc` reverses tie order. `file_name` sorts by path and file name. Console and plain sort within each file and keep file order. `--top` sorts descending with stable tie order. |
| `--output <OUTPUT>` | port | File, directory, or `-` for stdout with one format. |
| `--cache-dir <CACHE_DIR>` | port | Stores per-function cache data in `<dir>/v/cache/functions` with `.gitignore`, `CACHEDIR.TAG`, and `README.md`. Defaults to `.complexipy_cache`; config `cache-dir` must stay inside the invocation directory. |
| `--output-format <csv|json|gitlab|sarif>` | port | Comma-separated and repeatable. Writes default `complexipy-results.*` files when `--output` is absent. |
| `-d, --diff <DIFF>` | port | Short `-d` means diff; Cognity detail is long-only `--detail`. Compares the working tree with a git reference and fails NEW or REGRESSED functions above the threshold. Unchanged bodies that move or rename pass. Nested repositories compare at the gitlink commit the outer repository pins; unpinned nested repositories and missing pinned commits warn and report as NEW. Outside git or with a missing reference, functions report as NEW with a warning. Applies to every supported language with the same function keys. |
| `--diff-only <DIFF>` | port | Shows the diff table without the diff gate; the normal threshold still decides the exit code. When both `--diff` and `--diff-only` are set, Cognity warns and uses `--diff-only`. |
| `--staged[=bool]` | port | Compares the git index against `HEAD` or the selected reference. Outside a git repository it warns and the staged diff does not decide the exit code. |
| `-t, --top <TOP>` | port | Positive count; forces descending display order and truncates console output. |
| `--plain[=bool]` | port | Prints `path:line function complexity` lines and suppresses banners/table output. Conflicts with `--quiet` on presence, even with `=false`. Escapes control and bidirectional characters. |
| `--suggest-refactors[=bool]` | port | Shows refactor plans in text and JSON (`refactor_plans`). Python rules only; inert on non-Python languages. |
| `--fix[=bool]` | port | Applies only safe, spliceable suggestions to functions above the threshold, rechecks the threshold each pass, and validates the parse. Preserves the declared encoding and source syntax. Python rules only; inert on non-Python languages. |
| `--dry-run[=bool]` | port | Prints the planned diff without writing files and implies `--suggest-refactors`. Python rules only; inert on non-Python languages. |
| `--check-script[=bool]` | port | Landed in #40; includes module scope and the `<module>` row. |
| `--no-ignore[=bool]` | port | Includes functions suppressed by inline markers from #41. |
| `--report-ignored[=bool]` | port | Lists suppressed locations from the shared builder ignore scanner, skipped files, and writes `complexipy-ignored.json` when JSON output is selected. Quiet mode still writes the JSON file and prints the saved-path notice. |
| `--force-exclude[=bool]` | port | Applies `--exclude` patterns to explicit file arguments using discovery from #46. Missing or unreadable explicit inputs still fail with exit 1. Empty success is allowed only when an explicit file was actually excluded. |
| `--isolated[=bool]` | port | Skips config loading; conflicts with `--config`. |
| `--config <PATH>` | port | Loads only the named config file using #48 validation. |
| `--explain <RULE>` | port | Prints rule metadata. Unknown IDs exit 1 and list valid rule IDs. |
| `lsp` | adapt | Starts the stdio language server. Cognity also ships a `cognity-lsp` binary. All supported languages use one threshold diagnostics model; `[lsp]` diagnostics settings match Complexipy where practical. Inlay hints and hover are deferred. Use `cognity -- lsp` to analyze a path named `lsp`. |
| `-h, --help` | port | Lists implemented and reserved options. |
| `-V, --version` | port | Cognity keeps long `--version` and adds `-V`. |

## Refactoring rules and plan model

Refactoring rules use the language-neutral rule and plan model in
`include/refactor_rules.h`. Language providers register with the rule registry;
no Python syntax belongs in shared rule types. Python is the only registered
provider now and implements rules compatible with Complexipy 9.0.0. Rule flags
are inert on languages without a provider. Inline bracketed markers such as
`# complexipy: ignore[C007]` suppress specific rule IDs only.

## Cognity extensions kept

| Option | Status | Notes |
|---|---|---|
| `--detail <low|normal>` | adapt | Old `-d` short form is removed because Complexipy uses `-d` for diff. |
| `-x, --exclude` | adapt | Old alias for Complexipy's `-e, --exclude`. |
| `--max-complexity`, `-mx` | adapt | Old aliases for `--max-complexity-allowed`. |
| `-csv, --output-csv`, `-json, --output-json` | adapt | Legacy aliases equivalent to `--output-format csv|json --output -`; they suppress console output and use the same ordering, path, and report-ignored behavior. |
| `-l, --lang <list>` | adapt | Language filter; Complexipy 9.0.0 has no language filter flag. |
| `-fw, --max-fn-width <N>` | adapt | Truncates table function names. |
| `cognity.toml` | adapt | Lowest-precedence config fallback after the Complexipy config chain from #48. |

## Attached short values and clusters

Short options accept clap-style attached values and clusters, including
`-t5`, `-Cno`, `-sdesc`, `-dmain`, `-efoo`, `-lpy`, `-qt5`, and `-qif`.
Legacy `-mx`, `-fw`, `-csv`, and `-json` aliases keep working, including
`-mx5`, `-fw10`, and equals forms. `--plain` and `--quiet` conflict on
presence, as do `--isolated` and `--config`.

## Paths and exit codes

Report paths are relative to the invocation directory when files are inside
it, including `cognity .` and absolute directory arguments. Directory
arguments outside the invocation directory keep their input path form: a
relative path keeps `..` components, and an absolute path stays absolute.
Complexipy canonicalizes these to absolute paths; Cognity does not. The
normalized path is applied before rows and fingerprints, so JSON, CSV, plain,
ignored/stale output, SARIF URIs, and SARIF/GitLab fingerprints match
Complexipy. Console output escapes control and bidirectional characters.

Exit codes match Complexipy 9.0.0: `0` success, `1` threshold failure or run
error, and `2` CLI usage or parse error. `scripts/check.sh` keeps its own exit
codes. Config keys `select` and `ignore` configure rule selection for the
Python rule provider. `--suggest-refactors`, `--fix`, `--dry-run`, and
`--explain` are CLI-only; config keys with those names are ignored. The #53
keys (`snapshot-create`, `snapshot-ignore`, `cache-dir`, and `[diff]`) apply;
config values that change the gate print a warning unless a CLI flag or
`--isolated` pins the run.

## Diff, snapshot, and cache

`--diff` and `--staged` use the function keys `name`, `name#2`, `name#3` in
source order for duplicate names, including property getters and setters.
`--failed` lists only functions the active gate fails, and console rows mark
functions above the threshold that pass a gate as `ALLOWED`. `--plain` and
`--quiet` keep their #39 behavior. Diff runs add `baselineState` to SARIF
results; when the diff decides the exit code, SARIF levels and GitLab
severities mark failing and allowed findings. JSON and CSV keep the #47
schema. `--diff` and `--diff-only` compare every supported language; ignore
marker stripping in diff comparisons uses `#`, `//`, and `/* */` comment
syntax. Git warnings for unresolved files, nested repository pins, and
missing references go to stderr. Nested repository detection uses the outer
resolved commit, not the current index: untracked or index-removed nested
repositories use the outer gitlink pin or warn as unpinned. Only `[diff] branch`
and `[diff] staged` apply from config; top-level `staged` and `diff_only` keys
are ignored.

## Language server

`cognity lsp` and `cognity-lsp` serve all supported languages with the same
analyzer and threshold as the CLI. The server implements `initialize`,
`initialized`, `textDocument/didOpen`, `textDocument/didChange`,
`textDocument/didClose`, `textDocument/publishDiagnostics`, `shutdown`, and
`exit`. It uses full document sync. The `workspace/didChangeConfiguration`
notification reloads `[lsp]` settings and reanalyzes open files. Diagnostics
carry severity, range, code `cognitive-complexity`, source `cognity`, and the
message `cognitive complexity N exceeds the allowed M`. Functions equal to the
threshold pass. `[lsp]` supports `diagnostics`, `diagnostic-range` (`name` or
`function`), and `workspace-diagnostics`. The server accepts `inlay-hints`,
`per-line-hints`, and `hover` for Complexipy compatibility and defers those
features. Defaults are the same for Python, JavaScript, TypeScript, C, and
C++: threshold `15`, diagnostics on, range `name`, workspace diagnostics off.
See [docs/editors.md](editors.md).

## Stale ignore reporting

Cognity reports ignore markers whose function is at or below the allowed
complexity threshold. Ignored and stale reports use the same builder ignore
scanner as scoring, including declaration, export, decorator, and template
shapes. The console report runs whenever console output is enabled, escapes
control and bidirectional characters, and is suppressed by `--quiet` and by
`--output-format <fmt> --output -` stdout mode.
