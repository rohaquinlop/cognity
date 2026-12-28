# Cognity CLI Reference

Cognity analyzes files and directories for cognitive complexity across Python,
JavaScript, TypeScript/TSX, C, and C++. This reference lists CLI options,
configuration behavior, and output rules. The compatibility contract with
Complexipy 9.0.0 is documented at the end of this file.

## Core Options

| Option | Behavior |
|---|---|
| `[PATHS]...` | Paths are scanned recursively; unsupported extensions are skipped. |
| `-e, --exclude <EXCLUDE>` | Repeatable comma-separated list. Cognity keeps `-x` as an old alias. |
| `--force-exclude[=bool]` | Applies `--exclude` patterns to explicit file arguments. Missing or unreadable explicit inputs still fail with exit 1. Empty success is allowed only when an explicit file was actually excluded. |
| `--max-complexity-allowed <N>` | Functions strictly above this value fail. Cognity keeps `--max-complexity` and `-mx` as old aliases. |
| `-q, --quiet[=bool]` | Supports `--quiet=false` and short boolean forms. |
| `-i, --ignore-complexity[=bool]` | Supports equals-form boolean overrides. |
| `-f, --failed[=bool]` | Filters console, JSON, and CSV output to functions over the threshold. |
| `-C, --color <auto\|yes\|no>` | Controls ANSI output; `--plain` disables color. |
| `-s, --sort <asc\|desc\|file_name>` | Cognity accepts the old `name` alias for `file_name` and defaults to `asc`. JSON, GitLab, and SARIF keep stored order. CSV sorts by complexity; `asc` keeps stable tie order and `desc` reverses tie order. `file_name` sorts by path and file name. Console and plain sort within each file and keep file order. `--top` sorts descending with stable tie order. |
| `--output <OUTPUT>` | File, directory, or `-` for stdout with one format. |
| `--output-format <csv\|json\|gitlab\|sarif>` | Comma-separated and repeatable. Writes default `complexipy-results.*` files when `--output` is absent. |
| `-t, --top <TOP>` | Positive count; forces descending display order and truncates console output. |
| `--plain[=bool]` | Prints `path:line function complexity` lines and suppresses banners/table output. Conflicts with `--quiet` on presence, even with `=false`. Escapes control and bidirectional characters. |
| `--no-ignore[=bool]` | Includes functions suppressed by inline markers. |
| `--report-ignored[=bool]` | Lists suppressed locations from the shared builder ignore scanner and skipped files. Writes `complexipy-ignored.json` when JSON output is selected. Quiet mode still writes the JSON file and prints the saved-path notice. |
| `--check-script[=bool]` | Includes module scope and the `<module>` row. |
| `--config <PATH>` | Loads only the named config file with config validation. |
| `--isolated[=bool]` | Skips config loading; conflicts with `--config`. |
| `-h, --help` | Lists implemented and reserved options. |
| `-V, --version` | Prints the version. Long `--version` and short `-V` both work. |

## Refactoring and Rule Options

| Option | Behavior |
|---|---|
| `--select <SELECT>` | Selects rule IDs or groups (`complexity`, `readability`), case-insensitively. Python rules only; inert on non-Python languages. |
| `--ignore <IGNORE>` | Ignores rule IDs or groups (`complexity`, `readability`), case-insensitively, and wins over `--select`. Python rules only; inert on non-Python languages. |
| `--suggest-refactors[=bool]` | Shows refactor plans in text and JSON (`refactor_plans`). Python rules only; inert on non-Python languages. |
| `--fix[=bool]` | Applies only safe, spliceable suggestions to functions above the threshold, rechecks the threshold each pass, and validates the parse. Preserves the declared encoding and source syntax. Python rules only; inert on non-Python languages. |
| `--dry-run[=bool]` | Prints the planned diff without writing files and implies `--suggest-refactors`. Python rules only; inert on non-Python languages. |
| `--explain <RULE>` | Prints rule metadata. Unknown IDs exit 1 and list valid rule IDs. |

## Diff, Snapshot, and Cache Options

| Option | Behavior |
|---|---|
| `-d, --diff <DIFF>` | Short `-d` means diff; Cognity detail is long-only `--detail`. Compares the working tree with a git reference and fails NEW or REGRESSED functions above the threshold. Unchanged bodies that move or rename pass. Nested repositories compare at the gitlink commit the outer repository pins; unpinned nested repositories and missing pinned commits warn and report as NEW. Outside git or with a missing reference, functions report as NEW with a warning. Applies to every supported language with the same function keys. |
| `--diff-only <DIFF>` | Shows the diff table without the diff gate; the normal threshold still decides the exit code. When both `--diff` and `--diff-only` are set, Cognity warns and uses `--diff-only`. |
| `--staged[=bool]` | Compares the git index against `HEAD` or the selected reference. Outside a git repository it warns and the staged diff does not decide the exit code. |
| `--snapshot-create[=bool]` | Writes `complexipy-snapshot.json` with functions above the threshold. Preserves entries for files outside the run, drops deleted files on rewrite, and keys duplicate names as `name#2`, `name#3`. |
| `--snapshot-ignore[=bool]` | Skips snapshot comparison and rewriting, falling back to the absolute threshold. |
| `--cache-dir <CACHE_DIR>` | Stores per-function cache data in `<dir>/v/cache/functions` with `.gitignore`, `CACHEDIR.TAG`, and `README.md`. Defaults to `.complexipy_cache`; config `cache-dir` must stay inside the invocation directory. |

## Language Server Option

| Option | Behavior |
|---|---|
| `lsp` | Starts the stdio language server. Cognity also ships a `cognity-lsp` binary. All supported languages use one threshold diagnostics model. Inlay hints and hover are deferred. Use `cognity -- lsp` to analyze a path named `lsp`. See [docs/editors.md](editors.md). |

## Cognity Extensions and Aliases

Cognity keeps these options and aliases in addition to the compatibility
option set:

| Option | Behavior |
|---|---|
| `--detail <low\|normal>` | Old `-d` short form is removed because `-d` means diff. |
| `-x, --exclude` | Old alias for `-e, --exclude`. |
| `--max-complexity`, `-mx` | Old aliases for `--max-complexity-allowed`. |
| `-csv, --output-csv`, `-json, --output-json` | Legacy aliases equivalent to `--output-format csv\|json --output -`; they suppress console output and use the same ordering, path, and report-ignored behavior. |
| `-l, --lang <list>` | Language filter, such as `-l py,js`. |
| `-fw, --max-fn-width <N>` | Truncates table function names. |
| `cognity.toml` | Lowest-precedence config fallback after the compatibility config names. It accepts the same keys and also snake_case names such as `max_complexity`. |

## Refactoring Rules and Plan Model

Refactoring rules use the language-neutral rule and plan model in
`include/refactor_rules.h`. Language providers register with the rule
registry; no Python syntax belongs in shared rule types. Python is the only
registered provider now and implements rules compatible with Complexipy 9.0.0.
Rule flags are inert on languages without a provider. Inline bracketed markers
such as `# complexipy: ignore[C007]` and `# cognity: ignore[C007]` suppress
specific rule IDs only. See [docs/refactoring-rules.md](refactoring-rules.md)
for the rule reference.

## Attached Short Values and Clusters

Short options accept clap-style attached values and clusters, including `-t5`,
`-Cno`, `-sdesc`, `-dmain`, `-efoo`, `-lpy`, `-qt5`, and `-qif`. Legacy `-mx`,
`-fw`, `-csv`, and `-json` aliases keep working, including `-mx5`, `-fw10`, and
equals forms. `--plain` and `--quiet` conflict on presence, as do `--isolated`
and `--config`.

## Paths and Exit Codes

Report paths are relative to the invocation directory when files are inside it,
including `cognity .` and absolute directory arguments. Directory arguments
outside the invocation directory keep their input path form: a relative path
keeps `..` components, and an absolute path stays absolute. The normalized
path is applied before rows and fingerprints, so JSON, CSV, plain,
ignored/stale output, SARIF URIs, and SARIF/GitLab fingerprints keep the same
values as the compatibility reports. Console output escapes control and
bidirectional characters.

Exit codes are `0` for success, `1` for threshold failure or run error, and
`2` for CLI usage or parse error. `scripts/check.sh` keeps its own exit codes.
Config keys `select` and `ignore` configure rule selection for the Python rule
provider. `--suggest-refactors`, `--fix`, `--dry-run`, and `--explain` are
CLI-only; config keys with those names are ignored. The `snapshot-create`,
`snapshot-ignore`, `cache-dir`, and `[diff]` config keys apply; config values
that change the gate print a warning unless a CLI flag or `--isolated` pins the
run.

## Diff, Snapshot, and Cache Behavior

`--diff` and `--staged` use the function keys `name`, `name#2`, and `name#3` in
source order for duplicate names, including property getters and setters.
`--failed` lists only functions the active gate fails, and console rows mark
functions above the threshold that pass a gate as `ALLOWED`. `--plain` and
`--quiet` keep their current behavior. Diff runs add `baselineState` to SARIF
results; when the diff decides the exit code, SARIF levels and GitLab
severities mark failing and allowed findings. JSON and CSV keep their current
schema. `--diff` and `--diff-only` compare every supported language; ignore
marker stripping in diff comparisons uses `#`, `//`, and `/* */` comment
syntax. Git warnings for unresolved files, nested repository pins, and missing
references go to stderr. Nested repository detection uses the outer resolved
commit, not the current index: untracked or index-removed nested repositories
use the outer gitlink pin or warn as unpinned. Only `[diff] branch` and
`[diff] staged` apply from config; top-level `staged` and `diff_only` keys are
ignored.

## Language Server Behavior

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
`per-line-hints`, and `hover` as compatibility settings and defers those
features. Defaults are the same for Python, JavaScript, TypeScript, C, and
C++: threshold `15`, diagnostics on, range `name`, workspace diagnostics off.
See [docs/editors.md](editors.md).

## Stale Ignore Reporting

Cognity reports ignore markers whose function is at or below the allowed
complexity threshold. Ignored and stale reports use the same builder ignore
scanner as scoring, including declaration, export, decorator, and template
shapes. The console report runs whenever console output is enabled, escapes
control and bidirectional characters, and is suppressed by `--quiet` and by
`--output-format <fmt> --output -` stdout mode.

## Compatibility with Complexipy 9.0.0

Cognity is an independent multi-language tool. It keeps an explicit, stable
compatibility contract with Complexipy 9.0.0. Compatibility values are
intentional and stable. They preserve existing configuration files, markers,
CI jobs, and report consumers; they do not make Cognity the same product as
Complexipy.

### Compatibility Contract Values

Do not rename these values:

- Config names: `complexipy.toml`, `.complexipy.toml`, and `pyproject.toml`
  under `[tool.complexipy]`.
- Snapshot file: `complexipy-snapshot.json`.
- Cache directory default: `.complexipy_cache`.
- Ignored report file: `complexipy-ignored.json`.
- Default report files: `complexipy-results.*`.
- Ignore markers: `complexipy: ignore` and `noqa: complexipy`. The canonical
  Cognity marker is `cognity: ignore`.
- GitLab `check_name`: `complexipy/cognitive-complexity`.
- SARIF driver name `complexipy`, driver version `9.0.0`, information URI
  `https://complexipy.com/`, rule ID `CC001`, rule help URI
  `https://complexipy.com/understanding-scores/`, and fingerprint key
  `complexipyFindingHash/v1`.
- Python refactoring rule IDs and metadata compatibility with Complexipy
  9.0.0. See [docs/refactoring-rules.md](refactoring-rules.md).
- CLI exit codes: `0` success, `1` threshold failure or run error, and `2`
  CLI usage or parse error.

### Intentional Differences

Cognity keeps the compatibility values and option names, but some behavior
differs on purpose:

- Directory arguments outside the invocation directory keep their input path
  form. Complexipy canonicalizes these to absolute paths; Cognity does not.
- Short `-d` means diff. Detail uses long-only `--detail`.
- Default sort order is `asc`.
- `--plain` conflicts with `--quiet` on presence, even with `=false`.
- `cognity lsp` and the `cognity-lsp` binary use one threshold diagnostics
  model for every supported language.
- `cognity.toml` is the lowest-precedence config fallback after the
  compatibility config names.
