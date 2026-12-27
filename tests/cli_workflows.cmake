if(NOT DEFINED COGNITY)
  message(FATAL_ERROR "COGNITY executable path is required")
endif()

find_program(GIT_EXECUTABLE git)

set(work_dir "${CMAKE_CURRENT_BINARY_DIR}/cognity_cli_workflows")
file(REMOVE_RECURSE "${work_dir}")
file(MAKE_DIRECTORY "${work_dir}")

function(wf_run_cog dir)
  execute_process(
    COMMAND "${COGNITY}" ${ARGN}
    WORKING_DIRECTORY "${dir}"
    RESULT_VARIABLE rc
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
  )
  string(REPLACE "\r\n" "\n" out "${out}")
  string(REPLACE "\r\n" "\n" err "${err}")
  set(WF_RC "${rc}" PARENT_SCOPE)
  set(WF_OUT "${out}" PARENT_SCOPE)
  set(WF_ERR "${err}" PARENT_SCOPE)
endfunction()

function(wf_require_contains text needle label)
  string(FIND "${text}" "${needle}" pos)
  if(pos EQUAL -1)
    message(FATAL_ERROR "${label}: missing '${needle}' in:\n${text}")
  endif()
endfunction()

function(wf_require_absent text needle label)
  string(FIND "${text}" "${needle}" pos)
  if(NOT pos EQUAL -1)
    message(FATAL_ERROR "${label}: unexpected '${needle}' in:\n${text}")
  endif()
endfunction()

function(wf_git dir)
  execute_process(
    COMMAND "${GIT_EXECUTABLE}" ${ARGN}
    WORKING_DIRECTORY "${dir}"
    RESULT_VARIABLE rc
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
  )
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "git ${ARGN} failed in ${dir}: ${err}\n${out}")
  endif()
endfunction()

function(wf_init_repo dir)
  wf_git("${dir}" init -q)
  wf_git("${dir}" config user.email test@example.com)
  wf_git("${dir}" config user.name Test)
  wf_git("${dir}" config core.autocrlf false)
endfunction()

function(wf_commit dir message)
  wf_git("${dir}" add -A)
  wf_git("${dir}" commit -q -m "${message}")
endfunction()

# Snapshot creation, preservation outside the run, removal of gone files, and
# duplicate function keys.
set(snap_dir "${work_dir}/snapshot")
file(MAKE_DIRECTORY "${snap_dir}")
file(WRITE "${snap_dir}/a.py"
  "def f(x):\n    if x:\n        if x:\n            return 1\n    return 0\n"
)
file(WRITE "${snap_dir}/b.py"
  "def g(x):\n    if x:\n        if x:\n            return 1\n    return 0\n"
)
wf_run_cog("${snap_dir}" a.py b.py --snapshot-create
  --max-complexity-allowed 2 --color no)
if(NOT WF_RC EQUAL 0)
  message(FATAL_ERROR "snapshot create failed: ${WF_RC}: ${WF_ERR}")
endif()
if(NOT EXISTS "${snap_dir}/complexipy-snapshot.json")
  message(FATAL_ERROR "snapshot create did not write complexipy-snapshot.json")
endif()
file(READ "${snap_dir}/complexipy-snapshot.json" snap_json)
wf_require_contains("${snap_json}" "\"path\": \"a.py\"" "snapshot create")
wf_require_contains("${snap_json}" "\"path\": \"b.py\"" "snapshot create")

# A partial run preserves entries for files outside the run.
wf_run_cog("${snap_dir}" a.py --max-complexity-allowed 2 --color no)
if(NOT WF_RC EQUAL 0)
  message(FATAL_ERROR "partial snapshot run failed: ${WF_RC}: ${WF_ERR}")
endif()
file(READ "${snap_dir}/complexipy-snapshot.json" snap_json)
wf_require_contains("${snap_json}" "\"path\": \"b.py\""
  "snapshot preserves files outside the run")
wf_require_contains("${snap_json}" "\"name\": \"g\"" "snapshot preserves")

# A deleted file leaves the snapshot when it is rewritten.
file(REMOVE "${snap_dir}/b.py")
wf_run_cog("${snap_dir}" a.py --max-complexity-allowed 2 --color no)
if(NOT WF_RC EQUAL 0)
  message(FATAL_ERROR "snapshot rewrite after delete failed: ${WF_RC}: ${WF_ERR}")
endif()
file(READ "${snap_dir}/complexipy-snapshot.json" snap_json)
wf_require_absent("${snap_json}" "\"path\": \"b.py\""
  "snapshot drops deleted files")

# --snapshot-ignore skips the baseline and falls back to the absolute threshold.
set(ignore_dir "${work_dir}/snapshot_ignore")
file(MAKE_DIRECTORY "${ignore_dir}")
file(WRITE "${ignore_dir}/mod.py"
  "def f(x):\n    if x:\n        if x:\n            return 1\n    return 0\n"
)
wf_run_cog("${ignore_dir}" mod.py --snapshot-create
  --max-complexity-allowed 2 --color no)
if(NOT WF_RC EQUAL 0)
  message(FATAL_ERROR "snapshot baseline create failed: ${WF_RC}: ${WF_ERR}")
endif()
wf_run_cog("${ignore_dir}" mod.py --max-complexity-allowed 2 --color no)
if(NOT WF_RC EQUAL 0)
  message(FATAL_ERROR "baseline should allow tracked function: ${WF_RC}")
endif()
wf_run_cog("${ignore_dir}" mod.py --max-complexity-allowed 2 --color no
  --snapshot-ignore)
if(NOT WF_RC EQUAL 1)
  message(FATAL_ERROR "snapshot-ignore should apply threshold, got ${WF_RC}")
endif()

# A new function above the threshold fails the snapshot watermark.
file(WRITE "${ignore_dir}/mod.py"
  "def f(x):\n    if x:\n        if x:\n            return 1\n    return 0\n\n\ndef new_fn(x):\n    if x:\n        if x:\n            return 1\n    return 0\n"
)
wf_run_cog("${ignore_dir}" mod.py --max-complexity-allowed 2 --color no)
if(NOT WF_RC EQUAL 1)
  message(FATAL_ERROR "new snapshot violation should exit 1, got ${WF_RC}")
endif()
wf_require_contains("${WF_OUT}" "not part of the snapshot"
  "snapshot new function message")

# Duplicate function names get #2 keys in snapshots and diff checks.
set(dup_dir "${work_dir}/duplicates")
file(MAKE_DIRECTORY "${dup_dir}")
file(WRITE "${dup_dir}/svc.py"
  "class Svc:\n    @property\n    def value(self):\n        for x in self.a:\n            if x:\n                if self.b:\n                    return x\n        return 0\n\n    @value.setter\n    def value(self, v):\n        if v:\n            if v:\n                if v:\n                    return\n        self.v = v\n"
)
wf_run_cog("${dup_dir}" svc.py --snapshot-create
  --max-complexity-allowed 1 --color no)
if(NOT WF_RC EQUAL 0)
  message(FATAL_ERROR "duplicate snapshot create failed: ${WF_RC}: ${WF_ERR}")
endif()
file(READ "${dup_dir}/complexipy-snapshot.json" dup_json)
wf_require_contains("${dup_json}" "\"name\": \"Svc::value\""
  "duplicate snapshot first key")
wf_require_contains("${dup_json}" "\"name\": \"Svc::value#2\""
  "duplicate snapshot second key")
file(WRITE "${dup_dir}/svc.py"
  "class Svc:\n    @property\n    def value(self):\n        for x in self.a:\n            if x:\n                if self.b:\n                    return x\n        return 0\n\n    @value.setter\n    def value(self, v):\n        if v:\n            if v:\n                if v:\n                    if v:\n                        return\n        self.v = v\n"
)
wf_run_cog("${dup_dir}" svc.py --max-complexity-allowed 1 --color no)
if(NOT WF_RC EQUAL 1)
  message(FATAL_ERROR "duplicate snapshot increase should fail, got ${WF_RC}")
endif()
wf_require_contains("${WF_OUT}" "Svc::value#2"
  "duplicate snapshot reports second key")

# Cache files, previous-run delta notes, and configured cache-dir.
set(cache_dir "${work_dir}/cache")
file(MAKE_DIRECTORY "${cache_dir}")
file(WRITE "${cache_dir}/mod.py"
  "def f(x):\n    if x:\n        if x:\n            return 1\n    return 0\n"
)
wf_run_cog("${cache_dir}" mod.py --max-complexity-allowed 2
  --cache-dir mycache --color no)
if(NOT WF_RC EQUAL 1)
  message(FATAL_ERROR "cache first run should exit 1, got ${WF_RC}")
endif()
foreach(path ".gitignore" "CACHEDIR.TAG" "README.md" "v/cache/functions")
  if(NOT EXISTS "${cache_dir}/mycache/${path}")
    message(FATAL_ERROR "cache did not create mycache/${path}")
  endif()
endforeach()
file(READ "${cache_dir}/mycache/v/cache/functions" cache_json)
wf_require_contains("${cache_json}" "\"entries\"" "cache store")
wf_require_contains("${cache_json}" "\"function_name\":\"f\"" "cache data")
wf_require_contains("${cache_json}" "\"complexity\":3" "cache complexity")
file(WRITE "${cache_dir}/mod.py"
  "def f(x):\n    if x:\n        if x:\n            if x:\n                return 1\n    return 0\n"
)
wf_run_cog("${cache_dir}" mod.py --max-complexity-allowed 2
  --cache-dir mycache --color no)
if(NOT WF_RC EQUAL 1)
  message(FATAL_ERROR "cache second run should exit 1, got ${WF_RC}")
endif()
wf_require_contains("${WF_OUT}" "(last: 3" "cache delta note")
file(READ "${cache_dir}/mycache/v/cache/functions" cache_json)
wf_require_contains("${cache_json}" "\"complexity\":6" "cache updated")

set(cache_cfg_dir "${work_dir}/cache_config")
file(MAKE_DIRECTORY "${cache_cfg_dir}")
file(WRITE "${cache_cfg_dir}/mod.py" "def f(x):\n    return x\n")
file(WRITE "${cache_cfg_dir}/complexipy.toml"
  "paths = [\"mod.py\"]\ncache-dir = \"cfgcache\"\n"
)
wf_run_cog("${cache_cfg_dir}" --color no)
if(NOT WF_RC EQUAL 0)
  message(FATAL_ERROR "config cache-dir run failed: ${WF_RC}: ${WF_ERR}")
endif()
if(NOT EXISTS "${cache_cfg_dir}/cfgcache/v/cache/functions")
  message(FATAL_ERROR "config cache-dir was not used")
endif()

set(cache_bad_dir "${work_dir}/cache_bad_config")
file(MAKE_DIRECTORY "${cache_bad_dir}")
file(WRITE "${cache_bad_dir}/mod.py" "def f(x):\n    return x\n")
file(WRITE "${cache_bad_dir}/complexipy.toml"
  "paths = [\"mod.py\"]\ncache-dir = 123\n"
)
wf_run_cog("${cache_bad_dir}")
if(NOT WF_RC EQUAL 1)
  message(FATAL_ERROR "non-string cache-dir should fail, got ${WF_RC}")
endif()
wf_require_contains("${WF_ERR}" "must be a string" "cache-dir type validation")

if(GIT_EXECUTABLE)
  # Diff statuses, failure rules, renamed files and functions, and diff-only.
  set(diff_dir "${work_dir}/diff")
  file(MAKE_DIRECTORY "${diff_dir}")
  wf_init_repo("${diff_dir}")
  file(WRITE "${diff_dir}/mod.py"
    "def keep(x):\n    if x:\n        return 1\n    return 0\n\n\ndef better(x):\n    if x:\n        if x:\n            return 1\n    return 0\n\n\ndef gone(x):\n    if x:\n        return 1\n    return 0\n\n\ndef grew(x):\n    if x:\n        return 1\n    return 0\n"
  )
  wf_commit("${diff_dir}" base)
  wf_git("${diff_dir}" tag v1)
  file(WRITE "${diff_dir}/mod.py"
    "def keep(x):\n    if x:\n        return 1\n    return 0\n\n\ndef better(x):\n    return x\n\n\ndef grew(x):\n    if x:\n        if x:\n            return 1\n    return 0\n\n\ndef added(x):\n    if x:\n        if x:\n            return 1\n    return 0\n"
  )
  wf_run_cog("${diff_dir}" mod.py --diff v1 --max-complexity-allowed 2
    --color no)
  if(NOT WF_RC EQUAL 1)
    message(FATAL_ERROR "diff threshold failures should exit 1, got ${WF_RC}")
  endif()
  wf_require_contains("${WF_OUT}" "NEW" "diff new status")
  wf_require_contains("${WF_OUT}" "mod.py::added" "diff new function")
  wf_require_contains("${WF_OUT}" "IMPROVED" "diff improved status")
  wf_require_contains("${WF_OUT}" "mod.py::better" "diff improved function")
  wf_require_contains("${WF_OUT}" "REMOVED" "diff removed status")
  wf_require_contains("${WF_OUT}" "mod.py::gone" "diff removed function")
  wf_require_contains("${WF_OUT}" "REGRESSED" "diff regressed status")
  wf_require_contains("${WF_OUT}" "mod.py::grew" "diff regressed function")
  wf_require_contains("${WF_OUT}"
    "Net: 1 regressed, 1 improved, 1 new, 1 removed" "diff net summary")
  wf_require_contains("${WF_OUT}" "Gate: 2 functions fail" "diff gate summary")
  wf_require_contains("${WF_OUT}" "FAILS" "diff gate column")

  set(rename_dir "${work_dir}/rename")
  file(MAKE_DIRECTORY "${rename_dir}")
  wf_init_repo("${rename_dir}")
  file(WRITE "${rename_dir}/mod.py"
    "def f(a, b):\n    if a:\n        if b:\n            return 1\n    return 0\n"
  )
  wf_commit("${rename_dir}" base)
  wf_git("${rename_dir}" tag v1)
  file(WRITE "${rename_dir}/mod.py"
    "def g(a, b):\n    if a:\n        if b:\n            return 1\n    return 0\n"
  )
  wf_run_cog("${rename_dir}" mod.py --diff v1 --max-complexity-allowed 2
    --color no)
  if(NOT WF_RC EQUAL 0)
    message(FATAL_ERROR "renamed function should pass diff gate, got ${WF_RC}: ${WF_ERR}")
  endif()
  wf_require_contains("${WF_OUT}" "replaces mod.py::f"
    "diff rename replaces")
  wf_run_cog("${rename_dir}" mod.py --diff-only v1 --max-complexity-allowed 2
    --color no)
  if(NOT WF_RC EQUAL 1)
    message(FATAL_ERROR "diff-only keeps the normal threshold, got ${WF_RC}")
  endif()
  wf_require_absent("${WF_OUT}" "Gate:" "diff-only has no gate summary")
  wf_require_absent("${WF_OUT}" "FAILS" "diff-only has no gate column")

  # Moved files pass both the working-tree and staged gates.
  set(move_dir "${work_dir}/move")
  file(MAKE_DIRECTORY "${move_dir}")
  wf_init_repo("${move_dir}")
  file(WRITE "${move_dir}/old.py"
    "def f(a, b):\n    if a:\n        if b:\n            return 1\n    return 0\n"
  )
  wf_commit("${move_dir}" base)
  wf_git("${move_dir}" tag v1)
  wf_git("${move_dir}" mv old.py new.py)
  wf_run_cog("${move_dir}" . --diff v1 --max-complexity-allowed 2 --color no)
  if(NOT WF_RC EQUAL 0)
    message(FATAL_ERROR "moved file should pass diff gate, got ${WF_RC}: ${WF_OUT}")
  endif()
  wf_run_cog("${move_dir}" . --staged --max-complexity-allowed 2 --color no)
  if(NOT WF_RC EQUAL 0)
    message(FATAL_ERROR "moved file should pass staged gate, got ${WF_RC}: ${WF_OUT}")
  endif()

  # Staged mode reads the index, not the working tree.
  set(staged_dir "${work_dir}/staged")
  file(MAKE_DIRECTORY "${staged_dir}")
  wf_init_repo("${staged_dir}")
  file(WRITE "${staged_dir}/mod.py" "def f(x):\n    return x\n")
  wf_commit("${staged_dir}" base)
  file(WRITE "${staged_dir}/mod.py"
    "def f(x):\n    if x:\n        if x:\n            return 1\n    return 0\n"
  )
  wf_git("${staged_dir}" add mod.py)
  file(WRITE "${staged_dir}/mod.py" "def f(x):\n    return x\n")
  wf_run_cog("${staged_dir}" mod.py --staged --max-complexity-allowed 2
    --color no)
  if(NOT WF_RC EQUAL 1)
    message(FATAL_ERROR "staged mode should fail on indexed content, got ${WF_RC}")
  endif()
  wf_require_contains("${WF_OUT}" "mod.py::f" "staged diff location")

  # Duplicate function names in diff mode.
  set(dup_diff_dir "${work_dir}/dup_diff")
  file(MAKE_DIRECTORY "${dup_diff_dir}")
  wf_init_repo("${dup_diff_dir}")
  file(WRITE "${dup_diff_dir}/svc.py"
    "class Svc:\n    @property\n    def value(self):\n        for x in self.a:\n            if x:\n                if self.b:\n                    return x\n        return 0\n\n    @value.setter\n    def value(self, v):\n        if v:\n            if v:\n                if v:\n                    return\n        self.v = v\n"
  )
  wf_commit("${dup_diff_dir}" base)
  file(WRITE "${dup_diff_dir}/svc.py"
    "class Svc:\n    @property\n    def value(self):\n        for x in self.a:\n            if x:\n                if self.b:\n                    return x\n        return 0\n\n    @value.setter\n    def value(self, v):\n        if v:\n            if v:\n                if v:\n                    if v:\n                        return\n        self.v = v\n"
  )
  wf_run_cog("${dup_diff_dir}" svc.py --diff HEAD
    --max-complexity-allowed 1 --color no)
  if(NOT WF_RC EQUAL 1)
    message(FATAL_ERROR "duplicate diff should fail, got ${WF_RC}")
  endif()
  wf_require_contains("${WF_OUT}" "Svc::value#2" "diff duplicate key")

  # Missing references warn and report every function as NEW.
  set(missing_dir "${work_dir}/missing_ref")
  file(MAKE_DIRECTORY "${missing_dir}")
  wf_init_repo("${missing_dir}")
  file(WRITE "${missing_dir}/mod.py" "def f(x):\n    return x\n")
  wf_commit("${missing_dir}" base)
  file(WRITE "${missing_dir}/mod.py"
    "def f(x):\n    if x:\n        if x:\n            return 1\n    return 0\n"
  )
  wf_run_cog("${missing_dir}" mod.py --diff-only missing-ref
    --max-complexity-allowed 5 --color no)
  if(NOT WF_RC EQUAL 0)
    message(FATAL_ERROR "missing ref below threshold should exit 0, got ${WF_RC}")
  endif()
  wf_require_contains("${WF_ERR}"
    "\"missing-ref\" does not name a commit in " "missing ref warning")
  wf_require_contains("${WF_ERR}" "analyzed file(s) report as NEW"
    "missing ref warning count")
  wf_require_contains("${WF_OUT}" "NEW" "missing ref new status")
  wf_run_cog("${missing_dir}" mod.py --diff missing-ref
    --max-complexity-allowed 0 --color no)
  if(NOT WF_RC EQUAL 1)
    message(FATAL_ERROR "missing ref NEW above threshold should exit 1, got ${WF_RC}")
  endif()

  # [diff] config section, empty branch opt-out, and --isolated.
  set(config_diff_dir "${work_dir}/config_diff")
  file(MAKE_DIRECTORY "${config_diff_dir}")
  wf_init_repo("${config_diff_dir}")
  file(WRITE "${config_diff_dir}/mod.py"
    "def f(x):\n    if x:\n        if x:\n            return 1\n    return 0\n"
  )
  file(WRITE "${config_diff_dir}/complexipy.toml"
    "[diff]\nbranch = \"HEAD\"\n"
  )
  wf_commit("${config_diff_dir}" base)
  wf_run_cog("${config_diff_dir}" mod.py --max-complexity-allowed 2 --color no)
  if(NOT WF_RC EQUAL 0)
    message(FATAL_ERROR "config diff branch should allow baseline, got ${WF_RC}: ${WF_ERR}")
  endif()
  wf_require_contains("${WF_ERR}" "sets [diff] branch = \"HEAD\""
    "config diff branch warning")
  wf_run_cog("${config_diff_dir}" mod.py --max-complexity-allowed 2
    --isolated --color no)
  if(NOT WF_RC EQUAL 1)
    message(FATAL_ERROR "isolated run should ignore [diff], got ${WF_RC}")
  endif()
  file(WRITE "${config_diff_dir}/complexipy.toml"
    "[diff]\nbranch = \"\"\nstaged = true\n"
  )
  wf_run_cog("${config_diff_dir}" mod.py --max-complexity-allowed 2 --color no)
  if(NOT WF_RC EQUAL 1)
    message(FATAL_ERROR "empty config branch should disable diff, got ${WF_RC}")
  endif()

  # Per-language function identity across JS, TS, C, and C++.
  set(lang_dir "${work_dir}/languages")
  file(MAKE_DIRECTORY "${lang_dir}")
  wf_init_repo("${lang_dir}")
  file(WRITE "${lang_dir}/a.js"
    "function f(a, b) { if (a) { if (b) { return 1; } } return 0; }\n"
  )
  file(WRITE "${lang_dir}/a.ts"
    "function f(a: number, b: number): number { if (a) { if (b) { return 1; } } return 0; }\n"
  )
  file(WRITE "${lang_dir}/a.c"
    "int f(int a, int b) { if (a) { if (b) { return 1; } } return 0; }\n"
  )
  file(WRITE "${lang_dir}/a.cpp"
    "int f(int a, int b) { if (a) { if (b) { return 1; } } return 0; }\n"
  )
  wf_commit("${lang_dir}" base)
  wf_git("${lang_dir}" tag v1)
  file(WRITE "${lang_dir}/a.js"
    "function g(a, b) { if (a) { if (b) { return 1; } } return 0; }\n"
  )
  file(WRITE "${lang_dir}/a.ts"
    "function g(a: number, b: number): number { if (a) { if (b) { return 1; } } return 0; }\n"
  )
  file(WRITE "${lang_dir}/a.c"
    "int g(int a, int b) { if (a) { if (b) { return 1; } } return 0; }\n"
  )
  file(WRITE "${lang_dir}/a.cpp"
    "int g(int a, int b) { if (a) { if (b) { return 1; } } return 0; }\n"
  )
  wf_run_cog("${lang_dir}" . --diff v1 --max-complexity-allowed 2 --color no)
  if(NOT WF_RC EQUAL 0)
    message(FATAL_ERROR "per-language renames should pass, got ${WF_RC}: ${WF_OUT}")
  endif()
  wf_require_contains("${WF_OUT}" "a.js::g" "js function identity")
  wf_require_contains("${WF_OUT}" "a.ts::g" "ts function identity")
  wf_require_contains("${WF_OUT}" "a.c::g" "c function identity")
  wf_require_contains("${WF_OUT}" "a.cpp::g" "cpp function identity")
  wf_require_contains("${WF_OUT}" "replaces a.js::f" "js rename gate")
  wf_require_contains("${WF_OUT}" "replaces a.cpp::f" "cpp rename gate")

  # Diff and snapshot baselines in SARIF and GitLab reports.
  set(report_dir "${work_dir}/reports")
  file(MAKE_DIRECTORY "${report_dir}")
  wf_init_repo("${report_dir}")
  file(WRITE "${report_dir}/mod.py"
    "def old(a, b):\n    if a:\n        if b:\n            return 1\n    return 0\n\n\ndef worse(a, b):\n    if a:\n        if b:\n            return 1\n    return 0\n"
  )
  wf_commit("${report_dir}" base)
  wf_git("${report_dir}" tag v1)
  file(WRITE "${report_dir}/mod.py"
    "def old(a, b):\n    if a:\n        if b:\n            return 1\n    return 0\n\n\ndef worse(a, b):\n    if a:\n        if b:\n            if a:\n                return 1\n    return 0\n"
  )
  wf_run_cog("${report_dir}" mod.py --diff v1 --max-complexity-allowed 2
    --output-format sarif --output-format gitlab --color no)
  if(NOT WF_RC EQUAL 1)
    message(FATAL_ERROR "diff report run should exit 1, got ${WF_RC}")
  endif()
  file(READ "${report_dir}/complexipy-results.sarif" sarif_json)
  wf_require_contains("${sarif_json}" "\"level\": \"error\"" "sarif diff fails")
  wf_require_contains("${sarif_json}" "\"level\": \"note\"" "sarif diff allows")
  wf_require_contains("${sarif_json}" "\"baselineState\": \"updated\""
    "sarif baseline state")
  file(READ "${report_dir}/complexipy-results.gitlab.json" gitlab_json)
  wf_require_contains("${gitlab_json}" "\"severity\": \"major\""
    "gitlab diff major")
  wf_require_contains("${gitlab_json}" "\"severity\": \"info\""
    "gitlab diff info")
else()
  message(STATUS "Skipping git-dependent CLI workflow tests: git not found")
endif()

# A path outside any git repository warns and reports functions as NEW.
set(scratch_base "")
foreach(candidate "$ENV{TMPDIR}" "$ENV{TEMP}" "$ENV{TMP}" "/tmp")
  if(NOT candidate STREQUAL "" AND EXISTS "${candidate}")
    set(scratch_base "${candidate}")
    break()
  endif()
endforeach()
if(scratch_base STREQUAL "")
  set(scratch_base "${CMAKE_CURRENT_BINARY_DIR}")
endif()
string(RANDOM LENGTH 8 ALPHABET "0123456789abcdef" scratch_suffix)
set(outside_dir "${scratch_base}/cognity_workflows_nongit_${scratch_suffix}")
file(REMOVE_RECURSE "${outside_dir}")
file(MAKE_DIRECTORY "${outside_dir}")

set(outside_is_repo FALSE)
if(GIT_EXECUTABLE)
  execute_process(
    COMMAND "${GIT_EXECUTABLE}" -C "${outside_dir}" rev-parse
      --is-inside-work-tree
    RESULT_VARIABLE outside_rc
    OUTPUT_VARIABLE outside_out
    ERROR_QUIET
  )
  if(outside_rc EQUAL 0 AND outside_out MATCHES "true")
    set(outside_is_repo TRUE)
  endif()
endif()

if(NOT outside_is_repo)
  file(WRITE "${outside_dir}/loose.py"
    "def f(x):\n    if x:\n        if x:\n            return 1\n    return 0\n"
  )
  wf_run_cog("${outside_dir}" loose.py --diff-only HEAD
    --max-complexity-allowed 5 --color no)
  if(NOT WF_RC EQUAL 0)
    message(FATAL_ERROR "non-git diff below threshold should exit 0, got ${WF_RC}: ${WF_ERR}")
  endif()
  wf_require_contains("${WF_ERR}"
    "is not inside a git repository, so all its functions report as NEW."
    "non-git warning")
  wf_require_contains("${WF_OUT}" "NEW" "non-git reports NEW")
  wf_run_cog("${outside_dir}" loose.py --staged
    --max-complexity-allowed 1 --color no)
  if(NOT WF_RC EQUAL 0)
    message(FATAL_ERROR "staged outside git should not gate, got ${WF_RC}")
  endif()
  wf_require_contains("${WF_ERR}" "--staged requires a git repository"
    "staged outside git warning")
else()
  message(STATUS "Skipping non-git diff test: no directory outside a git repository")
endif()

file(REMOVE_RECURSE "${outside_dir}")
file(REMOVE_RECURSE "${work_dir}")
