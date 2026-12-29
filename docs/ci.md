# CI Integration

Cognity exits with a non-zero code when a function exceeds the allowed
threshold, or when a diff gate fails. The exit code, the diff options, and the
machine-readable output formats make it a fit for any CI system.

## Exit codes

| Code | Meaning |
| -- | -- |
| `0` | Success |
| `1` | A threshold failure or a run error |
| `2` | Invalid CLI arguments |

Run errors include missing paths, invalid config, and source parse failures.

`--quiet` returns only the exit code, so it is safe in jobs that do not show
the report.

## Output formats

`--output-format` accepts one or more comma-separated values:

| Format | Default file | Use |
| -- | -- | -- |
| `json` | `cognity-results.json` | Machine processing and reports |
| `csv` | `cognity-results.csv` | Spreadsheets and dashboards |
| `sarif` | `cognity-results.sarif` | GitHub code scanning and SARIF tooling |
| `gitlab` | `cognity-results.gitlab.json` | GitLab Code Quality reports |

Pass `--output <path>` to choose a path, or `--output -` to write one selected
format to stdout. `--compat complexipy` restores the `complexipy-results.*`
file names.

## GitHub Actions

```yaml
name: Complexity

on: [pull_request]

permissions:
  contents: read
  security-events: write

jobs:
  cognity:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
        with:
          fetch-depth: 0

      - uses: actions/setup-python@v5
        with:
          python-version: "3.13"

      - name: Install cognity
        run: pip install cognity

      - name: Check complex functions
        run: cognity . --max-complexity-allowed 15

      - name: Gate regressions
        run: cognity . --diff origin/${{ github.base_ref }}

      - name: Write SARIF report
        if: always()
        run: cognity . --output-format sarif --output cognity.sarif

      - name: Upload SARIF report
        if: always()
        uses: github/codeql-action/upload-sarif@v3
        with:
          sarif_file: cognity.sarif
```

`fetch-depth: 0` makes the base branch available for `--diff`. Code scanning
upload requires code scanning to be enabled for the repository. The SARIF
report uses driver name `cognity`, rule ID `CC001`, and fingerprint key
`cognityFindingHash/v1`.

## GitLab Code Quality

```yaml
cognity:
  image: python:3.13-slim
  script:
    - pip install cognity
    - cognity . --output-format gitlab
  artifacts:
    reports:
      codequality: cognity-results.gitlab.json
    when: always
```

The GitLab `check_name` is `cognity/cognitive-complexity`. With
`--compat complexipy` it is `complexipy/cognitive-complexity`.

## Pre-commit hook

```yaml
repos:
  - repo: local
    hooks:
      - id: cognity
        name: cognity
        entry: cognity
        language: system
        args: [".", "--staged"]
        pass_filenames: false
```

`--staged` compares the git index against `HEAD`, so the hook checks the
changes in the commit. Install `cognity` on the developer machine first.

## Gate only new code

To adopt Cognity in an existing codebase, record a snapshot baseline and then
fail only on new or worse functions:

```bash
# One-time baseline
cognity . --snapshot-create --max-complexity-allowed 15

# Later runs gate against the snapshot
cognity . --max-complexity-allowed 15
```

Use `--diff main` or `--staged` to gate only functions a change touches. See
[Diff and Snapshots](diff-and-snapshots.md) for the full gate behavior and
[CLI Options](cli-reference.md) for every flag.
