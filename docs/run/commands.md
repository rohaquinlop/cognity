# Commands and options

```text
cognity <paths...> [options]
cognity lsp
```

Place options after the paths. Paths are scanned recursively. Run
`cognity --help` for the built-in list and `cognity --version` for the version.

## Core options

| Option | Behavior |
|---|---|
| `[PATHS]...` | Paths to analyze. Unsupported extensions are skipped. |
| `-e, --exclude <list>` | Comma-separated excludes. `-x` is an old alias. |
| `--force-exclude[=bool]` | Applies exclude patterns to explicit file arguments. Missing or unreadable explicit inputs still exit 1. An empty success needs an excluded explicit file. |
| `--max-complexity-allowed <N>` | Functions strictly above this value fail. Old aliases: `--max-complexity`, `-mx`. |
| `-q, --quiet[=bool]` | No output, exit code only. Supports `--quiet=false`. |
| `-i, --ignore-complexity[=bool]` | Ignore the threshold for the exit code. |
| `-f, --failed[=bool]` | Filter console, JSON, and CSV output to failing functions. |
| `-C, --color <auto\|yes\|no>` | ANSI color mode. `--plain` disables color. |
| `--detail <low\|normal>` | Output detail level (default `normal`). Long-only; `-d` means diff. |
| `-s, --sort <asc\|desc\|file_name>` | Sort order. `name` is an old alias for `file_name`. |
| `--output <path\|->` | Report file, directory, or `-` for stdout with one format. |
| `--output-format <csv\|json\|gitlab\|sarif>` | One or more report formats. Comma-separated or repeated. |
| `-t, --top <N>` | Show the N highest scores. Plain output prints them in descending order. |
| `--plain[=bool]` | Print `path:line function complexity` lines. Conflicts with `--quiet` on presence, even with `=false`. |
| `--no-ignore[=bool]` | Score functions that inline markers suppress. |
| `--report-ignored[=bool]` | List inline markers and skipped files. |
| `--check-script[=bool]` | Include module scope and the `<module>` row. |
| `--config <path>` | Load only this config file. |
| `--isolated[=bool]` | Skip config loading. Conflicts with `--config`. |
| `--compat <profile>` | Enable a compatibility profile. Only `complexipy` is accepted. |
| `-h, --help` | Show help and exit. |
| `-V, --version` | Show the version and exit. |

## Refactoring options

| Option | Behavior |
|---|---|
| `--select <list>` | Rule IDs or groups (`complexity`, `readability`), case-insensitive. Python only. |
| `--ignore <list>` | Rule IDs or groups to skip. Case-insensitive. Wins over `--select`. Python only. |
| `--suggest-refactors[=bool]` | Show refactor plans in text and JSON (`refactor_plans`). Python only. |
| `--fix[=bool]` | Apply safe, spliceable plans to functions above the threshold. Rechecks after each pass. Python only. |
| `--dry-run[=bool]` | Print the planned diff without writing. Implies `--suggest-refactors`. Python only. |
| `--explain <RULE>` | Print rule metadata. Unknown IDs exit 1 and list valid IDs. |

Rule flags are inert on languages without a rule provider. See
[Refactoring rules](../refactoring-rules.md).

## Change gate options

| Option | Behavior |
|---|---|
| `-d, --diff <ref>` | Compare the working tree with a Git reference. Fail NEW or REGRESSED functions above the threshold. |
| `--diff-only <ref>` | Show the diff table without the gate. The threshold still decides the exit code. |
| `--staged[=bool]` | Compare the Git index with `HEAD` or the selected reference. |
| `--snapshot-create[=bool]` | Write `cognity-snapshot.json` with functions above the threshold. |
| `--snapshot-ignore[=bool]` | Skip snapshot comparison and rewriting. |
| `--cache-dir <path>` | Per-function cache directory. Default: `.cognity_cache`. |

See [Diff checks](../gate/diff.md), [Snapshots](../gate/snapshots.md), and
[Cache](../gate/cache.md). Detail uses long-only `--detail <low|normal>` so
`-d` can mean diff.

## Language server

`cognity lsp` starts the stdio language server. `cognity-lsp` is the standalone
binary. The first argument `lsp` is reserved; use `cognity -- lsp` to analyze a
path named `lsp`. See [Editor integration](../integrate/editors.md).

## Legacy aliases and short forms

| Option | Behavior |
|---|---|
| `-x, --exclude` | Old alias for `-e, --exclude`. |
| `--max-complexity`, `-mx` | Old aliases for `--max-complexity-allowed`. |
| `-csv, --output-csv`, `-json, --output-json` | Equivalent to `--output-format csv\|json --output -`. |
| `-l, --lang <list>` | Language filter, such as `-l py,js`. |
| `-fw, --max-fn-width <N>` | Truncate console function names. |

Short options accept attached values and clusters: `-t5`, `-Cno`, `-sdesc`,
`-dmain`, `-efoo`, `-lpy`, `-qt5`, `-qif`, `-mx5`, `-fw10`, and `=value`
forms.

## Exit codes

| Code | Meaning |
| -- | -- |
| `0` | Success |
| `1` | A threshold failure or a run error |
| `2` | Invalid CLI arguments |

Run errors include missing paths, invalid config, and source parse failures.
`scripts/check.sh` keeps its own exit code convention. See
[Settings](settings.md) for config discovery and
[Output formats](output.md) for report paths and ordering.
