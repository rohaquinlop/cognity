# Snapshots

A snapshot records the functions above the threshold in a file. Later runs
compare against that file, so an existing codebase can pass while new or worse
functions fail.

```bash
# Write the baseline
cognity src --snapshot-create --max-complexity-allowed 15

# Normal run: compare against the snapshot
cognity src --max-complexity-allowed 15

# Skip snapshot comparison and rewriting
cognity src --snapshot-ignore
```

## File behavior

- Default file: `cognity-snapshot.json`.
- `--compat complexipy` restores `complexipy-snapshot.json`.
- `--snapshot-create` writes functions above the threshold.
- On rewrite, entries for files outside the run stay in the snapshot.
- Deleted files drop out on rewrite.
- Duplicate function names use `name#2`, `name#3` in source order.
- `--snapshot-ignore` falls back to the absolute threshold.

Adoption flow:

1. Run `cognity . --snapshot-create --max-complexity-allowed 15` once.
2. Commit `cognity-snapshot.json`.
3. Run `cognity . --max-complexity-allowed 15` in CI.
4. Lower the threshold over time and refresh the snapshot.

`snapshot-create`, `snapshot-ignore`, and `cache-dir` apply from config.
`snapshot-create = true` prints a warning when it changes the exit-code gate,
unless the matching CLI flag or `--isolated` pins the run. See
[Settings](../run/settings.md).

For reference-based gates, see [Diff checks](diff.md). For the cache, see
[Cache](cache.md).
