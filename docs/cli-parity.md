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
| `--select <SELECT>` | adapt | Parsed into `CLI_ARGUMENTS.select`. Rule behavior is deferred to #52; rejected on Python until #52, inert on non-Python languages. |
| `--ignore <IGNORE>` | adapt | Parsed into `CLI_ARGUMENTS.ignore`. Rule behavior is deferred to #52; rejected on Python until #52, inert on non-Python languages. |
| `--max-complexity-allowed <N>` | port | Cognity keeps `--max-complexity` and `-mx` as old aliases. |
| `--snapshot-create[=bool]` | adapt | Parsed and rejected until #53 lands snapshot workflows. |
| `--snapshot-ignore[=bool]` | adapt | Parsed and rejected until #53 lands snapshot workflows. |
| `-q, --quiet[=bool]` | port | Supports `--quiet=false` and short boolean forms. |
| `-i, --ignore-complexity[=bool]` | port | Supports equals-form boolean overrides. |
| `-f, --failed[=bool]` | port | Filters console, JSON, and CSV output to functions over the threshold. |
| `-C, --color <auto|yes|no>` | port | Controls ANSI output; `--plain` disables color. |
| `-s, --sort <asc|desc|file_name>` | adapt | Cognity accepts the old `name` alias for `file_name` and defaults to `asc`. JSON, GitLab, and SARIF keep stored order. CSV sorts by complexity; `asc` keeps stable tie order and `desc` reverses tie order. `file_name` sorts by path and file name. Console and plain sort within each file and keep file order. `--top` sorts descending with stable tie order. |
| `--output <OUTPUT>` | port | File, directory, or `-` for stdout with one format. |
| `--cache-dir <CACHE_DIR>` | adapt | Parsed and rejected until #53 lands cache workflows. |
| `--output-format <csv|json|gitlab|sarif>` | port | Comma-separated and repeatable. Writes default `complexipy-results.*` files when `--output` is absent. |
| `-d, --diff <DIFF>` | adapt | Short `-d` now means diff. Parsed and rejected until #53. Cognity detail is long-only `--detail`. |
| `--diff-only <DIFF>` | adapt | Parsed and rejected until #53. |
| `--staged[=bool]` | adapt | Parsed and rejected until #53. |
| `-t, --top <TOP>` | port | Positive count; forces descending display order and truncates console output. |
| `--plain[=bool]` | port | Prints `path:line function complexity` lines and suppresses banners/table output. Conflicts with `--quiet` on presence, even with `=false`. Escapes control and bidirectional characters. |
| `--suggest-refactors[=bool]` | adapt | Parsed; behavior is deferred to #52. Rejected on Python until #52, inert on non-Python languages. |
| `--fix[=bool]` | adapt | Parsed; behavior is deferred to #52. Rejected on Python until #52, inert on non-Python languages. |
| `--dry-run[=bool]` | adapt | Parsed; behavior is deferred to #52. Rejected on Python until #52, inert on non-Python languages. |
| `--check-script[=bool]` | port | Landed in #40; includes module scope and the `<module>` row. |
| `--no-ignore[=bool]` | port | Includes functions suppressed by inline markers from #41. |
| `--report-ignored[=bool]` | port | Lists suppressed locations from the shared builder ignore scanner, skipped files, and writes `complexipy-ignored.json` when JSON output is selected. Quiet mode still writes the JSON file and prints the saved-path notice. |
| `--force-exclude[=bool]` | port | Applies `--exclude` patterns to explicit file arguments using discovery from #46. Missing or unreadable explicit inputs still fail with exit 1. Empty success is allowed only when an explicit file was actually excluded. |
| `--isolated[=bool]` | port | Skips config loading; conflicts with `--config`. |
| `--config <PATH>` | port | Loads only the named config file using #48 validation. |
| `--explain <RULE>` | adapt | Parsed and rejected until #52 lands the rule registry. |
| `-h, --help` | port | Lists implemented and reserved options. |
| `-V, --version` | port | Cognity keeps long `--version` and adds `-V`. |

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
codes. Config keys owned by #52 and #53 are validated and warn that they are
ignored until those features land.

## Stale ignore reporting

Cognity reports ignore markers whose function is at or below the allowed
complexity threshold. Ignored and stale reports use the same builder ignore
scanner as scoring, including declaration, export, decorator, and template
shapes. The console report runs whenever console output is enabled, escapes
control and bidirectional characters, and is suppressed by `--quiet` and by
`--output-format <fmt> --output -` stdout mode.
