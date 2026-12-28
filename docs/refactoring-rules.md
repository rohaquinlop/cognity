# Cognity Refactoring Rules

Cognity provides refactoring plans for Python functions. Each rule has a
stable ID, a name, a category, an applicability value, a description, and a
short explanation. The rule registry and plan model are language-neutral, but
Python is the only registered rule provider now. Rule flags are inert on other
languages.

Rule documentation uses
`https://github.com/rohaquinlop/cognity/blob/main/docs/refactoring-rules.md`
plus the anchor for each rule. The anchor for each rule is listed in its
section below. Rule documentation URLs stay in the Cognity documentation in
both default and `--compat complexipy` modes.

## Using Rules

- `--suggest-refactors` shows plans in text and JSON output.
- `--select` and `--ignore` accept rule IDs or the groups `complexity` and
  `readability`, case-insensitively.
- `--ignore` wins over `--select`.
- `--explain <RULE>` prints rule metadata. Unknown IDs exit 1 and list valid
  rule IDs.
- `--fix` applies only safe, spliceable suggestions to functions above the
  threshold. It rechecks the threshold after each pass and preserves the
  declared encoding and source syntax.
- `--dry-run` prints the planned diff without writing files and implies
  `--suggest-refactors`.
- Bracketed inline markers such as `# cognity: ignore[C007]` and the
  compatibility form `# complexipy: ignore[C007]` suppress specific rule IDs
  only. Both markers stay accepted in default and `--compat complexipy` modes.

Applicability values are `MachineApplicable`, `Informational`, and
`MaybeIncorrect`. A `MachineApplicable` rule can provide a safe automatic fix
when its spliceable suggestion is available. An `Informational` rule gives
guidance for manual changes.

## Rule Summary

| ID | Name | Category | Applicability | Description |
|---|---|---|---|---|
| [C001](#c001-flatten-nested-conditions) | `flatten_condition` | Complexity | Informational | Flatten nested condition blocks by using guard clauses with early returns |
| [C002](#c002-loop-guards) | `loop_guards` | Complexity | MachineApplicable | Use continue guards at the top of loops to reduce nesting |
| [C003](#c003-extract-helper-function) | `extract_helper` | Complexity | Informational | Extract complex code blocks into separate helper functions |
| [C004](#c004-split-dispatcher) | `split_dispatcher` | Complexity | Informational | Split long elif chains into separate handlers |
| [C005](#c005-extract-predicate) | `extract_predicate` | Readability | MachineApplicable | Extract complex boolean conditions into named predicate functions |
| [C011](#c011-flatten-tryexcept) | `flatten_try` | Complexity | Informational | Flatten nested try/except blocks by combining or restructuring |
| [C007](#c007-collapsible-if) | `collapsible_if` | Readability | MachineApplicable | Merge nested if statements into a single if with combined conditions |

## C001: Flatten nested conditions

<a id="c001-flatten-nested-conditions"></a>

- Rule ID: `C001`
- Name: `flatten_condition`
- Category: `Complexity`
- Applicability: `Informational`
- Description: Flatten nested condition blocks by using guard clauses with
  early returns.

Cognity reports this rule for nested `if` regions at nesting depth 2 or more
with a total region complexity of 4 or more. The plan estimates a reduction
from the removed nesting. It recommends inverting the outer condition and
exiting early with `return`, or with `continue` or `break` inside a loop. This
rule gives manual guidance and does not auto-fix.

## C002: Loop guards

<a id="c002-loop-guards"></a>

- Rule ID: `C002`
- Name: `loop_guards`
- Category: `Complexity`
- Applicability: `MachineApplicable`
- Description: Use continue guards at the top of loops to reduce nesting.

Cognity reports this rule for loop regions with total complexity 5 or more
that contain nested `if` blocks without `else` branches. The plan adds
`if not <condition>: continue` guards at the top of the loop body and dedents
the remaining logic. Cognity offers a safe, spliceable suggestion when the
rewrite is safe. If later loop statements restrict the guard or the rewrite is
not safe, the plan gives manual help instead.

## C003: Extract helper function

<a id="c003-extract-helper-function"></a>

- Rule ID: `C003`
- Name: `extract_helper`
- Category: `Complexity`
- Applicability: `Informational`
- Description: Extract complex code blocks into separate helper functions.

Cognity reports this rule for a complex block with total complexity 6 or more
and a span of at least 5 lines. The plan names the line range and suggests
moving it into a named helper function with parameters and a return value. The
helper name can explain the block purpose and make the code easier to test.
This rule gives manual guidance and does not auto-fix.

## C004: Split dispatcher

<a id="c004-split-dispatcher"></a>

- Rule ID: `C004`
- Name: `split_dispatcher`
- Category: `Complexity`
- Applicability: `Informational`
- Description: Split long elif chains into separate handlers.

Cognity reports this rule for an `elif` chain with at least 3 `elif` clauses.
When every clause compares one simple reference against literal values, the
plan suggests a `match` statement with one `case` per branch. A `match`
statement does not add cost per case, while a dispatch dictionary does not
reduce measured complexity. For other chains, the plan suggests a dispatch
dictionary that maps cases to handler functions. This rule gives manual
guidance and does not auto-fix.

## C005: Extract predicate

<a id="c005-extract-predicate"></a>

- Rule ID: `C005`
- Name: `extract_predicate`
- Category: `Readability`
- Applicability: `MachineApplicable`
- Description: Extract complex boolean conditions into named predicate
  functions.

Cognity reports this rule for a boolean condition with at least 2 boolean
operators. The plan extracts the condition into a named predicate function
that returns a boolean value. Cognity offers a safe, spliceable suggestion
when the helper rewrite passes its binding checks. If the rewrite is not safe,
the plan gives manual help instead.

## C011: Flatten try/except

<a id="c011-flatten-tryexcept"></a>

- Rule ID: `C011`
- Name: `flatten_try`
- Category: `Complexity`
- Applicability: `Informational`
- Description: Flatten nested try/except blocks by combining or restructuring.

Cognity reports this rule for a `try` block that contains a nested `try`
block. The plan suggests merging the inner block with the outer `try`, using
one `try` with multiple `except` clauses, or extracting the inner block into a
helper function with its own error handling. This rule gives manual guidance
and does not auto-fix.

## C007: Collapsible if

<a id="c007-collapsible-if"></a>

- Rule ID: `C007`
- Name: `collapsible_if`
- Category: `Readability`
- Applicability: `MachineApplicable`
- Description: Merge nested if statements into a single if with combined
  conditions.

Cognity reports this rule for a chain of nested `if` statements without `else`
branches, where each outer `if` contains one inner `if` as its only body. The
plan merges the conditions with `and` and moves the inner body one indentation
level left. Cognity offers a safe, spliceable suggestion when it can extract
the conditions and preserve comments, indentation, and multi-line strings.
Otherwise, the plan gives manual help.
