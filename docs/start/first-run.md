# First analysis

Cognity takes paths as arguments. It scans directories recursively, picks the
language from the file extension, and reports one row per function. Put options
after the paths.

## Analyze a folder

```bash
cognity src
```

A function fails when its score is strictly above the threshold. The default
threshold is 15.

```text
$ cognity src --plain --max-complexity-allowed 2
src/order.py:1 validate_order 3
```

The plain line shows the file, the line, the function name, and its score.
By default, the console report groups rows by file and marks each function
`PASSED` or `FAILED`:

```text
$ cognity src --max-complexity-allowed 2
─────────────────────────────────── cognity ───────────────────────────────────
src/order.py
    validate_order:1  3  FAILED

1 function exceeds the allowed complexity of 2.
───────────────────────────── Analysis completed ──────────────────────────────
```

## Pick the scope

```bash
# Specific files
cognity app.py lib/helpers.py

# One or more languages
cognity src -l py,js

# A custom threshold
cognity src --max-complexity-allowed 10

# Exclude paths
cognity src --exclude 'tests/**,vendor/**'

# Apply excludes to explicit file arguments
cognity src/generated/file.py --exclude 'src/generated/**' --force-exclude
```

## Shape the report

```bash
# Only functions over the threshold
cognity src --failed

# The 10 highest scores
cognity src --top 10

# Plain lines or no color
cognity src --plain
cognity src --color no --sort desc
```

Console and plain output sort within each file and keep file order. `--top`
selects the N highest scores with stable ties; console output keeps those rows
grouped by file, and plain output prints them in descending order. See
[Output formats](../run/output.md) for the machine report formats and full
ordering rules.

## Silence noise

Use an inline marker to suppress a function. Use `--no-ignore` to score it
anyway, or `--report-ignored` to list every marker. See
[Inline markers](../run/markers.md).

## Exit codes

| Code | Meaning |
| -- | -- |
| `0` | Success |
| `1` | A threshold failure or a run error |
| `2` | Invalid CLI arguments |

Run errors include missing paths, invalid config, and source parse failures.
`--quiet` keeps the exit code and drops the output.

## Next steps

- Write machine reports for CI with [output formats](../run/output.md).
- Compare against a Git reference with [diff checks](../gate/diff.md).
- Change defaults in [settings](../run/settings.md).
- List [supported languages](languages.md).
