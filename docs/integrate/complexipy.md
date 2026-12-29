# Complexipy parity

Cognity is a multi-language tool with its own defaults. It also keeps an
explicit, opt-in contract with Complexipy 9.0.0. The Python score reference is
Complexipy 9.0.0.

Compatibility inputs stay accepted in both modes. `--compat complexipy` (or
`--compat=complexipy`) restores the legacy Complexipy defaults.

## Inputs accepted in both modes

- Config names: `complexipy.toml`, `.complexipy.toml`, and `pyproject.toml`
  under `[tool.complexipy]`. Cognity checks them after `cognity.toml` by
  default.
- Markers: `complexipy: ignore` and `noqa: complexipy`. The canonical Cognity
  marker is `cognity: ignore`.
- Python rule IDs and metadata match Complexipy 9.0.0. Rule documentation URLs
  stay in the Cognity documentation in both modes. See
  [Refactoring rules](../refactoring-rules.md).
- CLI option names, aliases, and exit codes: `0` success, `1` threshold failure
  or run error, and `2` invalid CLI arguments.

## Cognity defaults

- Config search order: `cognity.toml`, then `complexipy.toml`,
  `.complexipy.toml`, and `pyproject.toml` under `[tool.complexipy]`.
- Reports: `cognity-results.csv`, `cognity-results.json`,
  `cognity-results.gitlab.json`, and `cognity-results.sarif`.
- Ignored report: `cognity-ignored.json`.
- Snapshot: `cognity-snapshot.json`.
- Cache: `.cognity_cache` with Cognity support text.
- GitLab `check_name`: `cognity/cognitive-complexity`.
- SARIF driver `cognity`, version equal to the project version (currently
  `0.1.0`), information URI `https://github.com/rohaquinlop/cognity`, rule
  `CC001`, rule help URI
  `https://github.com/rohaquinlop/cognity/blob/main/README.md`, fingerprint key
  `cognityFindingHash/v1`.

## Profile `--compat complexipy`

- Config search order: `complexipy.toml`, `.complexipy.toml`,
  `pyproject.toml` under `[tool.complexipy]`, then `cognity.toml`.
- Reports: `complexipy-results.csv`, `complexipy-results.json`,
  `complexipy-results.gitlab.json`, and `complexipy-results.sarif`.
- Ignored report: `complexipy-ignored.json`.
- Snapshot: `complexipy-snapshot.json`.
- Cache: `.complexipy_cache` with the legacy support text.
- GitLab `check_name`: `complexipy/cognitive-complexity`.
- SARIF driver `complexipy`, version `9.0.0`, information URI
  `https://complexipy.com/`, rule `CC001`, rule help URI
  `https://complexipy.com/understanding-scores/`, fingerprint key
  `complexipyFindingHash/v1`.

An explicit `--output <path>` writes to that path in both modes. Only the
`complexipy` profile is supported. Rule documentation URLs stay in the Cognity
documentation in both modes.

## Intentional differences

- Directory arguments outside the invocation directory keep their input path
  form. Complexipy canonicalizes them to absolute paths.
- Short `-d` means diff. Detail uses long-only `--detail`.
- Default sort order is `asc`.
- `--plain` conflicts with `--quiet` on presence, even with `=false`.
- `cognity lsp` and `cognity-lsp` use one threshold diagnostics model for every
  supported language.
- `cognity.toml` is searched before the compatibility names by default.
  `--compat complexipy` restores the legacy order.

See [Commands and options](../run/commands.md) for aliases and
[Settings](../run/settings.md) for config discovery.
