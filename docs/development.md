# Building and Contributing

## Requirements

- CMake 3.16 or newer
- A C++23 compiler
- Git
- `uv` for the pinned clang-format and clang-tidy tools

CMake fetches the Tree-sitter grammars from GitHub on the first configure, so
that step needs network access.

## Build

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

You can also run `bash scripts/build.sh`. The binary is at `build/cognity`.
Run it with `build/cognity <paths> [-l py,js] [-mx N]`.

## Checks

Cognity uses one check entrypoint for local checks and CI:

```bash
scripts/check.sh all
```

| Command | What it does |
| -- | -- |
| `scripts/check.sh format` | clang-format check on `src/`, `include/`, and `tests/` |
| `scripts/check.sh format-fix` | Apply clang-format to the same files |
| `scripts/check.sh build` | Configure and build in `build/check` (Debug) |
| `scripts/check.sh test` | Build and run `ctest` |
| `scripts/check.sh complexity` | Report functions above complexity 15 and fail when any function exceeds 15 |
| `scripts/check.sh lint` | clang-tidy on lines changed against the merge-base with `origin/main` |
| `scripts/check.sh all` | Format, test, complexity, and lint |

Exit codes are `0` for a pass, `1` for a failed check, `2` for a usage error,
and `3` for an environment problem such as a missing tool or an unresolvable
lint base.

## Architecture

```text
file -> sourcing (language by extension, ignore files, excludes)
     -> tree-sitter parse
     -> per-language builder (src/builders/*) -> GSG (include/gsg.h)
     -> compute_cognitive_complexity_gsg (src/cognitive_complexity.cpp)
     -> output (text / JSON / CSV / SARIF / GitLab)
```

- `include/gsg.h` defines `GSGNodeKind`, `GSGNode`, `Language`, `SourceLoc`,
  and `IBuilder`.
- `src/builders/gsg_builder_base.cpp` holds the shared expression and
  statement rules driven by per-language specs.
- `src/builders/python_gsg_builder.cpp`, `javascript_gsg_builder.cpp`, and
  `c_gsg_builder.cpp` hold language special cases.
- `src/cognitive_complexity.cpp` holds the language-independent scoring rules.
- `src/languages.cpp` is the single language registry.
- `src/sourcing.cpp`, `src/gitignore.cpp`, `src/config.cpp`,
  `src/cli_arguments.cpp`, and `src/output.cpp` own file discovery, config,
  CLI, and output.

## Contribution rules

- Read `AGENTS.md` and the context packs in `.agents/context/` before changing
  scoring, builders, or tests.
- Put language-independent scoring rules in `src/cognitive_complexity.cpp`
  first. Change a builder only when a language emits different GSG nodes.
- Python expected values come from Complexipy 9.0.0. The scoring algorithm is
  language-independent.
- Never edit a fixture to make a test pass. Change an expected value only when
  the scoring rule changes on purpose.
- Run `scripts/check.sh all` before reporting work as done. The check must exit
  0.
- Do not hand-format C or C++ source. Run `scripts/check.sh format-fix` after
  C/C++ edits.
- Use relative includes such as `"../include/x.h"`.
- CI builds and tests on Linux, macOS, and Windows with MSVC. Avoid POSIX-only
  APIs and compiler-specific extensions.

## Documentation site

The documentation site uses Zensical with the `modern` theme variant. The
configuration is in `mkdocs.yml`. Python 3.11 or newer is required.

```bash
# Live preview
uvx --with-requirements requirements-docs.txt zensical serve

# Strict build, the same as CI
uvx --with-requirements requirements-docs.txt zensical build --strict
```

The pages live under `docs/`. The CI workflow deploys the site to GitHub Pages
on pushes to `main`. Keep internal notes out of the published site.

## Pull requests

- Use a Conventional Commits title such as `feat(cli): add an option` or
  `fix(scoring): correct a nested switch score`.
- Describe what changed and why.
- Confirm that `scripts/check.sh all` passes.
