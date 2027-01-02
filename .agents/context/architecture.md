# Architecture and ownership

Load this file before changing shared code, adding a language, or assigning a
task to a builder or test agent.

## Data flow

```
Per-file analysis after sourcing, driven by the analysis_runner.cpp worker pool:
file path
  → sourcing.cpp: extension filter, ignore files, excludes
  → languages.cpp: pick grammar and builder
  → tree-sitter parse
  → builder (src/builders/*): tree-sitter nodes → GSG
  → cognitive_complexity.cpp: GSG → per-function score and line costs
  → recursion resolver: same-file cycles → +1 per function in a cycle
  → output.cpp: text, JSON, CSV, SARIF, or GitLab (after the runner merges results)
```

`analysis_runner.cpp` runs per-file loading, decoding, scoring, rule plans,
`collect_ignores`, and `attach_plans` across a worker thread pool. Errors merge
in file order.

The GSG is the contract between builders and scoring. A builder maps syntax
to `GSGNode` values. `compute_cognitive_complexity_gsg` applies increments and
nesting without knowing the source language.

## File ownership

| Area | Primary files | Notes |
|---|---|---|
| GSG and language enum | `include/gsg.h` | `GSGNodeKind`, `GSGNode`, `Language`, `IBuilder` |
| Shared scoring | `src/cognitive_complexity.cpp`, `include/cognitive_complexity.h` | Language-independent increments, nesting, recursion attachment |
| Shared expression rules | `src/builders/gsg_builder_base.cpp`, `include/builders/gsg_builder_base.h` | Boolean sequences, parentheses, expression walking |
| Shared statement rules | same base files | If/else-if, loops, switch, try/catch, ternary, jumps |
| Python builder | `src/builders/python_gsg_builder.cpp`, `.h` | Python uses `ExprBuilderBase`, not `StmtBuilderBase` |
| JavaScript and TypeScript builder | `src/builders/javascript_gsg_builder.cpp`, `.h` | JS and TS/TSX share one builder |
| C and C++ builder | `src/builders/c_gsg_builder.cpp`, `.h` | `CLikeGSGBuilder(bool cpp)` |
| Rust builder | `src/builders/rust_gsg_builder.cpp`, `.h` | `RustGSGBuilder` |
| Tree-sitter node helpers | `include/builders/ts_node_helpers.h`, `include/ts_handles.h` | Shared field, type, and slice accessors; RAII parser and tree handles |
| Recursion graph | `src/recursion.cpp`, `include/recursion.h` | Tarjan SCC, one increment per recursive definition |
| Language recursion | `src/builders/python_recursion.cpp`, `javascript_recursion.cpp`, `c_recursion.cpp`, `rust_recursion.cpp` | Per-language name and scope resolution |
| Language registry | `src/languages.cpp`, `include/languages.h` | One entry per `Language`; `static_assert` requires completeness |
| Sourcing and ignores | `src/sourcing.cpp`, `src/gitignore.cpp`, `include/sourcing.h`, `include/gitignore.h`, `include/ignore_stack_cache.h`, `include/path_utils.h` | Paths, `.gitignore`, excludes, diff ignore stacks, path normalization |
| Ignore markers | `src/markers.cpp`, `include/markers.h` | Marker grammar, comment stripping, rule lists |
| CLI and config | `src/cli_arguments.cpp`, `src/config.cpp`, `src/config_toml.cpp`, `src/main.cpp`, `src/main_fix.cpp`, `include/cli_arguments.h`, `include/cli_helpers.h`, `include/config.h`, `include/config_internal.h`, `include/main_internal.h` | Flags, `cognity.toml`, fix session, exit codes |
| Analysis runner | `src/analysis_runner.cpp`, `include/analysis_runner.h` | Worker pool, per-file analysis, error reporting |
| Cache | `src/cache.cpp`, `include/cache.h`, `include/cache_store.h` | Function cache store and prune limits |
| Output | `src/output.cpp`, `src/console.cpp`, `include/output.h` | Table, JSON, CSV, SARIF, GitLab; escaping and sorting |
| Compatibility contract | `include/compatibility.h` | Complexipy 9.0.0 identifiers, cognity-native names, and the build version guard |
| Function identity | `include/function_identity.h` | Per-function keys for diff and cache matching |
| Diff | `src/diff.cpp`, `src/diff_process.cpp`, `src/diff_git.cpp`, `src/diff_bodies.cpp`, `src/diff_format.cpp`, `include/diff.h`, `include/diff_internal.h` | Process runs, git parsing and coverage, marker matching, diff verdicts, reports |
| Python rules | `src/rules/python_rules.cpp`, `src/rules/python_text.cpp`, `include/rules/python_rules.h`, `include/python_text_internal.h` | Python refactor plans, region metadata, condition text helpers |
| Refactor plans | `src/refactor_rules.cpp`, `include/refactor_rules.h` | `RefactorPlan`, per-language plan dispatch |
| Fix engine and writes | `src/fix_engine.cpp`, `src/file_operations.cpp`, `src/snapshot.cpp`, `include/fix_engine.h`, `include/file_operations.h`, `include/snapshot.h` | Fix application, atomic file writes, snapshots |
| Language server | `src/lsp_server.cpp`, `src/lsp_main.cpp`, `include/lsp_server.h` | LSP entry point, document sync, diagnostics |
| Tests | `tests/test_*.cpp`, `tests/test_harness.h`, `tests/*.cmake`, `tests/src/<lang>/` | Shared harness, fixture totals, rule maps, coverage gate |
| Build | `CMakeLists.txt`, `cmake/source_lists.cmake`, `.clang-format`, `.clang-tidy` | Pinned grammars, targets, coverage macros, source-list guard |

## Invariants

- The scoring algorithm is language-independent. Change
  `compute_cognitive_complexity_gsg` first when a rule changes. Change a
  builder only when the language must emit a different GSG.
- Do not encode nesting in `addl_cost` unless the existing GSG rule for that
  node uses `addl_cost` for expression cost. Missing constructs need GSG nodes.
- `GSGNodeKind::Header` keeps the enclosing nesting level while still carrying
  header expression cost. Check `count_children` in
  `src/cognitive_complexity.cpp` before adding a header-like node.
- Test fixtures under `tests/src/` are analyzer inputs. They are never
  formatted and never edited to make a test pass.
- `src/languages.cpp` is the only language registry. Every `Language` value
  needs tokens, extensions, comment types, a grammar, and a builder. Comment
  types come from `LanguageInfo::comment_types` (spelled out in every registry
  entry) and must match `IBuilder::comment_types()`, whose base implementation
  returns `kDefaultCommentTypes`. The registry tests enforce that match.
- `IBuilder::comment_types()` must return a view over static-duration storage;
  see the contract in `include/gsg.h`.
- New language checklist:
  - Add `Language` value in `include/gsg.h` and a full entry in
    `src/languages.cpp`.
  - Fetch the pinned grammar in `CMakeLists.txt` and add its library target.
  - Add a builder and a recursion resolver.
  - Add `tests/src/<lang>/` fixtures and test tables.
  - Add `COGNITY_NODE_TYPES_*` and a `coverage_cases()` row. The gate expands
    `statement` supertypes plus `extra_types` and `extra_prefixes` from
    `node-types.json`. Add clause and expression cases to `construct_cases()`.
  - Add tokens, extensions, and comment types to the registry tests.
- New C or C++ source file: put it in a shared list when more than one target
  needs it. `COGNITY_CORE_SOURCES` (`cognity_core`) serves all three
  executables, `COGNITY_RUNTIME_SOURCES` (`cognity_runtime`) serves `cognity`
  and `cognity_tests`, and `COGNITY_LSP_SERVER_SOURCES` (`cognity_lsp_server`)
  serves `cognity` and `cognity_lsp`. A file one target needs goes in that
  target's own list. Configure fails when a source appears in two lists, or
  when a file under `src/` appears in none; `cmake/source_lists.cmake` names
  the enforced suffixes and `tests/source_lists.cmake` covers the guard.
- `include/cli_helpers.h` calls `report::escape_controls`, which lives in
  `src/output.cpp`, a member of `COGNITY_CORE_SOURCES`.
- Includes use relative paths such as `"../include/x.h"`.
- CI targets Linux, macOS, and Windows (MSVC). Avoid POSIX-only APIs and
  compiler-specific extensions.
- Do not change ignore matching or path normalization without reading the
  current tests.

## Open work

Run `gh issue list --state open` before planning work. Issue state changes.
Read settled decisions in the issue bodies before implementing.
