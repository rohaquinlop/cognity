# CI

Cognity exits non-zero when a function exceeds the allowed threshold or when a
diff gate fails. Combine the exit code with the machine report formats to use
it in any CI system.

## Exit codes

| Code | Meaning |
| -- | -- |
| `0` | Success |
| `1` | A threshold failure or a run error |
| `2` | Invalid CLI arguments |

Run errors include missing paths, invalid config, and source parse failures.
`--quiet` returns only the exit code for jobs that do not show the report.

## Report formats

Use `--output-format` with one or more of `json`, `csv`, `sarif`, and `gitlab`.
Without `--output`, reports use default names in the working directory. Pass
`--output <path>` to choose a path, or `--output -` to write one format to
stdout. See [Output formats](../run/output.md) for file names and ordering.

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

`fetch-depth: 0` makes the base branch available to `--diff`. Code scanning
upload needs code scanning enabled for the repository. The SARIF report uses
driver `cognity`, rule `CC001`, and fingerprint key `cognityFindingHash/v1`.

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

`--staged` compares the Git index with `HEAD`. Install `cognity` on each
developer machine first.

## Adopt an existing codebase

Record a baseline, then fail only on new or worse functions:

```bash
# One-time baseline
cognity . --snapshot-create --max-complexity-allowed 15

# Later runs
cognity . --max-complexity-allowed 15
```

Use `--diff main` or `--staged` to gate only functions a change touches. See
[Snapshots](../gate/snapshots.md) and [Diff checks](../gate/diff.md).
