# Cache

Cognity stores per-function history in a cache directory. A normal run reports
previous complexity as a delta note, for example `(last: 5, Δ = -2)` or
`(new, Δ = +3)`. On Windows consoles whose code page is not UTF-8, the note
prints `delta` instead of `Δ`. See [Output formats](../run/output.md).

```bash
cognity src --cache-dir .cache/cognity
```

## Location and files

- Default directory: `.cognity_cache`.
- `--compat complexipy` restores `.complexipy_cache`.
- Cache data lives in `<dir>/v/cache/functions`.
- Support files are `.gitignore`, `CACHEDIR.TAG`, and `README.md`.

Support files use Cognity text by default. Compatibility mode restores the
legacy Complexipy text. All supported languages use the same function identity
rules.

Config `cache-dir` applies, and it must stay inside the invocation directory.
Pass paths outside it on the command line. See [Settings](../run/settings.md).

For change gates, see [Diff checks](diff.md) and [Snapshots](snapshots.md).
