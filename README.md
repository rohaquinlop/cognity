# Cognity

Cognity is a multi-language cognitive complexity tool. It uses Tree-sitter to
parse Python, JavaScript, TypeScript/TSX, C, and C++, and reports cognitive
complexity for each function.

> Cognitive complexity measures how hard code is to understand.

Use Cognity to scan code, list function-level complexity, and keep reviews
focused on what is hardest to read.

— [Installation](#installation) • [Quick Start](#quick-start) • [Configuration](#configuration) • [Refactoring Rules](docs/refactoring-rules.md) • [Compatibility](#compatibility-with-complexipy-900) • [Build](#build)

## Installation

- From PyPI with platform wheels (both `cognity` and `cognity-lsp`):
  - `pip install cognity`
  - Or `uv tool install cognity`
  - Wheels cover Linux x86_64/aarch64 (glibc 2.28+), macOS 11+ x86_64/arm64,
    and Windows x86_64.
  - Other platforms build from source with CMake.
- From npm with platform packages (both `cognity` and `cognity-lsp`):
  - `npm install -g cognity`
  - Or run `npx cognity ...` without a global install.
  - The main package selects the matching platform package for Linux,
    macOS, or Windows.
- From the release installer (Linux and macOS):
  - `curl -fsSL https://raw.githubusercontent.com/rohaquinlop/cognity/main/scripts/install.sh | sh`
  - Pin a version with `sh -s -- --version v0.1.0`.
  - Binaries install into `$HOME/.local/bin`. Re-run to update.
  - Use `sh -s -- --prefix /path` to choose another prefix.
- From source (CMake ≥ 3.16, C++23 compiler):
  - `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release`
  - `cmake --build build -j`
  - `cmake --install build --prefix "$HOME/.local"`
  - The binary is also at `build/cognity`.

## Quick Start

Analyze files and directories; languages are inferred by extension.

```bash
# Analyze a project
cognity src/

# Analyze specific files
cognity file.py file.cpp

# Filter languages
cognity src -l py,js

# Set a threshold and write JSON to stdout
cognity . -mx 10 --output-format json --output -

# Write JSON and CSV reports with default names
cognity . --output-format csv,json

# Write one report to a specific path
cognity . --output-format sarif --output reports/cognity.sarif

# Show only failing functions, top results, or plain output
cognity src --failed
cognity src --top 10
cognity src --plain

# Control color and sort order
cognity src --color no --sort desc

# Respect excludes for explicit file arguments
cognity src/generated.py --exclude 'src/generated/**' --force-exclude

# Show refactor plans, select rules, and preview safe fixes
cognity src --suggest-refactors --select readability
cognity src --fix --dry-run

# Explain a refactoring rule
cognity --explain C007

# Report inline ignore markers and stale markers
cognity src --report-ignored
cognity src --no-ignore

# Compare against a git reference, staged changes, or a snapshot baseline
cognity src --diff HEAD~1
cognity src --diff-only main
cognity src --staged
cognity src --snapshot-create --max-complexity-allowed 15

# Store per-function history in a custom cache directory
cognity src --cache-dir .cache/cognity

# Restore the Complexipy 9.0.0 compatibility profile
cognity src --compat complexipy

# Quiet mode (no output, exit code only)
cognity . -mx 10 -q

# See all options
cognity --help

# Start the language server for an editor
cognity lsp
```

## Output and Ordering

Output formats are `csv`, `json`, `gitlab`, and `sarif`. `--output -` writes
one selected format to stdout. Without `--output`, output formats write the
default Cognity file name in the working directory: `cognity-results.csv`,
`cognity-results.json`, `cognity-results.gitlab.json`, or
`cognity-results.sarif`. An explicit `--output <path>` writes to that path in
both modes. `--compat complexipy` restores the legacy `complexipy-results.*`
names. Report paths are relative to the invocation directory when files are
inside it. `--plain` prints `path:line function complexity` lines. `--failed`
filters to functions over the threshold. `--top N` shows the N
highest-complexity functions. `--color` accepts `auto`, `yes`, or `no`.

JSON, GitLab, and SARIF keep file and stored function order. CSV sorts by
complexity; `asc` keeps stable tie order and `desc` reverses tie order.
`file_name` sorts by path and file name while preserving function order.
Console and plain output sort within each file and keep file order. `--top`
uses descending complexity with stable tie order.

Legacy `-json`/`-csv` aliases write JSON/CSV to stdout like
`--output-format json --output -` and `--output-format csv --output -`.
Report paths, SARIF URIs, and fingerprints use the same normalized paths as
machine reports. Console output escapes control and bidirectional characters.

Exit codes are `0` for success, `1` for a threshold failure or run error, and
`2` for a CLI usage or parse error. These values match the compatibility
contract. `scripts/check.sh` keeps its own exit code convention.

## Inline Ignores

`cognity: ignore` is the canonical inline ignore marker. The markers
`complexipy: ignore` and `noqa: complexipy` are compatibility aliases accepted
in both modes. `--no-ignore` analyzes suppressed functions. `--report-ignored`
lists marker locations. Cognity also reports ignore comments that are no longer
necessary because their function is within the allowed complexity. Bracketed
markers such as `# cognity: ignore[C007]` and the compatibility form
`# complexipy: ignore[C007]` suppress specific rule IDs only.

The ignored report uses `cognity-ignored.json` when JSON output is selected.
`--compat complexipy` restores `complexipy-ignored.json`. Quiet mode still
writes the active file and prints the saved-path notice.

## Refactoring Rules

Refactoring rules use a language-neutral rule and plan model. Rule providers
plug into the registry per language. Python is the only provider now and
implements the seven rules documented in
[docs/refactoring-rules.md](docs/refactoring-rules.md). Rule flags are inert on
languages without a provider.

`--suggest-refactors` shows plans in text and JSON output. `--select` and
`--ignore` accept rule IDs or the groups `complexity` and `readability`,
case-insensitively; `--ignore` wins over `--select`. `--fix` applies only safe,
spliceable suggestions to functions above the threshold and rechecks the
threshold after each pass. `--dry-run` prints the planned diff without writing
files. Fixes preserve the file's declared encoding and original source syntax.
`--explain <RULE>` prints rule metadata. Config keys `select` and `ignore`
configure rule selection; `--suggest-refactors`, `--fix`, `--dry-run`, and
`--explain` are CLI-only.

## Diff, Snapshots, and Cache

`--diff <ref>` compares the working tree against a git reference and exits 1
for a NEW or REGRESSED function above the threshold. A file move or function
rename passes when the body is unchanged and the removed function is at least
as complex. `--diff-only <ref>` shows the same report without the diff gate.
When both `--diff` and `--diff-only` are set, Cognity warns and uses
`--diff-only`. `--staged` compares the git index against `HEAD` or the selected
reference.

Nested repositories compare at the gitlink commit the outer repository pins;
unpinned nested repositories and missing pinned commits warn and report as
NEW. Without git, or with a missing reference, Cognity prints a warning and
treats the affected functions as NEW. Ignore marker stripping in diff checks
follows each language's comment syntax (`#`, `//`, and `/* */`).

`--snapshot-create` writes `cognity-snapshot.json`; `--compat complexipy`
restores `complexipy-snapshot.json`. `--snapshot-ignore` skips snapshot checks.
Snapshots keep entries for files outside the run and key duplicate function
names as `name#2`, `name#3`.

`--cache-dir` selects the per-function cache directory. The default is
`.cognity_cache`; `--compat complexipy` restores `.complexipy_cache`. Cache
support files (`CACHEDIR.TAG` and `README.md`) use Cognity text by default,
and compatibility mode restores the legacy Complexipy text. Previous
complexity appears in console output as a delta note. All supported languages
use the same function identity rules.

## Configuration

Cognity reads one config file from the invocation directory. It checks these
files in order and uses the first valid file:

1. `cognity.toml` (Cognity config file)
2. `complexipy.toml` (compatibility config name)
3. `.complexipy.toml` (compatibility config name)
4. `pyproject.toml` under `[tool.complexipy]` (compatibility config name)

Compatibility config names stay accepted in both modes. With `--compat complexipy`
(or `--compat=complexipy`), Cognity restores the old compatibility search
order: `complexipy.toml`, `.complexipy.toml`, `pyproject.toml` under
`[tool.complexipy]`, then `cognity.toml`.

Config files are not merged. A lower-precedence file with settings produces a
shadow warning. An invalid or skipped file produces a warning and falls through
to the next candidate. CLI flags always override config values. Config paths
must stay inside the invocation directory unless supplied on the CLI. Use
`--config <path>` to load a specific file and `--isolated` to skip config files.

```toml
# cognity.toml
paths = ["src", "include"]
exclude = ["node_modules", "dist"]
max-complexity-allowed = 15
detail = "normal" # or "low"
sort = "asc" # asc, desc, or file_name
color = "auto" # auto, yes, or no
languages = ["py", "js", "ts", "c", "cpp"]
failed = false
output-format = ["json"]
output = "reports/cognity.json"
no-ignore = false
report-ignored = false
force-exclude = false
check-script = false # include module scope and <module> row
snapshot-create = false # rewrite cognity-snapshot.json on each run
snapshot-ignore = false # skip snapshot checks
cache-dir = ".cognity_cache"

[lsp]
diagnostics = true # publish warnings for functions above the threshold
diagnostic-range = "name" # name or function
workspace-diagnostics = false # also analyze files that are not open
```

`cognity.toml` accepts the same keys and also snake_case names such as
`max_complexity`. The compatibility config names accept the same setting
schema in both modes. Config keys `select` and `ignore` configure rule
selection for the Python rule provider. `--suggest-refactors`, `--fix`,
`--dry-run`, and `--explain` are CLI-only; config keys with those names are
ignored.

`[diff]` sets the default comparison policy:

```toml
[diff]
branch = "main" # default reference for --diff and --diff-only
staged = true # compare staged changes by default
```

`branch = ""` disables the section, including `staged`. CLI flags override
config values. Only `branch` and `staged` under `[diff]` apply; top-level
`staged` and `diff_only` keys are ignored. Config values that change the
exit-code gate print a warning unless the matching CLI flag or `--isolated`
pins the run. Config `paths`, `output`, and `cache-dir` must stay inside the
invocation directory; pass paths outside it on the command line.
`snapshot-create`, `snapshot-ignore`, and `cache-dir` apply from config.

The `[lsp]` section uses one configuration model for every supported language.
All supported languages use the same defaults: `max-complexity-allowed = 15`,
`diagnostics = true`, `diagnostic-range = "name"`, and
`workspace-diagnostics = false`. The server also accepts `inlay-hints`,
`per-line-hints`, and `hover` as compatibility settings; those features are
deferred. See [docs/editors.md](docs/editors.md) for editor setup and settings.

## Language Server

Cognity includes a stdio language server for all supported languages. Start it
with `cognity lsp` or the standalone `cognity-lsp` binary. It reuses the CLI
analyzer and threshold logic, publishes threshold diagnostics for open files,
supports full document sync, and reloads configuration on
`workspace/didChangeConfiguration`. In this release it ships threshold
diagnostics only; inlay hints and hover are deferred.

```bash
cognity lsp
cognity-lsp
```

The first argument `lsp` reserves the command line. To analyze a path named
`lsp`, run `cognity -- lsp`. Diagnostics include `severity`, `range`, `code`,
`source`, and a message with the function complexity and threshold. See
[docs/editors.md](docs/editors.md) for editor configuration and the `[lsp]`
settings.

## Supported Languages

- Python (`.py`)
- JavaScript (`.js`, `.mjs`, `.cjs`)
- TypeScript/TSX (`.ts`, `.tsx`)
- C (`.c`), C++ (`.cpp`, `.cc`, `.cxx`)

Unsupported files are skipped. If filters match nothing, Cognity reports: `No matching source files found`.

Note on quiet mode: with `-q/--quiet`, Cognity prints nothing and returns only an exit code (0 if no function exceeds `-mx`, 1 if any do or a run error occurs, 2 on a CLI parse error). `--report-ignored` with JSON output still writes `cognity-ignored.json` (`complexipy-ignored.json` with `--compat complexipy`) and prints the saved-path notice.

## Compatibility with Complexipy 9.0.0

Cognity is an independent multi-language tool. It uses Cognity-native defaults
and keeps an explicit, opt-in compatibility contract with Complexipy 9.0.0.
Compatibility inputs remain accepted in both modes. The `--compat complexipy`
option (or `--compat=complexipy`) restores the old Complexipy defaults for
config search order, generated file names, cache metadata, and GitLab/SARIF
metadata.

The Python scoring reference is Complexipy 9.0.0.

Compatibility inputs accepted in both modes:

- Config names: `complexipy.toml`, `.complexipy.toml`, and `pyproject.toml`
  under `[tool.complexipy]`. By default Cognity checks them after
  `cognity.toml`.
- Ignore markers: `complexipy: ignore` and `noqa: complexipy`.
- Python refactoring rule IDs and metadata stay compatible with Complexipy
  9.0.0. Rule documentation stays in the Cognity documentation in both modes,
  documented in [docs/refactoring-rules.md](docs/refactoring-rules.md).
- CLI option names and exit codes: `0` success, `1` threshold failure or run
  error, and `2` CLI usage or parse error.

Default Cognity-native values:

- Config search order: `cognity.toml`, then `complexipy.toml`,
  `.complexipy.toml`, and `pyproject.toml` under `[tool.complexipy]`.
- Report files: `cognity-results.csv`, `cognity-results.json`,
  `cognity-results.gitlab.json`, and `cognity-results.sarif`.
- Ignored report file: `cognity-ignored.json`.
- Snapshot file: `cognity-snapshot.json`.
- Cache directory: `.cognity_cache`. Cache support files use Cognity text.
- GitLab `check_name`: `cognity/cognitive-complexity`.
- SARIF driver name `cognity`, driver version equal to the project version
  (currently `0.1.0`), information URI `https://github.com/rohaquinlop/cognity`,
  rule ID `CC001`, rule help URI
  `https://github.com/rohaquinlop/cognity/blob/main/README.md`, and
  fingerprint key `cognityFindingHash/v1`.

### Compatibility Mode with `--compat complexipy`

`--compat complexipy` restores these legacy values and search order:

- Config search order: `complexipy.toml`, `.complexipy.toml`,
  `pyproject.toml` under `[tool.complexipy]`, then `cognity.toml`.
- Report files: `complexipy-results.csv`, `complexipy-results.json`,
  `complexipy-results.gitlab.json`, and `complexipy-results.sarif`.
- Ignored report file: `complexipy-ignored.json`.
- Snapshot file: `complexipy-snapshot.json`.
- Cache directory: `.complexipy_cache`. Cache support files use the legacy
  Complexipy text.
- GitLab `check_name`: `complexipy/cognitive-complexity`.
- SARIF driver name `complexipy`, driver version `9.0.0`, information URI
  `https://complexipy.com/`, rule ID `CC001`, rule help URI
  `https://complexipy.com/understanding-scores/`, and fingerprint key
  `complexipyFindingHash/v1`.

Explicit `--output <path>` writes to that path in both modes. Only the
`complexipy` profile is supported.

The full CLI behavior and compatibility notes are in
[docs/cli-parity.md](docs/cli-parity.md). Editor integration and compatibility
settings are in [docs/editors.md](docs/editors.md).

## Build

Requirements
- CMake ≥ 3.16
- C++23 compiler

Build
- `cmake -S . -B build`
- `cmake --build build -j`
- Or run `bash scripts/build.sh`

Checks
- `scripts/check.sh all` runs format, tests, complexity, and lint.
- `scripts/check.sh complexity` reports functions above complexity 15 and fails when any function exceeds 15.
