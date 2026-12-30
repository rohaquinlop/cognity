# Scoring rules and reference behavior

Load this file before changing scoring, a builder, or an expected score.

## Reference order

1. For Python, Complexipy 9.0.0 is authoritative. Confirm the version with
   `complexipy --version` or `uvx complexipy@9.0.0 --version`.
2. For other languages, the Cognitive Complexity paper is authoritative.
3. Settled issue decisions constrain implementation. Read the linked issue
   before coding. Do not reopen a settled decision without the user.

Useful oracle commands for Python:

```bash
complexipy <file.py> --plain --ignore-complexity
complexipy <file.py> --output-format json --output -
uvx complexipy@9.0.0 <file.py> --plain --ignore-complexity
```

When `--plain` omits a function because of an ignore marker, add
`--no-ignore`. Use the same flags for Cognity and Complexipy when comparing.
`--check-script` includes the `<module>` row. Check the version before
trusting a result: an older Python package can be installed next to a newer
CLI binary.

## Paper rules

Increments:

- `if`, `else if`, `else`, ternary: structural or hybrid increment.
- `for`, `while`, `do while`: structural increment.
- `switch` and all its cases: one structural increment total.
- Each `catch` / `except` handler: one structural increment. `try` and
  `finally` add nothing.
- Logical operator sequences: one increment per run of like operators.
  Read left to right. A change between `and` and `or` starts a new run.
  Parentheses and `not` start a new expression for this rule.
- Recursion: one increment per function in a recursion cycle. The cycle can
  be direct or indirect. Add it once per function, not once per recursive
  call.
- Jumps: `goto`, labeled `break` / `continue`, and multi-level jumps add one.
  Plain `break`, `continue`, and early `return` add nothing.
- Ignore shorthand: method declaration itself, null-coalescing operators,
  and structures that only shorten readable code add nothing.

Nesting:

- These structures add a nesting penalty when nested: `if`, ternary,
  `switch`, `for`, `while`, `do while`, `catch`, and nested method-like
  structures such as lambdas and nested functions.
- `else if` and `else` get +1 with no nesting penalty of their own. Their
  bodies raise nesting by one.
- `try` and `finally` do not raise nesting. `catch` does.
- Switch body statements are nested under the switch. Case labels are not
  separate structural increments.
- Nested methods, lambdas, and function-like nodes add no structural entry
  cost, but raise nesting for their bodies.

Paper exceptions:

- JavaScript declarative outer functions: an outer function used only as a
  declarative namespace does not add nesting to nested functions. Appendix A
  is tracked in #36.
- Python decorators: a narrow decorator shape does not add nesting to the
  nested function. See the existing Python tests and `build_function_body`.
- COBOL's missing `else if` is not relevant to current languages.

## Implementation mapping

- `GSGNodeKind` defines `If`, `ElseIf`, `Else`, `For`, `While`, `DoWhile`,
  `Switch`, `Case`, `Ternary`, `Try`, `Catch`, `Except`, `Jump`, `Function`,
  `Header`, and related nodes.
- `compute_cognitive_complexity_gsg` applies the rule switch and nesting.
  Read the full switch before adding a node kind.
- `addl_cost` carries expression costs such as boolean sequences. It adds to
  the node score. It does not change nesting.
- `StmtBuilderBase` and `ExprBuilderBase` handle shared tree-sitter shapes.
  Language builders override only real differences.
- `SourceLoc` rows are zero-based. Output displays line numbers as one-based.
- Recursion is attached to a function by its source range. Nested definitions
  belong to the containing function. Per-language resolvers decide which call
  names resolve in the same file.

## Settled decisions not yet in code

Read the issue for the full text. These decisions are constraints:

- #40 scope model: module, class, and function scopes. Function bodies start
  at nesting 0. Definition headers score in the enclosing scope. Top-level
  class body code scores in module scope only with `--check-script`. Python
  matches Complexipy 9.0.0 exactly.
- #41 ignore markers: canonical `cognity: ignore`; compatibility aliases
  `complexipy: ignore` and `noqa: complexipy`. Use the language comment
  syntax. Whole-function suppression comes first.
- #44 preprocessor scope: score non-guard conditionals that enclose a
  function. Exclude standard include guards and `#pragma once`. Inner
  conditionals inside guarded headers still score.
- #47 output schema: match Complexipy 9.0.0 JSON and CSV directly.

## Rules for non-Python languages

- There is no Complexipy oracle for non-Python languages. Apply the paper
  rules to the language's constructs and document the mapping in the issue or
  PR.
- Do not copy Python syntax rules into another language. Check the grammar
  node and field names in `node-types.json` or the tree-sitter grammar source.
- Keep language-specific exceptions narrow. JavaScript declarative functions
  are in #36. TypeScript decorators and class fields are in #40. C++
  constructor initializers and function-try-blocks are in #45. C/C++
  preprocessor scope is in #44.
- Add a rule fixture function for every new scored construct. Check nested
  and non-nested cases when nesting changes.
- If a language cannot express a paper construct, do not invent an increment
  for a similar-looking node. Record the decision in the issue.

## Rust mapping decisions

- `loop` maps to `While`.
- `let ... else` emits `Else` (+1, body nesting +1).
- `async` and `gen` blocks act like closures for nesting. `unsafe`, `const`,
  and `try` blocks are plain blocks.
- Match guards count as case headers (expression cost only).
- Labeled `break` and `continue` emit `Jump`. Plain jumps and `return` score 0.
- Top-level and `mod` `const`/`static` values score always. Impl and trait
  associated constants and enum discriminants need `--check-script`.
- Function names qualify as `Type::method`, `Trait::method` for trait default
  methods, and `mod::fn`.
- `let_chain` `&&` operands join the same boolean sequence as other `&&`.
- `?`, macros, attributes, generics, patterns, and type syntax add nothing.
