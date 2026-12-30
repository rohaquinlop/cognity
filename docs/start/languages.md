# Languages

Cognity parses source with Tree-sitter and scores functions with one shared
scoring algorithm. Every supported language uses the same function identity and
threshold rules.

| Language | Extensions |
| -- | -- |
| Python | `.py` |
| JavaScript | `.js`, `.mjs`, `.cjs` |
| TypeScript/TSX | `.ts`, `.tsx` |
| C | `.c` |
| C++ | `.cpp`, `.cc`, `.cxx` |
| Rust | `.rs` |

Files with other extensions are skipped. When filters match no files, Cognity
prints `No matching source files found`.

## What gets scored

The default report lists functions. Module-level code is not a row unless you
pass `--check-script`, which includes module scope and a `<module>` row.

Line numbers in reports are one-based. Ignore markers follow each language's
comment syntax: `#` for Python, and `//` or `/* */` for JavaScript,
TypeScript, C, C++, and Rust.

## Language differences

The shared scorer applies the paper rules to every language. Two paper
exceptions are handled in the parsers:

- JavaScript declarative outer functions: an outer function used only as a
  namespace does not add nesting to nested functions.
- Python decorators: a narrow decorator shape does not add nesting to the
  nested function.

The language server uses the same defaults for every language: threshold 15,
diagnostics on, range `name`, workspace diagnostics off. See
[Editor integration](../integrate/editors.md).

Python scores follow Complexipy 9.0.0. The other languages follow the Cognitive
Complexity paper. See [Scoring model](../reference/scoring.md) and
[Complexipy parity](../integrate/complexipy.md).
