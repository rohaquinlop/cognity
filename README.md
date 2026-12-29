# Cognity

<div align="center">
  <img src="https://raw.githubusercontent.com/rohaquinlop/cognity/main/docs/img/cognity_icon.svg" alt="Cognity" width="120" height="120">

  <p><em>Cognitive complexity analysis for Python, JavaScript, TypeScript, C, and C++.</em></p>

  <p>
    <a href="https://pypi.org/project/cognity/"><img src="https://img.shields.io/pypi/v/cognity?color=blue&style=flat-square" alt="PyPI"></a>
    <a href="https://www.npmjs.com/package/cognity"><img src="https://img.shields.io/npm/v/cognity?color=blue&style=flat-square" alt="npm"></a>
    <a href="https://github.com/rohaquinlop/cognity/actions/workflows/ci.yml"><img src="https://github.com/rohaquinlop/cognity/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
    <a href="https://github.com/rohaquinlop/cognity/blob/main/LICENSE"><img src="https://img.shields.io/github/license/rohaquinlop/cognity?style=flat-square" alt="License"></a>
  </p>

  <p>
    <a href="#installation">Installation</a> •
    <a href="#quick-start">Quick Start</a> •
    <a href="#features">Features</a> •
    <a href="#integrations">Integrations</a> •
    <a href="#compatibility-with-complexipy-900">Compatibility</a> •
    <a href="https://rohaquinlop.github.io/cognity/">Documentation</a>
  </p>
</div>

Cognity is a native multi-language tool that measures cognitive complexity. It
uses Tree-sitter to parse source files, reports a score for each function, and
helps you keep reviews focused on the code that is hardest to read.

> Cognitive complexity measures how hard a function's control flow is to
> follow. Use it to keep code easy to review and change, whether a person or an
> AI agent wrote it.

## Installation

```bash
# uv
uv tool install cognity

# pip
pip install cognity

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
- **npm packages**: Linux x64 and arm64 (glibc 2.28+), macOS x64 and arm64,
  Windows x64. Node.js 18 or newer is required. The npm package does not cover
  musl Linux systems such as Alpine: npm installs the glibc binary there and
  the launcher fails at spawn time. Build from source on those systems.
- **Curl installer**: Linux and macOS on x86_64 and aarch64. Binaries install
  into `$HOME/.local/bin`. Pin a version with `sh -s -- --version v0.1.0`, or
  choose a prefix with `sh -s -- --prefix /path`.
- **From source**: Requires CMake 3.16 or newer and a C++23 compiler. The first
  configure fetches the Tree-sitter grammars from GitHub.

The `--diff`, `--diff-only`, and `--staged` options need Git on your `PATH`.
Plain analysis does not. See the
[Installation guide](https://rohaquinlop.github.io/cognity/installation/) for
details.

## What is Cognitive Complexity?

These two functions have the same cyclomatic complexity, 4. Their cognitive
complexity is different:

```python
# Cognitive complexity: 3
def example1(a, b, c):
    if a:        # +1
        return 1
    if b:        # +1
        return 2
    if c:        # +1
        return 3
    return 4
```

```python
# Cognitive complexity: 6
def example2(a, b, c):
    if a:        # +1
        if b:    # +2 (1 + nesting level)
            if c:  # +3 (1 + nesting level)
                return 1
    return 4
```

Nested code makes the reader hold more context, so each nesting level adds to
the score. Cognity implements the
[Cognitive Complexity](https://www.sonarsource.com/resources/cognitive-complexity/)
metric by G. Ann Campbell. The Python scoring reference is Complexipy 9.0.0.
Other languages follow the paper. See
[Understanding Scores](https://rohaquinlop.github.io/cognity/understanding-scores/)
for the full rule set.

## Quick Start

Analyze files and directories; languages are inferred by extension.

```bash
# Analyze a project
cognity src/

# Set a threshold of 10
cognity src/ --max-complexity-allowed 10

# Show only failing functions
cognity src/ --failed

# Block regressions against a git reference
cognity src/ --diff main

# Save a SARIF report for code scanning
cognity src/ --output-format sarif --output reports/cognity.sarif
```

```text
$ cognity src --max-complexity-allowed 5
File             Function          cognitive complexity
src/checkout.py  apply_dis... @ 1  16                    (exceeds 5)

$ cognity src --plain --max-complexity-allowed 5
src/checkout.py:1 apply_discount 16
```

Functions strictly above the threshold fail the run. Exit codes are `0` for
success, `1` for a threshold failure or run error, and `2` for invalid CLI
arguments. Run errors include missing paths, invalid config, and source parse
failures.

```bash
# Filter languages
cognity src -l py,js

# Show the top results, plain output, or no color
cognity src --top 10
cognity src --plain
cognity src --color no --sort desc

# Exclude paths
cognity src --exclude 'tests/**,vendor/**'

# Write JSON and CSV reports with default names
cognity . --output-format csv,json

# Write JSON to stdout
cognity . --output-format json --output -

# Show refactor plans, select rules, and preview safe fixes
cognity src --suggest-refactors --select readability
cognity src --fix --dry-run

# Explain a refactoring rule
cognity --explain C007

# Report inline ignore markers
cognity src --report-ignored

# Compare against a git reference, staged changes, or a snapshot baseline
cognity src --diff HEAD~1
cognity src --diff-only main
cognity src --staged
cognity src --snapshot-create --max-complexity-allowed 15

# Restore the Complexipy 9.0.0 compatibility profile
cognity src --compat complexipy

# Quiet mode (no output, exit code only)
cognity . -mx 10 -q

# Start the language server for an editor
cognity lsp
```

Run `cognity --help` for the full option list. See the
[Quick Start guide](https://rohaquinlop.github.io/cognity/quick-start/) and the
[CLI reference](https://rohaquinlop.github.io/cognity/cli-reference/).

## Features

- **Cognitive complexity scores** that follow G. Ann Campbell's paper for
  Python, JavaScript, TypeScript/TSX, C, and C++.
- **Python parity with Complexipy 9.0.0**, including an opt-in
  `--compat complexipy` profile for config order, report names, cache metadata,
  and GitLab/SARIF metadata.
- **Gate only what a change makes worse**: `--diff` and `--staged` compare
  each function with a git reference. `--diff-only` shows the same report
  without the gate. Unchanged bodies that move or rename pass.
- **Snapshot baselines**: record the current state of a codebase, then fail
  only on new or worse functions.
- **Refactor suggestions and `--fix`**: rules such as guard clauses, extract
  helper, and extract predicate, with safe automatic fixes for Python.
- **Output formats**: JSON, CSV, SARIF for GitHub code scanning, and GitLab
  Code Quality.
- **Inline ignores**: `cognity: ignore` markers, rule-specific suppression,
  and stale marker reporting.
- **Language server**: threshold diagnostics for every supported language in
  any LSP-capable editor.
- **Configuration file**: `cognity.toml`, with compatibility names
  `complexipy.toml`, `.complexipy.toml`, and `pyproject.toml`.

## Integrations

<details>
<summary><strong>GitHub Actions</strong></summary>

```yaml
name: Complexity

on: [pull_request]

permissions:
  contents: read
  security-events: write

jobs:
  cognity:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
        with:
          fetch-depth: 0

      - uses: actions/setup-python@v5
        with:
          python-version: "3.13"

      - name: Install cognity
        run: pip install cognity

      - name: Check complex functions
        run: cognity . --max-complexity-allowed 15

      - name: Gate regressions
        run: cognity . --diff origin/${{ github.base_ref }}

      - name: Write SARIF report
        if: always()
        run: cognity . --output-format sarif --output cognity.sarif

      - name: Upload SARIF report
        if: always()
        uses: github/codeql-action/upload-sarif@v3
        with:
          sarif_file: cognity.sarif
```

</details>

<details>
<summary><strong>GitLab Code Quality</strong></summary>

```yaml
cognity:
  image: python:3.13-slim
  script:
    - pip install cognity
    - cognity . --output-format gitlab
  artifacts:
    reports:
      codequality: cognity-results.gitlab.json
    when: always
```

</details>

<details>
<summary><strong>Pre-commit hook</strong></summary>

```yaml
repos:
  - repo: local
    hooks:
      - id: cognity
        name: cognity
        entry: cognity
        language: system
        args: [".", "--staged"]
        pass_filenames: false
```

</details>

<details>
<summary><strong>Editors</strong></summary>

Run `cognity lsp` or `cognity-lsp` from any LSP-capable editor. The server
uses the same analyzer and threshold logic as the CLI and publishes threshold
diagnostics for open files. See the
[Editor Integration guide](https://rohaquinlop.github.io/cognity/editors/) for
Neovim setup and the `[lsp]` settings.

</details>

## Supported Languages

| Language | Extensions |
| -- | -- |
| Python | `.py` |
| JavaScript | `.js`, `.mjs`, `.cjs` |
| TypeScript/TSX | `.ts`, `.tsx` |
| C | `.c` |
| C++ | `.cpp`, `.cc`, `.cxx` |

Unsupported files are skipped. If filters match nothing, Cognity reports
`No matching source files found`.

## Compatibility with Complexipy 9.0.0

Cognity is an independent multi-language tool. Cognity-native defaults are
active unless compatibility mode is selected. The `--compat complexipy` option
restores the legacy Complexipy 9.0.0 config order, report and snapshot file
names, cache directory and cache support text, and GitLab/SARIF metadata.

Compatibility inputs stay accepted in both modes: the config names
`complexipy.toml`, `.complexipy.toml`, and `pyproject.toml` under
`[tool.complexipy]`; the markers `complexipy: ignore` and `noqa: complexipy`;
the Python rule IDs; and the CLI option names and exit codes. See the
[Compatibility guide](https://rohaquinlop.github.io/cognity/compatibility/) for
the full contract and the intentional differences.

## Documentation

- [Documentation home](https://rohaquinlop.github.io/cognity/)
- [Installation](https://rohaquinlop.github.io/cognity/installation/)
- [Quick Start](https://rohaquinlop.github.io/cognity/quick-start/)
- [Configuration](https://rohaquinlop.github.io/cognity/configuration/)
- [Inline Ignores](https://rohaquinlop.github.io/cognity/ignores/)
- [Diff and Snapshots](https://rohaquinlop.github.io/cognity/diff-and-snapshots/)
- [Refactoring Rules](https://rohaquinlop.github.io/cognity/refactoring-rules/)
- [Editor Integration](https://rohaquinlop.github.io/cognity/editors/)
- [CI Integration](https://rohaquinlop.github.io/cognity/ci/)
- [CLI Options](https://rohaquinlop.github.io/cognity/cli-reference/)
- [Compatibility with Complexipy](https://rohaquinlop.github.io/cognity/compatibility/)
- [Understanding Scores](https://rohaquinlop.github.io/cognity/understanding-scores/)
- [Building and Contributing](https://rohaquinlop.github.io/cognity/development/)

## Development

Requirements: CMake 3.16 or newer, a C++23 compiler, Git, and `uv` for the
pinned clang-format and clang-tidy tools.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
scripts/check.sh all
```

`scripts/check.sh all` runs format, tests, complexity, and lint. The
documentation site builds with
`uvx --with-requirements requirements-docs.txt zensical build --strict`. See the
[development guide](https://rohaquinlop.github.io/cognity/development/) and
[AGENTS.md](AGENTS.md) for the repository rules.

## License

MIT. See [LICENSE](LICENSE).

______________________________________________________________________

<div align="center">

<sub>Inspired by the <a href="https://www.sonarsource.com/resources/cognitive-complexity/">Cognitive Complexity</a> research by G. Ann Campbell</sub><br>
<sub>Cognity is an independent project and is not affiliated with or endorsed by SonarSource</sub>

**[Documentation](https://rohaquinlop.github.io/cognity/) • [GitHub](https://github.com/rohaquinlop/cognity) • [PyPI](https://pypi.org/project/cognity/) • [npm](https://www.npmjs.com/package/cognity)**

<sub>Built by <a href="https://github.com/rohaquinlop">@rohaquinlop</a></sub>

</div>
