# Compatibility with Complexipy 9.0.0

Cognity is an independent multi-language tool. Cognity-native defaults are
active unless compatibility mode is selected. Cognity also keeps an explicit
compatibility contract with Complexipy 9.0.0. Compatibility inputs stay
accepted in both modes. The `--compat complexipy` option (or
`--compat=complexipy`) restores the legacy Complexipy defaults.

The Python scoring reference is Complexipy 9.0.0.

## Compatibility inputs accepted in both modes

- Config names: `complexipy.toml`, `.complexipy.toml`, and `pyproject.toml`
  under `[tool.complexipy]`. By default Cognity checks them after
  `cognity.toml`.
- Ignore markers: `complexipy: ignore` and `noqa: complexipy`. The canonical
  Cognity marker is `cognity: ignore`.
- Python refactoring rule IDs and metadata stay compatible with Complexipy
  9.0.0. Rule documentation URLs stay in the Cognity documentation in both
  modes. See [Refactoring Rules](refactoring-rules.md).
- CLI option names, aliases, and exit codes: `0` success, `1` threshold failure
  or run error, and `2` CLI usage or parse error.

## Default Cognity-native values

- Config search order: `cognity.toml`, then `complexipy.toml`,
  `.complexipy.toml`, and `pyproject.toml` under `[tool.complexipy]`.
- Default report files: `cognity-results.csv`, `cognity-results.json`,
  `cognity-results.gitlab.json`, and `cognity-results.sarif`.
- Ignored report file: `cognity-ignored.json`.
- Snapshot file: `cognity-snapshot.json`.
- Cache directory default: `.cognity_cache`. Cache support files use Cognity
  text.
- GitLab `check_name`: `cognity/cognitive-complexity`.
- SARIF driver name `cognity`, driver version equal to the project version
  (currently `0.1.0`), information URI `https://github.com/rohaquinlop/cognity`,
  rule ID `CC001`, rule help URI
  `https://github.com/rohaquinlop/cognity/blob/main/README.md`, and
  fingerprint key `cognityFindingHash/v1`.

## Compatibility mode

`--compat complexipy` (or `--compat=complexipy`) restores these legacy values
and config order:

- Config search order: `complexipy.toml`, `.complexipy.toml`,
  `pyproject.toml` under `[tool.complexipy]`, then `cognity.toml`.
- Default report files: `complexipy-results.csv`, `complexipy-results.json`,
  `complexipy-results.gitlab.json`, and `complexipy-results.sarif`.
- Ignored report file: `complexipy-ignored.json`.
- Snapshot file: `complexipy-snapshot.json`.
- Cache directory default: `.complexipy_cache`. Cache support files use the
  legacy Complexipy text.
- GitLab `check_name`: `complexipy/cognitive-complexity`.
- SARIF driver name `complexipy`, driver version `9.0.0`, information URI
  `https://complexipy.com/`, rule ID `CC001`, rule help URI
  `https://complexipy.com/understanding-scores/`, and fingerprint key
  `complexipyFindingHash/v1`.

Explicit `--output <path>` writes to that path in both modes. Only the
`complexipy` profile is supported. Rule documentation URLs stay in the Cognity
documentation in both modes.

## Intentional differences

Cognity keeps the compatibility values and option names, but some behavior
differs on purpose:

- Directory arguments outside the invocation directory keep their input path
  form. Complexipy canonicalizes these to absolute paths; Cognity does not.
- Short `-d` means diff. Detail uses long-only `--detail`.
- Default sort order is `asc`.
- `--plain` conflicts with `--quiet` on presence, even with `=false`.
- `cognity lsp` and the `cognity-lsp` binary use one threshold diagnostics
  model for every supported language.
- By default, `cognity.toml` is searched before the compatibility config
  names. `--compat complexipy` restores the legacy compatibility order.

See [CLI Options](cli-reference.md) for every option and
[Configuration](configuration.md) for config search behavior.
