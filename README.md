# 🦉 cognity

[![PyPI](https://img.shields.io/pypi/v/cognity?style=flat-square)](https://pypi.org/project/cognity/)
[![npm](https://img.shields.io/npm/v/cognity?style=flat-square)](https://www.npmjs.com/package/cognity)
[![CI](https://github.com/rohaquinlop/cognity/actions/workflows/ci.yml/badge.svg)](https://github.com/rohaquinlop/cognity/actions/workflows/ci.yml)
[![License](https://img.shields.io/github/license/rohaquinlop/cognity?style=flat-square)](https://github.com/rohaquinlop/cognity/blob/main/LICENSE)

[**Docs**](https://rohaquinlop.github.io/cognity/)

Cognity provides multi-language cognitive complexity analysis with a native CLI,
language server, and CI gates. Tree-sitter parsers feed one shared scoring
engine.

## What it does

- **One shared scoring engine for every language.** The same scoring rules,
  function identity, and thresholds apply to every supported language.
- **Gate the change, not the repo.** `--diff`, `--staged`, and snapshots fail
  only new or worse functions. Diff checks pass unchanged code that moves.
- **Refactoring plans with safe fixes.** Python rules propose guard clauses,
  helper extraction, and predicate extraction. Safe plans apply with `--fix`.
- **Reports for any pipeline.** JSON, CSV, SARIF for GitHub code scanning, and
  GitLab Code Quality.
- **Same engine in the editor.** `cognity lsp` publishes the CLI threshold as
  editor warnings.
- **Complexipy parity when you need it.** `--compat complexipy` restores the
  Complexipy 9.0.0 defaults and file names.

## Install

```bash
# PyPI
pip install cognity
# or
uv tool install cognity

# npm
npm install -g cognity
npx cognity src/    # without a global install

# curl installer (Linux and macOS)
curl -fsSL https://raw.githubusercontent.com/rohaquinlop/cognity/main/scripts/install.sh | sh

# from source
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
cmake --install build --prefix "$HOME/.local"
```

Every channel installs `cognity` and `cognity-lsp`. Platform support:

- **PyPI wheels**: Linux x86_64 and aarch64 (glibc 2.28+), macOS 11+ x86_64
  and arm64, Windows x86_64.
- **npm packages**: Linux x64 and arm64 (glibc 2.28+), macOS x64 and arm64.
  Node.js 18 or newer is required. musl Linux systems such as
  Alpine are not supported: npm installs the glibc binary there and the
  launcher fails at spawn time. Build from source on those systems.
- **Curl installer**: Linux and macOS on x86_64 and aarch64. Binaries go to
  `$HOME/.local/bin`. Use `sh -s -- --version v0.1.0` to pin a version and
  `sh -s -- --prefix /path` to choose a prefix.
- **From source**: CMake 3.20 or newer and a C++23 compiler. The first
  configure fetches the Tree-sitter grammars from GitHub.

`--diff`, `--diff-only`, and `--staged` invoke Git. Plain analysis does not.
See the [installation guide](https://rohaquinlop.github.io/cognity/start/installation/)
for details.

## Try it

```bash
# Score a project with a threshold of 10
cognity src --max-complexity-allowed 10

# Check only specific languages
cognity src -l py,js

# Show only failing functions, or the top 10
cognity src --failed
cognity src --top 10

# Write JSON to stdout or JSON and CSV files
cognity src --output-format json --output -
cognity src --output-format csv,json

# Suggest refactors and preview safe fixes
cognity src --suggest-refactors --select readability
cognity src --fix --dry-run

# Explain a rule
cognity --explain C007

# Start the language server
cognity lsp
```

```text
$ cognity src --plain --max-complexity-allowed 2
src/order.py:1 validate_order 3
```

Functions strictly above the threshold fail the run. Exit codes are `0` for
success, `1` for a threshold failure or run error, and `2` for invalid CLI
arguments. Run errors include missing paths, invalid config, and source parse
failures.

For the full flag list, see
[Commands](https://rohaquinlop.github.io/cognity/run/commands/).

## Gate changes

```bash
# Compare the working tree with main and fail new or worse functions
cognity src --diff main

# Check staged changes
cognity src --staged

# Record a baseline for an existing codebase
cognity src --snapshot-create --max-complexity-allowed 15
```

```yaml
# GitHub Actions
- uses: actions/checkout@v4
  with:
    fetch-depth: 0
- run: pip install cognity
- run: cognity . --diff origin/${{ github.base_ref }}
```

See [Diff checks](https://rohaquinlop.github.io/cognity/gate/diff/),
[Snapshots](https://rohaquinlop.github.io/cognity/gate/snapshots/), and
[CI](https://rohaquinlop.github.io/cognity/integrate/ci/).

## Supported languages

| Language | Extensions |
| -- | -- |
| Python | `.py` |
| JavaScript | `.js`, `.mjs`, `.cjs` |
| TypeScript/TSX | `.ts`, `.tsx` |
| C | `.c` |
| C++ | `.cpp`, `.cc`, `.cxx` |
| Rust | `.rs` |

Unsupported files are skipped. When filters match no files, Cognity prints
`No matching source files found`.

See [Languages](https://rohaquinlop.github.io/cognity/start/languages/) for
parser behavior and language notes.

## Complexipy 9.0.0 parity

Cognity uses its own defaults. The `--compat complexipy` option
restores the Complexipy 9.0.0 config order, report and snapshot file names,
cache directory, and GitLab/SARIF metadata. Compatibility inputs also work in
both modes: `complexipy.toml`, `.complexipy.toml`, `pyproject.toml` under
`[tool.complexipy]`, the `complexipy: ignore` and `noqa: complexipy` markers,
Python rule IDs, and legacy option names.

The Python score reference is Complexipy 9.0.0. Other languages follow the
Cognitive Complexity paper by G. Ann Campbell. See the
[Complexipy parity guide](https://rohaquinlop.github.io/cognity/integrate/complexipy/)
and the [scoring model](https://rohaquinlop.github.io/cognity/reference/scoring/).

## Docs

- [Installation](https://rohaquinlop.github.io/cognity/start/installation/) — every channel and the platform matrix
- [First analysis](https://rohaquinlop.github.io/cognity/start/first-run/) — read the output and shape the report
- [Languages](https://rohaquinlop.github.io/cognity/start/languages/) — supported extensions and parser behavior
- [Commands](https://rohaquinlop.github.io/cognity/run/commands/) — every CLI option and exit code
- [Output formats](https://rohaquinlop.github.io/cognity/run/output/) — JSON, CSV, SARIF, GitLab, and ordering
- [Settings](https://rohaquinlop.github.io/cognity/run/settings/) — config discovery, keys, and sections
- [Inline markers](https://rohaquinlop.github.io/cognity/run/markers/) — suppress functions and report stale markers
- [Diff checks](https://rohaquinlop.github.io/cognity/gate/diff/) — gate new or worse functions against Git
- [Snapshots](https://rohaquinlop.github.io/cognity/gate/snapshots/) — baseline an existing codebase
- [Cache](https://rohaquinlop.github.io/cognity/gate/cache/) — per-function history and delta notes
- [Refactoring rules](https://rohaquinlop.github.io/cognity/refactoring-rules/) — rules behind `--suggest-refactors`
- [CI](https://rohaquinlop.github.io/cognity/integrate/ci/) — pipelines, SARIF, and GitLab reports
- [Editors](https://rohaquinlop.github.io/cognity/integrate/editors/) — LSP setup and diagnostics
- [Complexipy parity](https://rohaquinlop.github.io/cognity/integrate/complexipy/) — the 9.0.0 compatibility contract
- [Scoring model](https://rohaquinlop.github.io/cognity/reference/scoring/) — increments, nesting, and exceptions
- [Contribute](https://rohaquinlop.github.io/cognity/develop/contribute/) — build, tests, and checks
- [Changelog](https://rohaquinlop.github.io/cognity/changelog/) — released versions and unreleased changes

## Build and test

Requirements: CMake 3.20 or newer, a C++23 compiler, Git, and `uv`.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
scripts/check.sh all
```

`scripts/check.sh all` runs format, tests, complexity, and lint. The docs site
builds with
`uvx --with-requirements requirements-docs.txt zensical build --strict`. See
the [contribution guide](https://rohaquinlop.github.io/cognity/develop/contribute/)
and [AGENTS.md](https://github.com/rohaquinlop/cognity/blob/main/AGENTS.md).

## License

MIT. See [LICENSE](https://github.com/rohaquinlop/cognity/blob/main/LICENSE).

---

Cognity implements the Cognitive Complexity metric defined by G. Ann Campbell.
The Python score reference is Complexipy 9.0.0. Cognity is an independent
project and is not affiliated with or endorsed by SonarSource.
