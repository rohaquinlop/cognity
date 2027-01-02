cmake_minimum_required(VERSION 3.20)

if(NOT DEFINED COGNITY)
  message(FATAL_ERROR "COGNITY executable path is required")
endif()

set(work_dir "${CMAKE_CURRENT_BINARY_DIR}/cognity_cli_rules")
file(REMOVE_RECURSE "${work_dir}")
file(MAKE_DIRECTORY "${work_dir}")

function(run_cog dir)
  execute_process(
    COMMAND "${COGNITY}" ${ARGN}
    WORKING_DIRECTORY "${dir}"
    RESULT_VARIABLE rc
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
  )
  string(REPLACE "\r\n" "\n" out "${out}")
  string(REPLACE "\r\n" "\n" err "${err}")
  set(COG_RC "${rc}" PARENT_SCOPE)
  set(COG_OUT "${out}" PARENT_SCOPE)
  set(COG_ERR "${err}" PARENT_SCOPE)
endfunction()

function(require_contains text needle label)
  string(FIND "${text}" "${needle}" pos)
  if(pos EQUAL -1)
    message(FATAL_ERROR "${label}: missing '${needle}' in:\n${text}")
  endif()
endfunction()

function(require_absent text needle label)
  string(FIND "${text}" "${needle}" pos)
  if(NOT pos EQUAL -1)
    message(FATAL_ERROR "${label}: unexpected '${needle}' in:\n${text}")
  endif()
endfunction()

function(require_before text first second label)
  string(FIND "${text}" "${first}" first_pos)
  string(FIND "${text}" "${second}" second_pos)
  if(first_pos EQUAL -1 OR second_pos EQUAL -1 OR
     first_pos GREATER second_pos OR first_pos EQUAL second_pos)
    message(FATAL_ERROR "${label}: expected '${first}' before '${second}' in:\n${text}")
  endif()
endfunction()

# Rule plans, ordering, duplicate overlap suppression, JSON schema.
set(rule_dir "${work_dir}/rules")
file(MAKE_DIRECTORY "${rule_dir}")
file(WRITE "${rule_dir}/sample.py"
  "def tangled(items):\n    total = 0\n    for item in items:\n        if item.active:\n            if item.ready:\n                total += item.value\n    return total\n\ndef check(a, b):\n    if a:\n        if b:\n            return 1\n    return 0\n"
)
run_cog("${rule_dir}" sample.py --plain --suggest-refactors --color no)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "plain suggest failed: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "sample.py:9 check 3" "plain suggest row")
require_contains("${COG_OUT}" "  C007 Merge nested if statements (-1)" "plain suggest plan")
require_contains("${COG_OUT}" "  C007 Merge nested if statements (-2)" "plain suggest plan")
require_absent("${COG_OUT}" "C002" "overlapping C002 plan should be suppressed")

run_cog("${rule_dir}" sample.py --output-format json --output - --suggest-refactors)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "json suggest failed: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "\"rule_id\": \"C007\"" "json plan rule")
require_contains("${COG_OUT}" "\"kind\": \"collapsible_if\"" "json plan kind")
require_contains("${COG_OUT}" "\"applicability\": \"MachineApplicable\"" "json plan applicability")
require_contains("${COG_OUT}" "\"category\": \"Readability\"" "json plan category")
require_contains("${COG_OUT}" "\"spliceable\": true" "json plan spliceable")
require_contains("${COG_OUT}" "\"reduction_is_measured\": true" "json plan measured")
run_cog("${rule_dir}" sample.py --output-format json --output -)
require_contains("${COG_OUT}" "\"refactor_plans\": []" "json without suggest")
require_absent("${COG_OUT}" "\"rule_id\"" "json without suggest")

file(WRITE "${rule_dir}/order.py"
  "def plans(a, b):\n    if a and b or a:\n        return 1\n    if a:\n        if b:\n            return 2\n    return 0\n"
)
run_cog("${rule_dir}" order.py --suggest-refactors --plain --color no --select readability)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "plan order failed: ${COG_ERR}")
endif()
require_before("${COG_OUT}" "C007 Merge nested if statements" "C005 Extract complex condition" "plan order")

file(WRITE "${rule_dir}/many.py"
  "def many(a, b, c, d, e, f, g):\n    if a:\n        if b:\n            x = 1\n    if c:\n        if d:\n            x = 2\n    if e:\n        if f:\n            x = 3\n    if g:\n        if a:\n            x = 4\n    if b:\n        if c:\n            x = 5\n    if d:\n        if e:\n            x = 6\n    if f:\n        if g:\n            x = 7\n    return x\n"
)
run_cog("${rule_dir}" many.py --suggest-refactors --plain --color no --max-complexity-allowed 100)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "plan cap failed: ${COG_ERR}")
endif()
string(REGEX MATCHALL "  C007 Merge nested if statements" cap_matches "${COG_OUT}")
list(LENGTH cap_matches cap_count)
if(NOT cap_count EQUAL 5)
  message(FATAL_ERROR "expected 5 plan lines after cap, got ${cap_count}:\n${COG_OUT}")
endif()
require_contains("${COG_OUT}" "... and 2 more suggestions" "plan cap additional")

file(WRITE "${rule_dir}/loop.py"
  "def process_items(items):\n    total = 0\n    for item in items:\n        if item.active:\n            if item.ready:\n                total += item.value\n    return total\n"
)
run_cog("${rule_dir}" loop.py --suggest-refactors --plain --color no --ignore C007)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "C002 plan failed: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "C002 Flatten loop body with continue guards" "C002 plan")

# C003 extract_helper and C011 flatten_try plan shape.
file(WRITE "${rule_dir}/extract_helper.py"
  "def extract(items):\n    for item in items:\n        if item == 1:\n            a = 1\n        if item == 2:\n            b = 2\n        if item == 3:\n            c = 3\n    return 0\n"
)
run_cog("${rule_dir}" extract_helper.py --suggest-refactors --output-format json --output -)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "C003 plan failed: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "\"rule_id\": \"C003\"" "C003 id")
require_contains("${COG_OUT}" "\"kind\": \"extract_helper\"" "C003 kind")
require_contains("${COG_OUT}" "\"title\": \"Extract complex block into helper function\"" "C003 title")
require_contains("${COG_OUT}" "\"line_start\": 2," "C003 line start")
require_contains("${COG_OUT}" "\"line_end\": 8," "C003 line end")
require_contains("${COG_OUT}" "\"help\": \"Extract lines 2-8 into a named helper function." "C003 help")
require_contains("${COG_OUT}" "\"suggestion\": null" "C003 has help not suggestion")
file(WRITE "${rule_dir}/flatten_try.py"
  "def nested(a):\n    try:\n        try:\n            x = a\n        except ValueError:\n            x = 1\n    except TypeError:\n        x = 2\n    return x\n"
)
run_cog("${rule_dir}" flatten_try.py --suggest-refactors --output-format json --output -)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "C011 plan failed: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "\"rule_id\": \"C011\"" "C011 id")
require_contains("${COG_OUT}" "\"kind\": \"flatten_try\"" "C011 kind")
require_contains("${COG_OUT}" "\"title\": \"Flatten nested try/except blocks\"" "C011 title")
require_contains("${COG_OUT}" "\"line_start\": 2," "C011 line start")
require_contains("${COG_OUT}" "\"line_end\": 8," "C011 line end")
require_contains("${COG_OUT}" "\"help\": \"Review if inner try/except can be merged with outer." "C011 help")
require_contains("${COG_OUT}" "\"suggestion\": null" "C011 has help not suggestion")

# Explain output, case-insensitivity, and unknown ids.
run_cog("${rule_dir}" --explain C007)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "explain C007 failed: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "C007: collapsible_if" "explain id")
require_contains("${COG_OUT}" "Category: Readability" "explain category")
require_contains("${COG_OUT}" "Applicability: Safe to apply" "explain applicability")
require_contains("${COG_OUT}" "Documentation: https://github.com/rohaquinlop/cognity/blob/main/docs/refactoring-rules.md#c007-collapsible-if" "explain doc")
run_cog("${rule_dir}" --explain c007)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "explain lowercase failed: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "C007: collapsible_if" "explain lowercase")
run_cog("${rule_dir}" --explain C999)
if(NOT COG_RC EQUAL 1)
  message(FATAL_ERROR "unknown explain should exit 1, got ${COG_RC}")
endif()
require_contains("${COG_ERR}" "Unknown rule id 'C999'; valid rule ids: C001, C002, C003, C004, C005, C007, C011" "explain unknown")

# Selection and ignore precedence, groups, case-insensitivity, warnings.
run_cog("${rule_dir}" order.py --suggest-refactors --plain --color no --select READABILITY)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "group case failed: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "C007" "group readability")
require_contains("${COG_OUT}" "C005" "group readability")
file(WRITE "${rule_dir}/deep.py"
  "def deep(a, b, c, d):\n    if a:\n        if b:\n            if c and d:\n                return 1\n    return 0\n"
)
run_cog("${rule_dir}" deep.py --suggest-refactors --plain --color no --select complexity)
require_contains("${COG_OUT}" "C001" "group complexity")
require_absent("${COG_OUT}" "C007" "group complexity")
require_contains("${COG_OUT}" "C001 Flatten nested condition block" "group complexity C007 absent")
require_absent("${COG_OUT}" "C005" "group complexity")

# Conditional-expression bool counting, column-1 line-2 nodes, module plans,
# and repeated match subjects/guard columns.
file(WRITE "${rule_dir}/ternary.py"
  "def ternary(a, b, c, d):\n    if (a if b and c else d):\n        return 1\n    return 0\n"
)
run_cog("${rule_dir}" ternary.py --suggest-refactors --select C005 --output-format json --output -)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "ternary C005 failed: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "\"rule_id\": \"C005\"" "ternary C005 plan")
require_contains("${COG_OUT}" "\"line_start\": 2," "ternary C005 line")
require_contains("${COG_OUT}" "\"column_start\": 5," "ternary C005 column")

file(WRITE "${rule_dir}/column.py"
  "# leading comment\nif a:\n    if b:\n        x = 1\n"
)
run_cog("${rule_dir}" column.py --check-script --suggest-refactors --select C007 --output-format json --output -)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "column plan failed: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "\"line_start\": 2," "column-1 line-2 plan")
require_contains("${COG_OUT}" "\"column_start\": 1," "column-1 line-2 column")

file(WRITE "${rule_dir}/module_plans.py"
  "class C:\n    if a:\n        if b:\n            x = 1\n\nif flag:\n    def f(a, b, c):\n        if a and b or c:\n            return 1\n"
)
run_cog("${rule_dir}" module_plans.py --check-script --suggest-refactors --select C007 --output-format json --output -)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "module plan failed: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "\"function_name\": \"<module>\"" "module plan row")
require_contains("${COG_OUT}" "\"rule_id\": \"C007\"" "module class body plan")
require_contains("${COG_OUT}" "\"line_start\": 2," "module class body plan line")
require_contains("${COG_OUT}" "\"line_end\": 4," "module class body plan end")
run_cog("${rule_dir}" module_plans.py --check-script --suggest-refactors --select C005 --output-format json --output -)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "module def stripping failed: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "\"function_name\": \"f\"" "nested def function row")
string(REGEX MATCHALL "\"rule_id\": \"C005\"" module_c005_matches "${COG_OUT}")
list(LENGTH module_c005_matches module_c005_count)
if(NOT module_c005_count EQUAL 1)
  message(FATAL_ERROR "nested def body should not add module C005 plan, got ${module_c005_count}:\n${COG_OUT}")
endif()

file(WRITE "${rule_dir}/match.py"
  "def choose(a, b, c, d, e, f):\n    match a and b, c and d:\n        case (1, 2) if e and f or e:\n            return 1\n    return 0\n"
)
run_cog("${rule_dir}" match.py --suggest-refactors --select C005 --output-format json --output -)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "match C005 failed: ${COG_ERR}")
endif()
string(REGEX MATCHALL "\"rule_id\": \"C005\"" match_matches "${COG_OUT}")
list(LENGTH match_matches match_count)
if(NOT match_count EQUAL 2)
  message(FATAL_ERROR "match should report subject and guard plans, got ${match_count}:\n${COG_OUT}")
endif()
require_contains("${COG_OUT}" "\"line_start\": 2," "match subject plan")
require_contains("${COG_OUT}" "\"line_start\": 3," "match guard plan")
require_contains("${COG_OUT}" "\"column_start\": 24," "match guard expression column")
run_cog("${rule_dir}" order.py --suggest-refactors --plain --color no --select C007 --ignore c007)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "ignore wins should exit 0, got ${COG_RC}")
endif()
require_absent("${COG_OUT}" "C007" "ignore wins")
require_contains("${COG_ERR}" "No refactoring rule is active" "ignore wins warning")
# Decorator definition inner body keeps top-level nesting for rule plans.
file(WRITE "${rule_dir}/decorator_inner.py"
  "def deco(fn):\n    @fn\n    def inner(a, b):\n        if a:\n            if b:\n                return 1\n        return 0\n    return inner\n"
)
run_cog("${rule_dir}" decorator_inner.py --suggest-refactors --select C007 --output-format json --output -)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "decorator inner plan failed: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "\"complexity\": 3," "decorator inner complexity")
require_contains("${COG_OUT}" "\"line_start\": 4," "decorator inner plan start")
require_contains("${COG_OUT}" "\"line_end\": 6," "decorator inner plan end")
require_contains("${COG_OUT}" "\"estimated_reduction\": 1," "decorator inner plan reduction")
require_contains("${COG_OUT}" "\"reduction_is_measured\": true" "decorator inner measured")

run_cog("${rule_dir}" order.py --suggest-refactors --plain --color no --select readability --ignore readability)
require_absent("${COG_OUT}" "C007" "ignore group wins")
require_contains("${COG_ERR}" "No refactoring rule is active" "ignore group wins warning")
run_cog("${rule_dir}" order.py --suggest-refactors --plain --color no --select C999 --ignore C008)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "unknown rules should exit 0, got ${COG_RC}")
endif()
require_contains("${COG_ERR}" "Unknown rule id 'C008'" "unknown warning")
require_contains("${COG_ERR}" "Unknown rule id 'C999'" "unknown warning")

# Inline bracketed ignores and compatibility aliases.
set(ignore_dir "${work_dir}/inline")
file(MAKE_DIRECTORY "${ignore_dir}")
file(WRITE "${ignore_dir}/brackets.py"
  "def f(a, b, c, d):  # complexipy: ignore[C007]\n    if a:\n        if b:\n            if c and d:\n                return 1\n    return 0\n\ndef g(a, b):  # noqa: complexipy[C007]\n    if a:\n        if b:\n            return 1\n    return 0\n\ndef h(a, b):  # complexipy: ignore[readability]\n    if a:\n        if b:\n            return 1\n    return 0\n\ndef k(a, b):  # complexipy: ignore [technical debt]\n    if a:\n        if b:\n            return 1\n    return 0\n\ndef m(a, b):  # cognity: ignore[C007]\n    if a:\n        if b:\n            return 1\n    return 0\n\ndef n(a, b):  # complexipy: ignore[C007,C001]\n    if a:\n        if b:\n            return 1\n    return 0\n"
)
run_cog("${ignore_dir}" brackets.py --suggest-refactors --plain --color no)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "bracketed ignore failed: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "brackets.py:1 f 7" "bracketed keep function")
require_contains("${COG_OUT}" "C001 Flatten nested condition block" "bracketed keeps other rules")
require_absent("${COG_OUT}" "C007" "bracketed suppresses named rule")
require_contains("${COG_OUT}" "brackets.py:8 g 3" "noqa alias keeps function")
require_absent("${COG_OUT}" "brackets.py:14 h" "group name suppresses whole function")
require_absent("${COG_OUT}" "brackets.py:20 k" "invalid bracket suppresses whole function")
require_contains("${COG_OUT}" "brackets.py:26 m 3" "canonical alias keeps function")
require_contains("${COG_OUT}" "brackets.py:32 n 3" "multiple ruled ids keep function")
string(REGEX MATCHALL "C001 Flatten nested condition block" c001_matches "${COG_OUT}")
list(LENGTH c001_matches c001_count)
if(NOT c001_count EQUAL 1)
  message(FATAL_ERROR "multiple ruled ids should suppress C001 on n, matches=${c001_count}:\n${COG_OUT}")
endif()
run_cog("${ignore_dir}" brackets.py --suggest-refactors --plain --color no --no-ignore)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "no-ignore brackets failed: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "C007" "no-ignore bypasses rule list")
run_cog("${ignore_dir}" brackets.py --plain --color no --ignore-complexity --report-ignored)
require_contains("${COG_OUT}" "brackets.py:14  # complexipy: ignore" "whole ignore reported")
require_contains("${COG_OUT}" "brackets.py:20  # complexipy: ignore" "whole ignore reported")
require_absent("${COG_OUT}" "brackets.py:1  #" "rule list not reported")

# Fix gates, dry-run, threshold recheck, informational and unsafe plans.
set(fix_dir "${work_dir}/fix")
file(MAKE_DIRECTORY "${fix_dir}")
file(WRITE "${fix_dir}/fix.py"
  "def low(a, b):\n    if a:\n        if b:\n            return 1\n    return 0\n\ndef high(a, b, c):\n    if a and b or a:\n        return 1\n    if a:\n        if b:\n            return 2\n    return 0\n"
)
run_cog("${fix_dir}" fix.py --fix --max-complexity-allowed 3 --color no)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "fix should recheck threshold and exit 0, got ${COG_RC}: ${COG_ERR}")
endif()
file(READ "${fix_dir}/fix.py" fixed_text)
require_contains("${fixed_text}" "def _check_condition_L8(a, b):" "C005 fix helper")
require_contains("${fixed_text}" "if _check_condition_L8(a, b):" "C005 fix header")
require_contains("${fixed_text}" "if a and b:" "C007 fix")
require_contains("${fixed_text}" "def low(a, b):\n    if a:\n        if b:" "threshold keeps low function unchanged")
require_contains("${COG_OUT}" "Fixed C007" "fix summary")
require_contains("${COG_OUT}" "Fixed C005" "fix summary")

file(WRITE "${fix_dir}/dry.py"
  "def high(a, b):\n    if a and b or a:\n        return 1\n    if a:\n        if b:\n            return 2\n    return 0\n"
)
run_cog("${fix_dir}" dry.py --dry-run --max-complexity-allowed 1 --color no)
if(NOT COG_RC EQUAL 1)
  message(FATAL_ERROR "dry-run should keep threshold failure, got ${COG_RC}: ${COG_ERR}")
endif()
file(READ "${fix_dir}/dry.py" dry_text)
require_contains("${dry_text}" "if a and b or a:" "dry-run leaves file unchanged")
require_contains("${COG_OUT}" "--- a/dry.py" "dry-run diff header")
require_contains("${COG_OUT}" "+++ b/dry.py" "dry-run diff header")
require_contains("${COG_OUT}" "C007 Merge nested if statements" "dry-run diff rule")
require_contains("${COG_OUT}" "C005 Extract complex condition" "dry-run diff rule")
require_absent("${COG_OUT}" "Fixed C007" "dry-run prints only diff")

file(WRITE "${fix_dir}/unsafe.py"
  "def f(a):\n    b = a\n    if a and b or a:\n        return 1\n"
)
run_cog("${fix_dir}" unsafe.py --fix --max-complexity-allowed 0 --color no)
if(NOT COG_RC EQUAL 1)
  message(FATAL_ERROR "unsafe fix should keep threshold failure, got ${COG_RC}")
endif()
file(READ "${fix_dir}/unsafe.py" unsafe_text)
require_contains("${unsafe_text}" "if a and b or a:" "unsafe C005 not applied")
require_contains("${COG_OUT}" "Skipped C005" "unsafe C005 skipped")
require_contains("${COG_OUT}" "not safe to auto-apply" "unsafe C005 reason")

file(WRITE "${fix_dir}/informational.py"
  "def classify(x):\n    if x == 1:\n        return 1\n    elif x == 2:\n        return 2\n    elif x == 3:\n        return 3\n    elif x == 4:\n        return 4\n    return 0\n"
)
run_cog("${fix_dir}" informational.py --fix --max-complexity-allowed 0 --color no)
file(READ "${fix_dir}/informational.py" info_text)
require_contains("${info_text}" "elif x == 4:" "informational plan not applied")
require_contains("${COG_OUT}" "Skipped C004" "informational plan skipped")
require_contains("${COG_OUT}" "No fixes to apply." "no fixes output")

# --fix keeps raw bytes: encoding cookie/latin-1 bytes and Python 3.15 syntax.
set(raw_dir "${work_dir}/raw_fix")
file(MAKE_DIRECTORY "${raw_dir}")
string(ASCII 233 latin_e)
file(WRITE "${raw_dir}/encoded.py"
  "# -*- coding: latin-1 -*-\ndef caf${latin_e}(a, b, c):\n    if a and b or a:\n        return 1\n    return 0\n"
)
run_cog("${raw_dir}" encoded.py --fix --max-complexity-allowed 2 --color no)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "encoded fix failed: ${COG_RC}: ${COG_ERR}")
endif()
file(READ "${raw_dir}/encoded.py" encoded_hex HEX)
require_contains("${encoded_hex}" "23202d2a2d20636f64696e673a206c6174696e2d31202d2a2d" "encoding cookie preserved")
require_contains("${encoded_hex}" "636166e9" "latin-1 bytes preserved")
require_absent("${encoded_hex}" "636166c3a9" "latin-1 bytes not converted to UTF-8")
file(READ "${raw_dir}/encoded.py" encoded_text)
require_contains("${encoded_text}" "def _check_condition_L3(a, b):" "encoded fix applied")

file(WRITE "${raw_dir}/normalized.py"
  "def f[T = int](a, b, c):\n    if a and b or a:\n        return 1\n    return 0\n"
)
run_cog("${raw_dir}" normalized.py --dry-run --max-complexity-allowed 2 --color no)
if(NOT COG_RC EQUAL 1)
  message(FATAL_ERROR "normalized dry-run should keep threshold failure, got ${COG_RC}: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "def f[T = int](" "dry-run raw syntax context")
require_absent("${COG_OUT}" "T : int" "dry-run not normalized")
run_cog("${raw_dir}" normalized.py --fix --max-complexity-allowed 2 --color no)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "normalized fix failed: ${COG_RC}: ${COG_ERR}")
endif()
file(READ "${raw_dir}/normalized.py" normalized_text)
require_contains("${normalized_text}" "def f[T = int](" "fix preserves raw syntax")
require_absent("${normalized_text}" "T : int" "fix does not rewrite normalized syntax")
require_contains("${normalized_text}" "def _check_condition_L2(a, b):" "normalized fix applied")

string(ASCII 195 169 utf8_e)

# Non-ASCII inside a rewritten C007 span keeps the declared Latin-1 bytes.
file(WRITE "${raw_dir}/latin_c007.py"
  "# -*- coding: latin-1 -*-\ndef f(a, b):\n    if a:\n        if b:\n            # caf${latin_e} comment\n            return \"caf${latin_e}\"\n    return 0\n"
)
run_cog("${raw_dir}" latin_c007.py --dry-run --max-complexity-allowed 2 --color no)
if(NOT COG_RC EQUAL 1)
  message(FATAL_ERROR "latin C007 dry-run should keep threshold failure, got ${COG_RC}: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "if a and b:" "latin C007 dry-run merge")
require_contains("${COG_OUT}" "# caf${latin_e} comment" "latin C007 dry-run raw comment")
require_absent("${COG_OUT}" "caf${utf8_e}" "latin C007 dry-run not UTF-8")
run_cog("${raw_dir}" latin_c007.py --fix --max-complexity-allowed 2 --color no)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "latin C007 fix failed: ${COG_RC}: ${COG_ERR}")
endif()
file(READ "${raw_dir}/latin_c007.py" latin_c007_hex HEX)
require_contains("${latin_c007_hex}" "2320636166e920636f6d6d656e74" "latin C007 raw comment")
require_contains("${latin_c007_hex}" "72657475726e2022636166e9" "latin C007 raw body")
require_absent("${latin_c007_hex}" "636166c3a9" "latin C007 no UTF-8 bytes")

# Non-ASCII inside rewritten C002 guard and body keeps Latin-1 plus lazy import.
file(WRITE "${raw_dir}/latin_c002.py"
  "# -*- coding: latin-1 -*-\ndef f(items):\n    for item in items:\n        if item.active:  # caf${latin_e} guard\n            if item.ready:\n                # caf${latin_e} body\n                lazy import os\n                total = item.value\n    return 0\n"
)
run_cog("${raw_dir}" latin_c002.py --dry-run --select C002 --max-complexity-allowed 1 --color no)
if(NOT COG_RC EQUAL 1)
  message(FATAL_ERROR "latin C002 dry-run should keep threshold failure, got ${COG_RC}: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "if not item.active:  # caf${latin_e} guard" "latin C002 dry-run guard")
require_contains("${COG_OUT}" "lazy import os" "latin C002 dry-run lazy import")
require_absent("${COG_OUT}" "pass;import" "latin C002 dry-run not normalized")
require_absent("${COG_OUT}" "caf${utf8_e}" "latin C002 dry-run not UTF-8")
run_cog("${raw_dir}" latin_c002.py --fix --select C002 --max-complexity-allowed 5 --color no)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "latin C002 fix failed: ${COG_RC}: ${COG_ERR}")
endif()
file(READ "${raw_dir}/latin_c002.py" latin_c002_hex HEX)
require_contains("${latin_c002_hex}" "2320636166e9206775617264" "latin C002 raw guard")
require_contains("${latin_c002_hex}" "2320636166e920626f6479" "latin C002 raw body")
require_contains("${latin_c002_hex}" "6c617a7920696d706f7274206f73" "latin C002 raw lazy import")
require_absent("${latin_c002_hex}" "636166c3a9" "latin C002 no UTF-8 bytes")
require_absent("${latin_c002_hex}" "706173733b696d706f7274" "latin C002 no normalized lazy")

# Lazy import inside a rewritten C007 body stays raw in dry-run and fix output.
file(WRITE "${raw_dir}/lazy_body.py"
  "def f(a, b):\n    if a:\n        if b:\n            lazy import os\n            return 1\n    return 0\n"
)
run_cog("${raw_dir}" lazy_body.py --dry-run --max-complexity-allowed 2 --color no)
if(NOT COG_RC EQUAL 1)
  message(FATAL_ERROR "lazy body dry-run should keep threshold failure, got ${COG_RC}: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "if a and b:" "lazy body dry-run merge")
require_contains("${COG_OUT}" "lazy import os" "lazy body dry-run raw import")
require_absent("${COG_OUT}" "pass;import" "lazy body dry-run not normalized")
file(READ "${raw_dir}/lazy_body.py" lazy_body_before)
require_contains("${lazy_body_before}" "lazy import os" "lazy body dry-run leaves file")
run_cog("${raw_dir}" lazy_body.py --fix --max-complexity-allowed 2 --color no)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "lazy body fix failed: ${COG_RC}: ${COG_ERR}")
endif()
file(READ "${raw_dir}/lazy_body.py" lazy_body_after)
require_contains("${lazy_body_after}" "if a and b:" "lazy body fix merge")
require_contains("${lazy_body_after}" "lazy import os" "lazy body raw import preserved")
require_absent("${lazy_body_after}" "pass;import" "lazy body not normalized")

# Normalized comprehension/f-string splats and type defaults survive rewriting.
file(WRITE "${raw_dir}/normalized_body.py"
  "def f(a, b):\n    if a:\n        if b:\n            def g[T = int](x):\n                return [*x for x in x]\n            return f\"{[*x for x in a]}\"\n    return 0\n"
)
run_cog("${raw_dir}" normalized_body.py --dry-run --max-complexity-allowed 2 --color no)
if(NOT COG_RC EQUAL 1)
  message(FATAL_ERROR "normalized body dry-run should keep threshold failure, got ${COG_RC}: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "def g[T = int](x):" "normalized body dry-run type default")
require_contains("${COG_OUT}" "return [*x for x in x]" "normalized body dry-run comprehension splat")
require_absent("${COG_OUT}" "T : int" "normalized body dry-run not normalized type default")
run_cog("${raw_dir}" normalized_body.py --fix --max-complexity-allowed 2 --color no)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "normalized body fix failed: ${COG_RC}: ${COG_ERR}")
endif()
file(READ "${raw_dir}/normalized_body.py" normalized_body_after)
require_contains("${normalized_body_after}" "if a and b:" "normalized body fix merge")
require_contains("${normalized_body_after}" "def g[T = int](x):" "normalized body type default preserved")
require_contains("${normalized_body_after}" "return [*x for x in x]" "normalized body comprehension splat preserved")
require_contains("${normalized_body_after}" "return f\"{[*x for x in a]}\"" "normalized body f-string splat preserved")
require_absent("${normalized_body_after}" "T : int" "normalized body no type default rewrite")
require_absent("${normalized_body_after}" "[ x for x in x]" "normalized body no comprehension blank")
require_absent("${normalized_body_after}" "{[ x for x in a]}" "normalized body no splat rewrite")


# --fix refuses symlinks and paths outside the invocation root.
set(guard_dir "${work_dir}/fix_guards")
file(MAKE_DIRECTORY "${guard_dir}/root")
file(WRITE "${guard_dir}/root/real.py"
  "def real(a, b):\n    if a:\n        if b:\n            return 1\n    return 0\n"
)
if(UNIX)
  file(CREATE_LINK "${guard_dir}/root/real.py" "${guard_dir}/root/link.py" SYMBOLIC)
  run_cog("${guard_dir}/root" link.py --fix --max-complexity-allowed 0 --color no)
  if(COG_RC EQUAL 0)
    message(FATAL_ERROR "symlink fix should be refused")
  endif()
  require_contains("${COG_ERR}" "symlink" "symlink fix refusal")
  file(READ "${guard_dir}/root/real.py" real_after)
  require_contains("${real_after}" "if a:" "symlink target unchanged")
endif()
file(WRITE "${guard_dir}/outside.py"
  "def outside(a, b):\n    if a:\n        if b:\n            return 1\n    return 0\n"
)
run_cog("${guard_dir}/root" ../outside.py --fix --max-complexity-allowed 0 --color no)
if(COG_RC EQUAL 0)
  message(FATAL_ERROR "outside-root fix should be refused")
endif()
require_contains("${COG_ERR}" "outside the directory" "outside-root fix refusal")
file(READ "${guard_dir}/outside.py" outside_after)
require_contains("${outside_after}" "if a:" "outside-root file unchanged")

# --fix refreshes --report-ignored and stale rows after line shifts.
set(refresh_dir "${work_dir}/fix_report_refresh")
file(MAKE_DIRECTORY "${refresh_dir}")
file(WRITE "${refresh_dir}/refresh.py"
  "def high(a, b):\n    if a and b or a:\n        return 1\n    return 0\n\ndef stale(x):  # cognity: ignore\n    return x\n"
)
run_cog("${refresh_dir}" refresh.py --fix --max-complexity-allowed 2 --report-ignored --color no)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "refresh fix failed: ${COG_RC}: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "refresh.py:10  # cognity: ignore" "post-fix ignored line")
require_contains("${COG_OUT}" "refresh.py:10  function=stale complexity=0" "post-fix stale line")
require_absent("${COG_OUT}" "refresh.py:6  # cognity: ignore" "old ignored line absent")

# Config select/ignore apply without deferred #52 warnings.
set(config_dir "${work_dir}/config")
file(MAKE_DIRECTORY "${config_dir}")
file(COPY "${rule_dir}/order.py" DESTINATION "${config_dir}")
file(WRITE "${config_dir}/complexipy.toml"
  "select = \"readability\"\nignore = [\"C007\"]\n"
)
run_cog("${config_dir}" order.py --suggest-refactors --plain --color no)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "config rule selection failed: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "C005 Extract complex condition" "config select ignore")
require_absent("${COG_OUT}" "C007" "config ignore")
require_absent("${COG_ERR}" "#52" "no deferred #52 config warning")

# Rule CLI flags stay inactive when they appear only in config.
set(config_cli_dir "${work_dir}/config_cli_only")
file(MAKE_DIRECTORY "${config_cli_dir}")
file(COPY "${rule_dir}/order.py" DESTINATION "${config_cli_dir}")
file(WRITE "${config_cli_dir}/complexipy.toml"
  "fix = true\ndry-run = true\nsuggest-refactors = true\nexplain = \"C007\"\n"
)
file(READ "${config_cli_dir}/order.py" config_cli_before)
run_cog("${config_cli_dir}" order.py --plain --color no)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "config rule CLI keys should be ignored: ${COG_ERR}")
endif()
require_absent("${COG_OUT}" "Refactor Suggestions" "config suggest ignored")
require_absent("${COG_OUT}" "C007: collapsible_if" "config explain ignored")
require_absent("${COG_OUT}" "--- a/order.py" "config fix ignored")
file(READ "${config_cli_dir}/order.py" config_cli_after)
if(NOT config_cli_before STREQUAL config_cli_after)
  message(FATAL_ERROR "config fix/dry-run keys must not modify files")
endif()

# Non-Python rule flags stay inert.
set(nonpy_dir "${work_dir}/nonpy")
file(MAKE_DIRECTORY "${nonpy_dir}")
file(WRITE "${nonpy_dir}/plain.js"
  "function f(x) { if (x) return 1; return 0; }\n"
)
run_cog("${nonpy_dir}" plain.js --select C999 --ignore C001 --suggest-refactors --plain --color no)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "non-Python rule flags should exit 0, got ${COG_RC}: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "plain.js:1 f 1" "non-Python inert rows")
require_absent("${COG_OUT}" "C00" "non-Python no plans")
run_cog("${nonpy_dir}" plain.js --fix --dry-run --color no)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "non-Python fix should be inert, got ${COG_RC}: ${COG_ERR}")
endif()
file(READ "${nonpy_dir}/plain.js" js_text)
require_contains("${js_text}" "function f(x) { if (x) return 1; return 0; }" "non-Python unchanged")
require_absent("${COG_OUT}" "No fixes to apply" "non-Python inert fix output")

# --failed and --top preserve existing output filtering with plans.
run_cog("${rule_dir}" sample.py --plain --failed --max-complexity-allowed 5 --suggest-refactors --color no)
if(NOT COG_RC EQUAL 1)
  message(FATAL_ERROR "failed suggest should keep threshold failure, got ${COG_RC}")
endif()
require_contains("${COG_OUT}" "sample.py:1 tangled 6" "failed suggest row")
require_absent("${COG_OUT}" "check 3" "failed suggest filters passing rows")
require_contains("${COG_OUT}" "C007 Merge nested if statements (-2)" "failed suggest plan")
run_cog("${rule_dir}" sample.py --plain --top 1 --suggest-refactors --color no)
require_contains("${COG_OUT}" "sample.py:1 tangled 6" "top suggest row")
require_absent("${COG_OUT}" "sample.py:9 check 3" "top suggest filters rows")
