# Cognity

<div align="center">
  <img src="img/cognity_icon.svg" alt="Cognity" width="120" height="120">

  <p><em>Cognitive complexity analysis for Python, JavaScript, TypeScript, C, and C++.</em></p>

  <p>
    <a href="https://pypi.org/project/cognity/"><img src="https://img.shields.io/pypi/v/cognity?color=blue&style=flat-square" alt="PyPI"></a>
    <a href="https://www.npmjs.com/package/cognity"><img src="https://img.shields.io/npm/v/cognity?color=blue&style=flat-square" alt="npm"></a>
    <a href="https://github.com/rohaquinlop/cognity/blob/main/LICENSE"><img src="https://img.shields.io/github/license/rohaquinlop/cognity?style=flat-square" alt="License"></a>
    <a href="https://github.com/rohaquinlop/cognity/actions/workflows/ci.yml"><img src="https://github.com/rohaquinlop/cognity/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
  </p>
</div>

Cognity is a native multi-language tool that measures cognitive complexity. It
uses Tree-sitter to parse source files, reports a score for each function, and
helps you keep reviews focused on the code that is hardest to read. The
Python scoring reference is Complexipy 9.0.0. Other languages follow the
Cognitive Complexity paper by G. Ann Campbell.

## Installation

=== "uv tool"

    ```bash
    uv tool install cognity
    ```

=== "pip"

    ```bash
    pip install cognity
    ```

=== "npm"

    ```bash
    npm install -g cognity
    ```

=== "curl installer"

    ```bash
    curl -fsSL https://raw.githubusercontent.com/rohaquinlop/cognity/main/scripts/install.sh | sh
    ```

=== "From source"

    ```bash
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build -j
    ```

Each channel installs both `cognity` and `cognity-lsp`. See
[Installation](installation.md) for the platform matrix and installer options.

## What is Cognitive Complexity?

> Cognitive complexity measures how hard a function's control flow is to follow.
> Use it to keep code easy to review and change, whether a person or an AI
> agent wrote it.

These two functions have the same cyclomatic complexity, 4. Their cognitive
complexity is different:

=== "Flat: score 3"

    ```python
    def example1(a, b, c):
        if a:        # +1
            return 1
        if b:        # +1
            return 2
        if c:        # +1
            return 3
        return 4
    ```

=== "Nested: score 6"

    ```python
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
metric by G. Ann Campbell. See [Understanding Scores](understanding-scores.md)
for the full rule set.

## Quick Start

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

## Features

- **Cognitive complexity scores** that follow G. Ann Campbell's paper for
  Python, JavaScript, TypeScript/TSX, C, and C++.
- **Python parity with Complexipy 9.0.0**, including an opt-in
  `--compat complexipy` profile. See
  [Compatibility with Complexipy](compatibility.md).
- **Gate only what a change makes worse**: `--diff` and `--staged` compare
  each function with a git reference. `--diff-only` shows the same report
  without the gate. See [Diff and Snapshots](diff-and-snapshots.md).
- **Snapshot baselines**: record the current state of an existing codebase,
  then fail only on new or worse functions.
- **Refactor suggestions and `--fix`**: rules such as guard clauses, extract
  helper, and extract predicate, with safe automatic fixes. See
  [Refactoring Rules](refactoring-rules.md).
- **Output formats**: JSON, CSV, SARIF for GitHub code scanning, and GitLab
  Code Quality. See [CI Integration](ci.md).
- **Inline ignores**: `cognity: ignore` markers, rule-specific suppression,
  and stale marker reporting. See [Inline Ignores](ignores.md).
- **Language server**: threshold diagnostics in any LSP-capable editor. See
  [Editor Integration](editors.md).
- **Configuration file**: `cognity.toml` with a compatibility contract for
  `complexipy.toml` and `pyproject.toml`. See [Configuration](configuration.md).

## Learn More

- [Installation](installation.md): every install channel and the platform matrix
- [Quick Start](quick-start.md): the basic CLI workflow and output formats
- [Configuration](configuration.md): config search order, keys, and sections
- [Inline Ignores](ignores.md): markers, rule filters, and stale reports
- [Diff and Snapshots](diff-and-snapshots.md): diff gates, snapshots, and the cache
- [Refactoring Rules](refactoring-rules.md): the rules behind `--suggest-refactors`
- [Editor Integration](editors.md): the language server and editor setup
- [CI Integration](ci.md): exit codes, SARIF, GitLab, and pipeline examples
- [CLI Options](cli-reference.md): every CLI flag
- [Compatibility with Complexipy](compatibility.md): the Complexipy 9.0.0 contract
- [Understanding Scores](understanding-scores.md): how scores are calculated
- [Building and Contributing](development.md): build, test, and check commands

______________________________________________________________________

<div align="center">

<sub>Inspired by the <a href="https://www.sonarsource.com/resources/cognitive-complexity/">Cognitive Complexity</a> research by G. Ann Campbell</sub><br>
<sub>Cognity is an independent project and is not affiliated with or endorsed by SonarSource</sub>

**[GitHub](https://github.com/rohaquinlop/cognity) • [PyPI](https://pypi.org/project/cognity/) • [npm](https://www.npmjs.com/package/cognity)**

</div>
