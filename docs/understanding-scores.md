# Understanding Scores

Cognity implements the
[Cognitive Complexity](https://www.sonarsource.com/resources/cognitive-complexity/)
metric by G. Ann Campbell. The Python scoring reference is Complexipy 9.0.0.
For JavaScript, TypeScript/TSX, C, and C++, the Cognitive Complexity paper is
the reference.

## What the score measures

Cognitive complexity measures how hard a function's control flow is to follow.
Cyclomatic complexity counts paths. Cognitive complexity adds nesting penalties
and ignores shorthand that makes code easier to read.

These functions have the same cyclomatic complexity, 4. Their cognitive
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
the score.

## Increments

- `if`, `else if`, `else`, and ternary operators add a structural or hybrid
  increment.
- `for`, `while`, and `do while` add a structural increment.
- `switch` and all its cases add one structural increment in total.
- Each `catch` or `except` handler adds one structural increment. `try` and
  `finally` add nothing.
- Logical operator sequences add one increment per run of like operators. Read
  left to right. A change between `and` and `or` starts a new run. Parentheses
  that group operands of the same sequence keep the run. A logical sequence
  nested inside another expression, such as `not (a and b) and c`, starts a new
  run.
- Recursion adds one increment per function in a recursion cycle. The cycle can
  be direct or indirect. Add it once per function, not once per recursive call.
- `goto`, labeled `break` and `continue`, and multi-level jumps add one. Plain
  `break`, `continue`, and early `return` add nothing.
- Shorthand that makes code easier to read adds nothing. This includes the
  method declaration itself and null-coalescing operators.

## Nesting

- These structures add a nesting penalty when nested: `if`, ternary, `switch`,
  `for`, `while`, `do while`, `catch` and `except` handlers, and nested
  method-like structures such as lambdas and nested functions.
- `else if` and `else` get +1 with no nesting penalty of their own. Their
  bodies raise nesting by one.
- `try` and `finally` do not raise nesting. `catch` does.
- Switch body statements are nested under the switch. Case labels are not
  separate structural increments.
- Nested methods, lambdas, and function-like nodes add no structural entry
  cost, but raise nesting for their bodies.

## Language notes

The scoring algorithm is language-independent. Parsers emit the same control
structure nodes for every language, and a shared scorer applies the rules
above. Two paper exceptions are handled per language:

- JavaScript declarative outer functions: an outer function used only as a
  declarative namespace does not add nesting to nested functions.
- Python decorators: a narrow decorator shape does not add nesting to the
  nested function.

## Module scope

By default, Cognity reports functions only. `--check-script` includes module
scope and the `<module>` row. The report labels line numbers as one-based.

## Threshold

The default threshold is 15. Functions strictly above the threshold fail the
run. The language server publishes the same threshold as a warning. See
[Configuration](configuration.md) for `max-complexity-allowed` and
[Compatibility with Complexipy](compatibility.md) for the Python reference
contract.
