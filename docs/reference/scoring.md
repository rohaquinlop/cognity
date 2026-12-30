# Scoring model

Cognity implements the Cognitive Complexity metric by G. Ann Campbell. Python
scores use Complexipy 9.0.0 as the reference. JavaScript, TypeScript/TSX, C,
C++, and Rust follow the paper. One shared scorer applies the rules to every
language.

## How a score grows

The score counts control structures and adds no penalty for simple
straight-line code. A structure at nesting depth 0 costs 1. A structure nested
inside another adds its nesting depth. Repeated operators and readable
shorthand get fewer points than cyclomatic complexity would give.

Flat checks stay cheap:

```python
def classify(item):
    if item.urgent:     # +1
        return "now"
    if item.blocked:    # +1
        return "hold"
    return "queue"
# score: 2
```

Nesting raises the price of the inner branch:

```python
def classify(item):
    if item.urgent:         # +1
        if item.blocked:    # +2 (1 + nesting depth 1)
            return "hold"
    return "queue"
# score: 3
```

## Increments

- `if`, `else if`, `else`, and ternary expressions add a structural or hybrid
  increment.
- `for`, `while`, and `do while` add a structural increment.
- `switch` and all its cases add one structural increment in total.
- Each `catch` or `except` handler adds one structural increment. `try` and
  `finally` add nothing.
- Logical sequences add one increment per run of like operators, read left to
  right. A change between `and` and `or` starts a new run. Parentheses that
  group operands of the same sequence keep the run. A logical sequence nested
  inside another expression, such as `not (a and b) and c`, starts a new run.
- Recursion adds one increment per function in a recursion cycle. The cycle may
  be direct or indirect. Add it once per function, not once per call.
- `goto`, labeled `break` and `continue`, and multi-level jumps add one. Plain
  `break`, `continue`, and early `return` add nothing.
- Readable shorthand adds nothing. This includes the method declaration itself
  and null-coalescing operators.

## Nesting

- These structures add a nesting penalty when nested: `if`, ternary, `switch`,
  `for`, `while`, `do while`, `catch` and `except` handlers, and nested
  method-like structures such as lambdas and nested functions.
- `else if` and `else` add 1 with no nesting penalty of their own. Their bodies
  raise nesting by one.
- `try` and `finally` do not raise nesting. `catch` does.
- Switch body statements are nested under the switch. Case labels are not
  separate structural increments.
- Nested methods, lambdas, and function-like nodes add no entry cost, but raise
  nesting for their bodies.

## Language exceptions

- JavaScript declarative outer functions: an outer function used only as a
  namespace does not add nesting to nested functions.
- Python decorators: a narrow decorator shape does not add nesting to the
  nested function.

## Rust mapping

- `if`, `match`, `while`, `loop`, and `for` are expressions. They score like
  their statement forms.
- `loop` counts as `while`.
- A `match` guard adds expression cost only, like a switch case label.
- `let ... else` counts as `else`, and its block raises nesting.
- Closures and `async`/`gen` blocks raise nesting for their bodies. `unsafe`,
  `const`, and `try` blocks are plain blocks.
- `let` chain `&&` operands join the same logical sequence as other `&&` runs.
- `?`, macros, attributes, generics, patterns, and type syntax add nothing.
- Labeled `break` and `continue` add one. Plain `break`, `continue`, and
  `return` add nothing.
- Function names qualify as `Type::method`, `Trait::method` for trait default
  methods, and `mod::fn`.
- Top-level and module `const`/`static` values score in module scope.
  Associated constants and enum discriminants score only with `--check-script`.

## Module scope and threshold

The default report lists functions only. `--check-script` includes module scope
and the `<module>` row. Report line numbers are one-based.

The default threshold is 15. Functions strictly above the threshold fail. The
language server publishes the same threshold as a warning. See
[Settings](../run/settings.md) for `max-complexity-allowed` and
[Complexipy parity](../integrate/complexipy.md) for the Python reference.
