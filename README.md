# Cognity

Minimal, fast cognitive complexity across languages — powered by Tree‑sitter.

> Cognitive complexity measures how hard code is to understand.

Use Cognity to scan code, list function‑level complexity, and keep reviews focused on what’s hardest to read.

— [Installation](#installation) • [Quick Start](#quick-start) • [Configuration](#configuration) • [Build](#build)

## Installation

- From source (CMake ≥ 3.16, C++20+):
  - `cmake -S . -B build`
  - `cmake --build build -j`
  - The binary is at `build/cognity`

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

# Report inline ignore markers and stale markers
cognity src --report-ignored
cognity src --no-ignore

# Quiet mode (no output, exit code only)
cognity . -mx 10 -q

# See all options
cognity --help
```

Output formats are `csv`, `json`, `gitlab`, and `sarif`. `--output -` writes
one selected format to stdout. Without `--output`, output formats write
`complexipy-results.<ext>` in the working directory. Report paths are relative
to the invocation directory when files are inside it. `--plain` prints
`path:line function complexity` lines. `--failed` filters to functions over the
threshold. `--top N` shows the N highest-complexity functions. `--color`
accepts `auto`, `yes`, or `no`.

JSON, GitLab, and SARIF keep file and stored function order. CSV sorts by
complexity; `asc` keeps stable tie order and `desc` reverses tie order.
`file_name` sorts by path and file name while preserving function order.
Console and plain output sort within each file and keep file order. `--top`
uses descending complexity with stable tie order.

Legacy `-json`/`-csv` aliases write JSON/CSV to stdout like
`--output-format json --output -` and `--output-format csv --output -`.
Report paths, SARIF URIs, and fingerprints use the same normalized paths as
machine reports. Console output escapes control and bidirectional characters.

Exit codes match Complexipy 9.0.0: `0` success, `1` threshold failure or run
error, and `2` CLI usage or parse error. `scripts/check.sh` keeps its own exit
code convention.

Inline ignore markers follow #41: `cognity: ignore` is canonical, and
`complexipy: ignore` and `noqa: complexipy` are compatibility aliases.
`--no-ignore` analyzes suppressed functions. `--report-ignored` lists marker
locations. Cognity also reports ignore comments that are no longer necessary
because their function is within the allowed complexity.

See [docs/cli-parity.md](docs/cli-parity.md) for the full Complexipy 9.0.0
option table and deferred issue ownership.

Example text output
```bash
src/parser.py
  Function           cognitive complexity
  parse_items@12     4
```

## Configuration

Cognity reads one config file from the invocation directory. It checks these
files in order and uses the first valid file:

1. `complexipy.toml`
2. `.complexipy.toml`
3. `pyproject.toml` under `[tool.complexipy]`
4. `cognity.toml`

Config files are not merged. A lower-precedence file with settings produces a
shadow warning. An invalid or skipped file produces a warning and falls through
to the next candidate. CLI flags always override config values. Config paths
must stay inside the invocation directory unless supplied on the CLI. Use
`--config <path>` to load a specific file and `--isolated` to skip config files.

```toml
# complexipy.toml, .complexipy.toml, or [tool.complexipy] in pyproject.toml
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
```

`cognity.toml` accepts the same keys and also snake_case names such as
`max_complexity`. Keys owned by #52 and #53 (`select`, `ignore`,
`snapshot-create`, `snapshot-ignore`, `cache-dir`, `[diff]`, and related
workflow keys) are validated and produce a warning because they are ignored
until those features land. Their CLI flags are parsed and rejected with a
clear error until #52/#53 implement their behavior.

## Supported Languages

- Python (`.py`)
- JavaScript (`.js`, `.mjs`, `.cjs`)
- TypeScript/TSX (`.ts`, `.tsx`)
- C (`.c`), C++ (`.cpp`, `.cc`, `.cxx`)

Unsupported files are skipped. If filters match nothing, Cognity reports: `No matching source files found`.

Note on quiet mode: with `-q/--quiet`, Cognity prints nothing and returns only an exit code (0 if no function exceeds `-mx`, 1 if any do or a run error occurs, 2 on a CLI parse error). `--report-ignored` with JSON output still writes `complexipy-ignored.json` and prints the saved-path notice.

## Build

Requirements
- CMake ≥ 3.16
- C++20+ compiler (C++23 enabled)

Build
- `cmake -S . -B build`
- `cmake --build build -j`
- Or run `bash scripts/build.sh`
