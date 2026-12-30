# Inline markers

An inline marker suppresses a function from the complexity report. The
canonical marker is `cognity: ignore`. The markers `complexipy: ignore` and
`noqa: complexipy` are compatibility aliases and stay accepted in both modes.

Comment syntax follows the language: `#` for Python, and `//` or `/* */` for
JavaScript, TypeScript, C, C++, and Rust.

```python
# cognity: ignore
def parse_legacy_payload(raw):
    ...
```

## Rule-specific markers

Bracketed markers suppress only the named rule IDs:

```python
# cognity: ignore[C007]
def merge_guards(data):
    ...
```

The form `# complexipy: ignore[C007]` works the same way. Rule IDs are listed
in [Refactoring rules](../refactoring-rules.md).

## Score ignored functions

```bash
# Include suppressed functions in the report
cognity src --no-ignore

# List marker locations and skipped files
cognity src --report-ignored
```

`--no-ignore` analyzes suppressed functions. `--report-ignored` lists markers
from the same ignore scanner used by scoring, and includes skipped files.

When JSON output is selected, the ignored report is `cognity-ignored.json`.
`--compat complexipy` restores `complexipy-ignored.json`. In quiet mode,
`--report-ignored` with JSON output still writes the file and prints the
saved-path notice.

## Stale markers

Cognity reports markers whose function is now at or below the threshold. The
same ignore scanner handles declaration, export, decorator, and template
shapes. Console reports escape control and bidirectional characters.

The stale report prints during normal console output. `--quiet` and stdout
mode (`--output-format <fmt> --output -`) suppress it.
