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

# Explain output, case-insensitivity, and unknown ids.
run_cog("${rule_dir}" --explain C007)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "explain C007 failed: ${COG_ERR}")
endif()
require_contains("${COG_OUT}" "C007: collapsible_if" "explain id")
require_contains("${COG_OUT}" "Category: Readability" "explain category")
require_contains("${COG_OUT}" "Applicability: Safe to apply" "explain applicability")
require_contains("${COG_OUT}" "Documentation: https://complexipy.com/refactoring-rules/#c007-collapsible-if" "explain doc")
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
run_cog("${rule_dir}" order.py --suggest-refactors --plain --color no --select C007 --ignore c007)
if(NOT COG_RC EQUAL 0)
  message(FATAL_ERROR "ignore wins should exit 0, got ${COG_RC}")
endif()
require_absent("${COG_OUT}" "C007" "ignore wins")
require_contains("${COG_ERR}" "No refactoring rule is active" "ignore wins warning")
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
