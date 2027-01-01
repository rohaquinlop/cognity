# Output formats

Cognity prints a console report by default. `--plain` switches to one line
per function, and `--output-format` writes machine-readable reports. All
formats use the same normalized paths, function keys, and scores.

## Console and plain output

The console report prints a `─` rule with `cognity`, then one file path line
followed by indented rows: `name:line`, the score, and `PASSED` or `FAILED`.
Color applies to the status word and the `(ALLOWED)` marker; `--color` and
`NO_COLOR` control it. A function above the threshold that a snapshot or diff
gate allows shows `PASSED (ALLOWED)`. Passing runs print `All functions are
within the allowed complexity.` Failing runs print how many functions exceed
the allowed complexity. Gate runs where no function fails and at least one
function above the threshold is allowed print `No functions fail the active
gate.` A closing rule prints `Analysis completed`. The console report never
uses emoji. On Windows, a console whose code page is not UTF-8 prints `-`
instead of `─` for console and diff report rules, `delta` instead of `Δ` in
delta notes, `->` instead of `→` in diff reports, and `^`/`*` instead of
the refactor plan category icons. `--ignore-complexity`
suppresses the summary line; rows still show their status.

`--plain` prints `path:line function complexity` lines. It suppresses the
console report, disables color, and escapes control and bidirectional
characters. `--plain` conflicts with `--quiet` on presence, even with
`--plain=false`.

`--failed` keeps only functions over the threshold. `--top N` shows the N
highest scores. `--quiet` prints nothing and returns only the exit code.

## Machine formats

| Format | Default file | Notes |
| -- | -- | -- |
| `json` | `cognity-results.json` | Full report and `refactor_plans` when requested. |
| `csv` | `cognity-results.csv` | Sorted by complexity. |
| `sarif` | `cognity-results.sarif` | For GitHub code scanning and SARIF tools. |
| `gitlab` | `cognity-results.gitlab.json` | For GitLab Code Quality. |

`--output-format` accepts comma-separated or repeated values. Without
`--output`, each format writes its default file in the working directory.
`--output <path>` writes to that path. `--output -` writes one selected format
to stdout, so select exactly one format.

`--compat complexipy` restores the legacy `complexipy-results.*` names. An
explicit `--output` path applies in both modes.

Legacy `-json` and `-csv` aliases write JSON or CSV to stdout like
`--output-format json --output -` and `--output-format csv --output -`.

## Ordering

- JSON, GitLab, and SARIF keep file and stored function order.
- CSV sorts by complexity. `asc` keeps stable ties and `desc` reverses them.
- `file_name` sorts by path and file name while keeping function order.
- Console and plain output sort within each file and keep file order.
- `--top` selects the N highest scores with stable ties; console output keeps
  those rows grouped by file, and plain output prints them in descending order.

## Paths

Report paths are relative to the invocation directory when files are inside
it. This includes `cognity .` and absolute directory arguments inside the
invocation directory. Directory arguments outside the invocation directory
keep their input form: a relative path keeps `..` parts, and an absolute path
stays absolute.

The normalized path appears in rows and fingerprints. JSON, CSV, plain, ignored
and stale reports, SARIF URIs, and SARIF/GitLab fingerprints all use the same
values. Console output escapes control and bidirectional characters.

## SARIF and GitLab metadata

Default Cognity values:

- GitLab `check_name`: `cognity/cognitive-complexity`.
- SARIF driver name: `cognity`.
- SARIF driver version: the project version (currently `0.1.0`).
- SARIF information URI: `https://github.com/rohaquinlop/cognity`.
- SARIF rule ID: `CC001`.
- SARIF rule help URI: `https://github.com/rohaquinlop/cognity/blob/main/README.md`.
- SARIF fingerprint key: `cognityFindingHash/v1`.

With `--compat complexipy`, GitLab uses `complexipy/cognitive-complexity`, and
SARIF uses driver `complexipy` version `9.0.0`, information URI
`https://complexipy.com/`, rule help URI
`https://complexipy.com/understanding-scores/`, and fingerprint key
`complexipyFindingHash/v1`. See [Complexipy parity](../integrate/complexipy.md).

Diff runs add `baselineState` to SARIF results. When a diff decides the exit
code, SARIF levels and GitLab severities mark failing and allowed findings.
See [Diff checks](../gate/diff.md).

## Ignored report and snapshots

With JSON output selected, `--report-ignored` writes `cognity-ignored.json`
(`complexipy-ignored.json` with `--compat complexipy`). Snapshots use
`cognity-snapshot.json` (`complexipy-snapshot.json` in compatibility mode).

For report examples in a pipeline, see [CI](../integrate/ci.md).
