# Quick Start

Cognity analyzes files and directories. It infers the language from the file
extension and scans directories recursively. Place options after the paths.

## Analyze code

```bash
# Analyze a project
cognity src/

# Analyze specific files
cognity file.py file.cpp

# Filter languages
cognity src -l py,js

# Set a threshold
cognity src --max-complexity-allowed 10
```

Functions strictly above the threshold fail the run. The default threshold is
15.

## Example output

```text
$ cognity src --max-complexity-allowed 5
File             Function          cognitive complexity
src/checkout.py  apply_dis... @ 1  16                    (exceeds 5)
```

`--plain` prints one line per function:

```text
$ cognity src --plain --max-complexity-allowed 5
src/checkout.py:1 apply_discount 16
```

## Filter and shape the report

```bash
# Show only functions over the threshold
cognity src --failed

# Show the N highest-complexity functions
cognity src --top 10

# Plain output, or control color
cognity src --plain
cognity src --color no --sort desc

# Exclude paths
cognity src --exclude 'tests/**,vendor/**'

# Apply excludes to explicit file arguments
cognity src/generated/file.py --exclude 'src/generated/**' --force-exclude
```

## Write machine-readable reports

Output formats are `csv`, `json`, `gitlab`, and `sarif`.

```bash
# Write JSON to stdout
cognity . --output-format json --output -

# Write JSON and CSV reports with default names
cognity . --output-format csv,json

# Write one report to a specific path
cognity . --output-format sarif --output reports/cognity.sarif
```

Without `--output`, each format writes a default file in the working
directory: `cognity-results.csv`, `cognity-results.json`,
`cognity-results.gitlab.json`, or `cognity-results.sarif`. An explicit
`--output <path>` writes to that path in both modes. `--compat complexipy`
restores the legacy `complexipy-results.*` names.

## Understand the ordering

JSON, GitLab, and SARIF keep file and stored function order. CSV sorts by
complexity; `asc` keeps stable tie order and `desc` reverses tie order.
`file_name` sorts by path and file name while preserving function order.
Console and plain output sort within each file and keep file order. `--top`
uses descending complexity with stable tie order.

## Refactor suggestions

```bash
# Show refactor plans and select rule groups
cognity src --suggest-refactors --select readability

# Preview safe fixes
cognity src --fix --dry-run

# Explain a rule
cognity --explain C007
```

Rules are available for Python. Rule flags are inert on other languages. See
[Refactoring Rules](refactoring-rules.md).

## Ignores

```bash
# Report inline ignore markers
cognity src --report-ignored

# Analyze suppressed functions too
cognity src --no-ignore
```

See [Inline Ignores](ignores.md).

## Diff, snapshots, and cache

```bash
# Compare against a git reference and fail on new or worse functions
cognity src --diff HEAD~1

# Show the diff without the gate
cognity src --diff-only main

# Compare staged changes
cognity src --staged

# Record a snapshot baseline
cognity src --snapshot-create --max-complexity-allowed 15

# Store per-function history in a custom cache directory
cognity src --cache-dir .cache/cognity
```

See [Diff and Snapshots](diff-and-snapshots.md).

## Compatibility and quiet mode

```bash
# Restore the Complexipy 9.0.0 compatibility profile
cognity src --compat complexipy

# Quiet mode: no output, exit code only
cognity . -mx 10 -q

# Show all options
cognity --help

# Start the language server
cognity lsp
```

## Exit codes

| Code | Meaning |
| -- | -- |
| `0` | Success |
| `1` | A threshold failure or a run error |
| `2` | Invalid CLI arguments |

Run errors include missing paths, invalid config, and source parse failures.

See [Configuration](configuration.md) and
[CLI Options](cli-reference.md) for the full reference.
