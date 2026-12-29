# Inline Ignores

Inline markers suppress a function from the complexity report. `cognity:
ignore` is the canonical marker. The markers `complexipy: ignore` and
`noqa: complexipy` are compatibility aliases and stay accepted in both modes.

Comment syntax follows each language: `#` for Python, `//` and `/* */` for
JavaScript, TypeScript, C, and C++.

```python
# cognity: ignore
def legacy_report(data):
    ...
```

## Suppress specific rules

Bracketed markers suppress specific rule IDs only:

```python
# cognity: ignore[C007]
def collapsible(data):
    ...
```

The compatibility form `# complexipy: ignore[C007]` works the same way. See
[Refactoring Rules](refactoring-rules.md) for the rule IDs.

## Analyze ignored functions

```bash
# Analyze suppressed functions
cognity src --no-ignore

# List marker locations
cognity src --report-ignored
```

`--no-ignore` analyzes suppressed functions. `--report-ignored` lists marker
locations from the shared builder ignore scanner and any skipped files.

## Ignored report

The ignored report uses `cognity-ignored.json` when JSON output is selected.
`--compat complexipy` restores `complexipy-ignored.json`.

`--report-ignored` with JSON output still writes the file and prints the
saved-path notice in quiet mode.

## Stale markers

Cognity reports ignore comments that are no longer necessary because their
function is at or below the allowed complexity. Ignored and stale reports use
the same builder ignore scanner as scoring, including declaration, export,
decorator, and template shapes.

The console report runs whenever console output is enabled. It escapes control
and bidirectional characters. `--quiet` and stdout mode
(`--output-format <fmt> --output -`) suppress it.
