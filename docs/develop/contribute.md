# Contribute

## Requirements

- CMake 3.20 or newer (`uv tool install cmake` if your system CMake is older)
- A C++23 compiler
- Git
- `uv` for the pinned clang-format and clang-tidy tools

The first CMake configure fetches the Tree-sitter grammars from GitHub, so it
needs network access.

## Build and check

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

`bash scripts/build.sh` runs the same build and adds
`-DFETCHCONTENT_UPDATES_DISCONNECTED=ON`, clearing a cached
`FETCHCONTENT_FULLY_DISCONNECTED`; pass `--fetch off` for a fully disconnected
configure. `scripts/check.sh` passes the same flags, and configures fully
disconnected when `FETCHCONTENT_CACHE_HIT=true`. Run the binary with
`build/cognity <paths> [-l py,js] [-mx N]`.

`scripts/check.sh` configures the check build with `COGNITY_WERROR=ON`, so
compiler warnings fail the build. See `AGENTS.md` for the manual override
and the per-compiler warning flags.

Use one entrypoint for local checks and CI:

```bash
scripts/check.sh all
```

| Command | What it does |
| -- | -- |
| `scripts/check.sh format` | clang-format check on `src/`, `include/`, and `tests/` |
| `scripts/check.sh format-fix` | Apply clang-format to the same files |
| `scripts/check.sh build` | Configure and build in `build/check` (Debug) |
| `scripts/check.sh test` | Build and run `ctest` |
| `scripts/check.sh complexity` | Fail when any function exceeds 15 |
| `scripts/check.sh lint` | clang-tidy on changed lines against `origin/main` |
| `scripts/check.sh all` | Format, test, complexity, and lint |

Exit codes: `0` pass, `1` failed check, `2` usage error, `3` environment
problem such as a missing tool or an unresolvable lint base.

## Code layout

```text
file -> sourcing (language, ignore files, excludes)
     -> tree-sitter parse
     -> per-language builder (src/builders/*) -> GSG (include/gsg.h)
     -> compute_cognitive_complexity_gsg (src/cognitive_complexity.cpp)
     -> output (text / JSON / CSV / SARIF / GitLab)
```

- `include/gsg.h` defines `GSGNodeKind`, `GSGNode`, `Language`, `SourceLoc`,
  and `IBuilder`.
- `src/builders/gsg_builder_base.cpp` holds shared expression and statement
  rules driven by per-language specs.
- `src/builders/python_gsg_builder.cpp`, `javascript_gsg_builder.cpp`,
  `c_gsg_builder.cpp`, and `rust_gsg_builder.cpp` hold language special cases.
- `src/builders/*_recursion.cpp` and `src/recursion.cpp` resolve recursion
  cycles per language.
- `src/cognitive_complexity.cpp` holds the shared scoring rules.
- `src/languages.cpp` is the single language registry.
- `src/sourcing.cpp`, `src/gitignore.cpp`, and `src/markers.cpp` own file
  discovery, ignores, and markers.
- `src/analysis_runner.cpp` runs per-file analysis on a worker pool.
- `src/config.cpp`, `src/config_toml.cpp`, `src/cli_arguments.cpp`,
  `src/main.cpp`, and `src/main_fix.cpp` own config, CLI, and the fix session.
- `src/rules/python_rules.cpp`, `src/rules/python_text.cpp`, and
  `src/refactor_rules.cpp` own refactor plans and Python rule helpers.
- `src/fix_engine.cpp`, `src/file_operations.cpp`, `src/snapshot.cpp`, and
  `src/cache.cpp` own fix application, file writes, snapshots, and the cache.
- `src/diff.cpp`, `src/diff_process.cpp`, `src/diff_git.cpp`,
  `src/diff_bodies.cpp`, and `src/diff_format.cpp` own diff mode.
- `src/output.cpp` and `src/console.cpp` own output formatting.
- `src/lsp_server.cpp` and `src/lsp_main.cpp` own the language server.
- `.agents/context/architecture.md` holds the file ownership table.

## Rules for changes

- Read `AGENTS.md`, `.agents/context/`, and `.agents/context/docs.md` before
  changing scoring, builders, tests, or docs.
- Put language-independent scoring rules in `src/cognitive_complexity.cpp`
  first. Change a builder only when a language emits different GSG nodes.
- Python expected values come from Complexipy 9.0.0. The scoring algorithm is
  language-independent.
- Never edit a fixture to make a test pass. Change an expected value only when
  the scoring rule changes on purpose.
- Run `scripts/check.sh all` before reporting work as done. It must exit 0.
- Do not hand-format C or C++. Run `scripts/check.sh format-fix` after edits.
- Use relative includes such as `"../include/x.h"`.
- CI builds on Linux, macOS, and Windows with MSVC. Avoid POSIX-only APIs and
  compiler-specific extensions.

## Documentation site

The site uses Zensical with the `modern` theme variant. The configuration is
`zensical.toml`. Python 3.11 or newer is required. Run the docs commands from
the repository root.

```bash
# Local preview
uvx --with-requirements requirements-docs.txt zensical serve

# Strict build, the same as CI
uvx --with-requirements requirements-docs.txt zensical build --strict
```

Pages live under `docs/`. `docs/changelog.md` includes the repo-root
`CHANGELOG.md` with `--8<--`; edit `CHANGELOG.md`, not the stub. GitHub Pages
deploys on pushes to `main`. When you move a page, add a redirect in
`[project.plugins.redirects.redirect_maps]`. Follow `.agents/context/docs.md`
for voice and structure rules.

## Pull requests

- Use a Conventional Commits title such as `feat(cli): add an option` or
  `fix(scoring): correct a nested switch score`.
- Describe what changed and why.
- Add a `CHANGELOG.md` entry under `Unreleased` for user-visible changes,
  matching the `### Added`/`### Changed`/`### Fixed` subsections and ending
  each entry with a `(#<issue>, ...)` reference group for linked issues; omit
  the group when there is no linked issue. Skip internal-only changes.
- Confirm `scripts/check.sh all` passes.
