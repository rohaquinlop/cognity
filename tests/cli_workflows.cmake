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
if(NOT EXISTS "${snap_dir}/cognity-snapshot.json")
  message(FATAL_ERROR "snapshot create did not write cognity-snapshot.json")
endif()
if(EXISTS "${snap_dir}/complexipy-snapshot.json")
  message(FATAL_ERROR "default snapshot create wrote complexipy-snapshot.json")
endif()
file(READ "${snap_dir}/cognity-snapshot.json" snap_json)
wf_require_contains("${snap_json}" "\"path\": \"a.py\"" "snapshot create")
wf_require_contains("${snap_json}" "\"path\": \"b.py\"" "snapshot create")

# A partial run preserves entries for files outside the run.
wf_run_cog("${snap_dir}" a.py --max-complexity-allowed 2 --color no)
if(NOT WF_RC EQUAL 0)
  message(FATAL_ERROR "partial snapshot run failed: ${WF_RC}: ${WF_ERR}")
endif()
file(READ "${snap_dir}/cognity-snapshot.json" snap_json)
wf_require_contains("${snap_json}" "\"path\": \"b.py\""
  "snapshot preserves files outside the run")
wf_require_contains("${snap_json}" "\"name\": \"g\"" "snapshot preserves")

# A deleted file leaves the snapshot when it is rewritten.
file(REMOVE "${snap_dir}/b.py")
wf_run_cog("${snap_dir}" a.py --max-complexity-allowed 2 --color no)
if(NOT WF_RC EQUAL 0)
  message(FATAL_ERROR "snapshot rewrite after delete failed: ${WF_RC}: ${WF_ERR}")
endif()
file(READ "${snap_dir}/cognity-snapshot.json" snap_json)
wf_require_absent("${snap_json}" "\"path\": \"b.py\""
  "snapshot drops deleted files")

# Compatibility mode uses the Complexipy snapshot filename.
set(snap_compat_dir "${work_dir}/snapshot_compat")
file(MAKE_DIRECTORY "${snap_compat_dir}")
file(WRITE "${snap_compat_dir}/mod.py"
  "def f(x):\n    if x:\n        if x:\n            return 1\n    return 0\n"
)
wf_run_cog("${snap_compat_dir}" mod.py --snapshot-create --compat complexipy
  --max-complexity-allowed 2 --color no)
if(NOT WF_RC EQUAL 0)
  message(FATAL_ERROR "compat snapshot create failed: ${WF_RC}: ${WF_ERR}")
endif()
if(NOT EXISTS "${snap_compat_dir}/complexipy-snapshot.json")
  message(FATAL_ERROR "compat snapshot create did not write complexipy-snapshot.json")
endif()
if(EXISTS "${snap_compat_dir}/cognity-snapshot.json")
  message(FATAL_ERROR "compat snapshot create wrote cognity-snapshot.json")
endif()
file(READ "${snap_compat_dir}/complexipy-snapshot.json" compat_snap_json)
wf_require_contains("${compat_snap_json}" "\"name\": \"f\""
  "compat snapshot content")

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

# Snapshot symlinks fail closed, corrupt files fail, and atomic writes do not
# follow predictable temporary symlinks.
set(snap_safety_dir "${work_dir}/snapshot_safety")
file(MAKE_DIRECTORY "${snap_safety_dir}")
file(WRITE "${snap_safety_dir}/mod.py"
  "def f(x):\n    if x:\n        if x:\n            return 1\n    return 0\n"
)
if(NOT WIN32)
  set(outside_snap "${work_dir}/outside_snapshot.json")
  file(WRITE "${outside_snap}" "[]\n")
  file(CREATE_LINK "${outside_snap}"
    "${snap_safety_dir}/cognity-snapshot.json" SYMBOLIC)
  wf_run_cog("${snap_safety_dir}" mod.py --max-complexity-allowed 2 --color no)
  if(NOT WF_RC EQUAL 1)
    message(FATAL_ERROR "snapshot symlink outside project should fail, got ${WF_RC}")
  endif()
  wf_require_contains("${WF_ERR}" "resolves outside the project directory"
    "snapshot symlink safety")
  file(REMOVE "${snap_safety_dir}/cognity-snapshot.json")
  set(victim_snap "${work_dir}/snapshot_victim.txt")
  file(WRITE "${victim_snap}" "keep\n")
  file(CREATE_LINK "${victim_snap}"
    "${snap_safety_dir}/cognity-snapshot.json.tmp" SYMBOLIC)
  wf_run_cog("${snap_safety_dir}" mod.py --snapshot-create
    --max-complexity-allowed 2 --color no)
  if(NOT WF_RC EQUAL 0)
    message(FATAL_ERROR "snapshot create with temp symlink failed: ${WF_RC}: ${WF_ERR}")
  endif()
  file(READ "${victim_snap}" victim_content)
  if(NOT victim_content STREQUAL "keep\n")
    message(FATAL_ERROR "snapshot write followed a temporary symlink: ${victim_content}")
  endif()
  if(NOT EXISTS "${snap_safety_dir}/cognity-snapshot.json")
    message(FATAL_ERROR "snapshot create did not write the snapshot")
  endif()
endif()
file(WRITE "${snap_safety_dir}/cognity-snapshot.json" "{not json")
wf_run_cog("${snap_safety_dir}" mod.py --max-complexity-allowed 2 --color no)
if(NOT WF_RC EQUAL 1)
  message(FATAL_ERROR "corrupt snapshot should fail, got ${WF_RC}")
endif()
wf_require_contains("${WF_ERR}" "Failed to parse snapshot JSON"
  "corrupt snapshot error")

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
file(READ "${dup_dir}/cognity-snapshot.json" dup_json)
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
file(READ "${cache_dir}/mycache/CACHEDIR.TAG" cache_tag)
wf_require_contains("${cache_tag}" "created by cognity" "default cache tag")
wf_require_absent("${cache_tag}" "complexipy" "default cache tag")
file(READ "${cache_dir}/mycache/README.md" cache_readme)
wf_require_contains("${cache_readme}" "# cognity cache directory #"
  "default cache readme")
wf_require_contains("${cache_readme}" "cognity's cache" "default cache readme")
wf_require_absent("${cache_readme}" "complexipy" "default cache readme")
file(READ "${cache_dir}/mycache/v/cache/functions" cache_json)
wf_require_contains("${cache_json}" "\"entries\"" "cache store")
# Cache entries serialize keys alphabetically and compactly via
# nlohmann::json.
wf_require_contains("${cache_json}"
  "\"complexity\":3,\"file_name\":\"mod.py\",\"function_name\":\"f\""
  "cache data")
file(WRITE "${cache_dir}/mod.py"
  "def f(x):\n    if x:\n        if x:\n            if x:\n                return 1\n    return 0\n"
  "def g(x):\n    if x:\n        if x:\n            return 1\n    return 0\n"
)
wf_run_cog("${cache_dir}" mod.py --max-complexity-allowed 2
  --cache-dir mycache --color no)
if(NOT WF_RC EQUAL 1)
  message(FATAL_ERROR "cache second run should exit 1, got ${WF_RC}")
endif()
wf_require_contains("${WF_OUT}" "(last: 3" "cache delta note")
wf_require_contains("${WF_OUT}" "(new, Δ = +3)" "cache new delta note")
file(READ "${cache_dir}/mycache/v/cache/functions" cache_json)
wf_require_contains("${cache_json}" "\"complexity\":6" "cache updated")
wf_require_contains("${cache_json}"
  "\"complexity\":3,\"file_name\":\"mod.py\",\"function_name\":\"g\""
  "cache new complexity")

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

# Cache keys normalize and sort targets; malformed cache entries are skipped
# and malformed store JSON is replaced with a valid store.
set(cache_edges_dir "${work_dir}/cache_edges")
file(MAKE_DIRECTORY "${cache_edges_dir}")
file(WRITE "${cache_edges_dir}/a.py"
  "def f(x):\n    if x:\n        return 1\n    return 0\n"
)
file(WRITE "${cache_edges_dir}/b.py"
  "def g(x):\n    if x:\n        if x:\n            return 1\n    return 0\n"
)
wf_run_cog("${cache_edges_dir}" b.py a.py --max-complexity-allowed 0
  --cache-dir store --color no)
if(NOT WF_RC EQUAL 1)
  message(FATAL_ERROR "cache edge first run should exit 1, got ${WF_RC}")
endif()
file(WRITE "${cache_edges_dir}/a.py"
  "def f(x):\n    if x:\n        if x:\n            return 1\n    return 0\n"
)
wf_run_cog("${cache_edges_dir}" ./a.py b.py --max-complexity-allowed 0
  --cache-dir store --color no)
if(NOT WF_RC EQUAL 1)
  message(FATAL_ERROR "cache edge second run should exit 1, got ${WF_RC}")
endif()
wf_require_contains("${WF_OUT}" "(last: 1" "cache normalized target key")
file(READ "${cache_edges_dir}/store/v/cache/functions" cache_edges_json)
string(REGEX MATCHALL "\"targets\"" target_count "${cache_edges_json}")
list(LENGTH target_count target_count_len)
if(NOT target_count_len EQUAL 1)
  message(FATAL_ERROR "cache key should keep one entry: ${cache_edges_json}")
endif()
string(REPLACE "\"complexity\":3" "\"complexity\":true"
  cache_malformed "${cache_edges_json}")
file(WRITE "${cache_edges_dir}/store/v/cache/functions" "${cache_malformed}")
wf_run_cog("${cache_edges_dir}" a.py --max-complexity-allowed 0
  --cache-dir store --color no)
if(NOT WF_RC EQUAL 1)
  message(FATAL_ERROR "cache malformed entry run should exit 1, got ${WF_RC}")
endif()
wf_require_absent("${WF_OUT}" "(last:" "malformed cache entries skipped")
file(READ "${cache_edges_dir}/store/v/cache/functions" cache_edges_json)
wf_require_contains("${cache_edges_json}" "\"complexity\":3"
  "malformed cache entry rewritten")
file(WRITE "${cache_edges_dir}/store/v/cache/functions" "not json")
wf_run_cog("${cache_edges_dir}" a.py --max-complexity-allowed 0
  --cache-dir store --color no)
if(NOT WF_RC EQUAL 1)
  message(FATAL_ERROR "cache malformed store run should exit 1, got ${WF_RC}")
endif()
file(READ "${cache_edges_dir}/store/v/cache/functions" cache_edges_json)
wf_require_contains("${cache_edges_json}" "\"entries\""
  "malformed cache store replaced")
wf_require_contains("${cache_edges_json}" "\"complexity\":3"
  "malformed cache store rewritten")

# Default cache directory name and support files.
set(default_cache_dir "${work_dir}/cache_default_dir")
file(MAKE_DIRECTORY "${default_cache_dir}")
file(WRITE "${default_cache_dir}/mod.py"
  "def f(x):\n    if x:\n        return 1\n    return 0\n"
)
wf_run_cog("${default_cache_dir}" mod.py --max-complexity-allowed 5 --color no)
if(NOT WF_RC EQUAL 0)
  message(FATAL_ERROR "default cache dir run failed: ${WF_RC}: ${WF_ERR}")
endif()
foreach(path ".gitignore" "CACHEDIR.TAG" "README.md" "v/cache/functions")
  if(NOT EXISTS "${default_cache_dir}/.cognity_cache/${path}")
    message(FATAL_ERROR "default cache did not create .cognity_cache/${path}")
  endif()
endforeach()
if(EXISTS "${default_cache_dir}/.complexipy_cache")
  message(FATAL_ERROR "default cache created .complexipy_cache")
endif()
file(READ "${default_cache_dir}/.cognity_cache/CACHEDIR.TAG" default_cache_tag)
wf_require_contains("${default_cache_tag}" "created by cognity"
  "default cache dir tag")
wf_require_absent("${default_cache_tag}" "complexipy" "default cache dir tag")
file(READ "${default_cache_dir}/.cognity_cache/README.md" default_cache_readme)
wf_require_contains("${default_cache_readme}" "# cognity cache directory #"
  "default cache dir readme")
wf_require_contains("${default_cache_readme}" "cognity's cache"
  "default cache dir readme")
wf_require_absent("${default_cache_readme}" "complexipy"
  "default cache dir readme")

# Compatibility cache directory name and support files.
set(compat_cache_dir "${work_dir}/cache_compat_dir")
file(MAKE_DIRECTORY "${compat_cache_dir}")
file(WRITE "${compat_cache_dir}/mod.py"
  "def f(x):\n    if x:\n        return 1\n    return 0\n"
)
wf_run_cog("${compat_cache_dir}" mod.py --max-complexity-allowed 5
  --compat complexipy --color no)
if(NOT WF_RC EQUAL 0)
  message(FATAL_ERROR "compat cache dir run failed: ${WF_RC}: ${WF_ERR}")
endif()
foreach(path ".gitignore" "CACHEDIR.TAG" "README.md" "v/cache/functions")
  if(NOT EXISTS "${compat_cache_dir}/.complexipy_cache/${path}")
    message(FATAL_ERROR "compat cache did not create .complexipy_cache/${path}")
  endif()
endforeach()
if(EXISTS "${compat_cache_dir}/.cognity_cache")
  message(FATAL_ERROR "compat cache created .cognity_cache")
endif()
file(READ "${compat_cache_dir}/.complexipy_cache/CACHEDIR.TAG" compat_cache_tag)
wf_require_contains("${compat_cache_tag}" "created by complexipy"
  "compat cache dir tag")
wf_require_absent("${compat_cache_tag}" "cognity" "compat cache dir tag")
file(READ "${compat_cache_dir}/.complexipy_cache/README.md" compat_cache_readme)
wf_require_contains("${compat_cache_readme}" "# complexipy cache directory #"
  "compat cache dir readme")
wf_require_contains("${compat_cache_readme}" "complexipy's cache"
  "compat cache dir readme")
wf_require_absent("${compat_cache_readme}" "cognity"
  "compat cache dir readme")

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
  wf_run_cog("${rename_dir}" mod.py --diff v1 --diff-only v1
    --max-complexity-allowed 2 --color no)
  if(NOT WF_RC EQUAL 1)
    message(FATAL_ERROR "both diff flags should use diff-only, got ${WF_RC}")
  endif()
  wf_require_contains("${WF_ERR}"
    "--diff and --diff-only both set. Using --diff-only (visual only, no enforcement)."
    "both diff flags warning")
  wf_require_absent("${WF_OUT}" "Gate:" "both diff flags diff-only gate")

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

  # Nested repositories compare at the outer repository's gitlink pin.
  set(nested_dir "${work_dir}/nested")
  file(MAKE_DIRECTORY "${nested_dir}/sub")
  wf_init_repo("${nested_dir}/sub")
  file(WRITE "${nested_dir}/sub/a.py" "def f(x):\n    return x\n")
  wf_commit("${nested_dir}/sub" "flat")
  wf_init_repo("${nested_dir}")
  wf_commit("${nested_dir}" "pin sub")
  file(WRITE "${nested_dir}/sub/a.py"
    "def f(x):\n    if x:\n        return 1\n    return 0\n")
  wf_commit("${nested_dir}/sub" "branch")
  wf_run_cog("${nested_dir}" sub/a.py --diff HEAD
    --max-complexity-allowed 0 --color no)
  if(NOT WF_RC EQUAL 1)
    message(FATAL_ERROR "nested pinned regression should fail, got ${WF_RC}: ${WF_OUT}")
  endif()
  wf_require_contains("${WF_OUT}" "REGRESSED" "nested pinned regression")
  wf_require_contains("${WF_OUT}" "sub/a.py::f" "nested pinned location")
  wf_run_cog("${nested_dir}/sub" a.py --diff HEAD
    --max-complexity-allowed 0 --color no)
  if(NOT WF_RC EQUAL 0)
    message(FATAL_ERROR "nested repo invoked inside should use own ref: ${WF_RC}: ${WF_OUT}")
  endif()
  wf_require_contains("${WF_OUT}" "No functions changed" "nested own ref")

  # An unpinned nested repository reports NEW with a warning.
  set(unpinned_dir "${work_dir}/unpinned")
  file(MAKE_DIRECTORY "${unpinned_dir}")
  wf_init_repo("${unpinned_dir}")
  file(WRITE "${unpinned_dir}/README.md" "placeholder\n")
  wf_commit("${unpinned_dir}" "initial")
  file(MAKE_DIRECTORY "${unpinned_dir}/sub")
  wf_init_repo("${unpinned_dir}/sub")
  file(WRITE "${unpinned_dir}/sub/a.py"
    "def f(x):\n    if x:\n        return 1\n    return 0\n")
  wf_commit("${unpinned_dir}/sub" "branch")
  wf_git("${unpinned_dir}" add sub)
  wf_run_cog("${unpinned_dir}" sub/a.py --diff HEAD
    --max-complexity-allowed 0 --color no)
  if(NOT WF_RC EQUAL 1)
    message(FATAL_ERROR "unpinned nested repo should be NEW, got ${WF_RC}")
  endif()
  wf_require_contains("${WF_OUT}" "NEW" "unpinned new")
  wf_require_contains("${WF_ERR}"
    "sits inside another repository but is not pinned there at \"HEAD\""
    "unpinned warning")
  wf_require_contains("${WF_ERR}" "analyzed file(s) report as NEW"
    "unpinned warning tail")

  # A nested repository whose gitlink is only in outer HEAD, not the index,
  # still compares at the outer commit's pin.
  set(index_removed_dir "${work_dir}/nested_index_removed")
  file(MAKE_DIRECTORY "${index_removed_dir}/sub")
  wf_init_repo("${index_removed_dir}/sub")
  file(WRITE "${index_removed_dir}/sub/a.py" "def f(x):\n    return x\n")
  wf_commit("${index_removed_dir}/sub" "flat")
  wf_init_repo("${index_removed_dir}")
  wf_commit("${index_removed_dir}" "pin sub")
  file(WRITE "${index_removed_dir}/sub/a.py"
    "def f(x):\n    if x:\n        return 1\n    return 0\n")
  wf_commit("${index_removed_dir}/sub" "branch")
  wf_git("${index_removed_dir}" rm --cached sub)
  wf_run_cog("${index_removed_dir}" sub/a.py --diff HEAD
    --max-complexity-allowed 0 --color no)
  if(NOT WF_RC EQUAL 1)
    message(FATAL_ERROR "index-removed nested repo should use outer pin, got ${WF_RC}: ${WF_OUT}")
  endif()
  wf_require_contains("${WF_OUT}" "REGRESSED"
    "index-removed nested pin regression")
  wf_require_contains("${WF_OUT}" "sub/a.py::f"
    "index-removed nested pin location")
  wf_require_absent("${WF_ERR}" "is not pinned there"
    "index-removed nested pin warning")

  # An untracked nested repository is not pinned and reports NEW.
  set(untracked_dir "${work_dir}/nested_untracked")
  file(MAKE_DIRECTORY "${untracked_dir}")
  wf_init_repo("${untracked_dir}")
  file(WRITE "${untracked_dir}/README.md" "placeholder\n")
  wf_commit("${untracked_dir}" "initial")
  file(MAKE_DIRECTORY "${untracked_dir}/sub")
  wf_init_repo("${untracked_dir}/sub")
  file(WRITE "${untracked_dir}/sub/a.py"
    "def f(x):\n    if x:\n        return 1\n    return 0\n")
  wf_commit("${untracked_dir}/sub" "branch")
  wf_run_cog("${untracked_dir}" sub/a.py --diff HEAD
    --max-complexity-allowed 0 --color no)
  if(NOT WF_RC EQUAL 1)
    message(FATAL_ERROR "untracked nested repo should be NEW, got ${WF_RC}: ${WF_OUT}")
  endif()
  wf_require_contains("${WF_OUT}" "NEW" "untracked nested new")
  wf_require_contains("${WF_ERR}"
    "sits inside another repository but is not pinned there at \"HEAD\""
    "untracked nested warning")
  wf_require_contains("${WF_ERR}" "analyzed file(s) report as NEW"
    "untracked nested warning tail")

  # A pinned commit missing from the nested repository reports NEW.
  set(pinned_missing_dir "${work_dir}/pinned_missing")
  file(MAKE_DIRECTORY "${pinned_missing_dir}")
  wf_init_repo("${pinned_missing_dir}")
  file(WRITE "${pinned_missing_dir}/README.md" "placeholder\n")
  wf_commit("${pinned_missing_dir}" "initial")
  file(MAKE_DIRECTORY "${pinned_missing_dir}/sub")
  wf_init_repo("${pinned_missing_dir}/sub")
  file(WRITE "${pinned_missing_dir}/sub/a.py"
    "def f(x):\n    if x:\n        return 1\n    return 0\n")
  wf_commit("${pinned_missing_dir}/sub" "branch")
  string(REPEAT "1" 40 missing_commit)
  wf_git("${pinned_missing_dir}" update-index --add --cacheinfo
    "160000,${missing_commit},sub")
  wf_git("${pinned_missing_dir}" commit -q -m "pin missing")
  wf_run_cog("${pinned_missing_dir}" sub/a.py --diff HEAD
    --max-complexity-allowed 0 --color no)
  if(NOT WF_RC EQUAL 1)
    message(FATAL_ERROR "missing pinned commit should be NEW, got ${WF_RC}")
  endif()
  wf_require_contains("${WF_OUT}" "NEW" "pinned missing new")
  wf_require_contains("${WF_ERR}"
    "is pinned at \"HEAD\" to commit ${missing_commit}, which it does not have"
    "pinned missing warning")
  wf_require_contains("${WF_ERR}" "analyzed file(s) report as NEW"
    "pinned missing warning tail")

  # Non-Python ignore markers use // and /* */ comment syntax and strip
  # markers before matching hidden functions.
  set(marker_diff_dir "${work_dir}/marker_diff")
  file(MAKE_DIRECTORY "${marker_diff_dir}")
  wf_init_repo("${marker_diff_dir}")
  file(WRITE "${marker_diff_dir}/a.js"
    "function f(x) { return x; } // cognity: ignore\nfunction g(x) { return x; }\n"
  )
  wf_commit("${marker_diff_dir}" base)
  file(WRITE "${marker_diff_dir}/a.js"
    "function f(x) { return x; } /* complexipy: ignore */\nfunction g(x) { return x; } // noqa: complexipy\n"
  )
  wf_run_cog("${marker_diff_dir}" a.js --diff-only HEAD
    --max-complexity-allowed 0 --color no)
  if(NOT WF_RC EQUAL 0)
    message(FATAL_ERROR "non-Python marker diff failed: ${WF_RC}: ${WF_OUT}${WF_ERR}")
  endif()
  wf_require_contains("${WF_OUT}" "Hidden by an ignore comment now"
    "non-Python marker report")
  wf_require_contains("${WF_OUT}" "a.js:2 g" "non-Python marker line")
  wf_require_absent("${WF_OUT}" "a.js:1 f" "non-Python marker stripped")
  wf_require_absent("${WF_OUT}" "REMOVED" "non-Python marker not removed")

  # Rust ignore markers use // and /* */ comments and strip before matching.
  set(rust_marker_dir "${work_dir}/rust_marker_diff")
  file(MAKE_DIRECTORY "${rust_marker_dir}")
  wf_init_repo("${rust_marker_dir}")
  file(WRITE "${rust_marker_dir}/a.rs"
    "fn f(x: i32) -> i32 { x } // cognity: ignore\n"
    "fn g(x: i32) -> i32 { x }\n"
  )
  wf_commit("${rust_marker_dir}" base)
  file(WRITE "${rust_marker_dir}/a.rs"
    "fn f(x: i32) -> i32 { x } /* complexipy: ignore */\n"
    "fn g(x: i32) -> i32 { x } // noqa: complexipy\n"
  )
  wf_run_cog("${rust_marker_dir}" a.rs --diff-only HEAD
    --max-complexity-allowed 0 --color no)
  if(NOT WF_RC EQUAL 0)
    message(FATAL_ERROR "rust marker diff failed: ${WF_RC}: ${WF_OUT}${WF_ERR}")
  endif()
  wf_require_contains("${WF_OUT}" "Hidden by an ignore comment now"
    "rust marker report")
  wf_require_contains("${WF_OUT}" "a.rs:2 g" "rust marker line")
  wf_require_absent("${WF_OUT}" "a.rs:1 f" "rust marker stripped")
  wf_require_absent("${WF_OUT}" "REMOVED" "rust marker not removed")

  # Force-excluded explicit paths do not appear as REMOVED in diff or affect
  # cache keys, and empty non-staged diff reports are skipped.
  set(excluded_diff_dir "${work_dir}/excluded_diff")
  file(MAKE_DIRECTORY "${excluded_diff_dir}/migrations")
  wf_init_repo("${excluded_diff_dir}")
  file(WRITE "${excluded_diff_dir}/keep.py" "def k(x):\n    return x\n")
  file(WRITE "${excluded_diff_dir}/migrations/m.py"
    "def gone(x):\n    if x:\n        return 1\n    return 0\n")
  wf_commit("${excluded_diff_dir}" base)
  wf_git("${excluded_diff_dir}" tag v1)
  wf_git("${excluded_diff_dir}" rm --cached migrations/m.py)
  wf_run_cog("${excluded_diff_dir}" migrations/m.py --exclude "migrations/**"
    --force-exclude --staged --max-complexity-allowed 10 --color no)
  if(NOT WF_RC EQUAL 0)
    message(FATAL_ERROR "force-excluded staged deletion failed: ${WF_RC}: ${WF_ERR}")
  endif()
  wf_require_absent("${WF_OUT}" "REMOVED" "force-excluded staged deletion")
  wf_require_absent("${WF_OUT}" "migrations/m.py" "force-excluded staged path")
  wf_run_cog("${excluded_diff_dir}" migrations/m.py --exclude "migrations/**"
    --force-exclude --diff v1 --max-complexity-allowed 10 --color no)
  if(NOT WF_RC EQUAL 0)
    message(FATAL_ERROR "force-excluded diff failed: ${WF_RC}: ${WF_ERR}")
  endif()
  wf_require_absent("${WF_OUT}" "Complexity diff" "empty diff report skipped")
  wf_require_absent("${WF_OUT}" "No functions changed" "empty diff report skipped")
  wf_run_cog("${excluded_diff_dir}" keep.py migrations/m.py
    --exclude "migrations/**" --force-exclude --max-complexity-allowed 10
    --cache-dir cache --color no)
  if(NOT WF_RC EQUAL 0)
    message(FATAL_ERROR "force-excluded cache first run failed: ${WF_RC}: ${WF_ERR}")
  endif()
  wf_run_cog("${excluded_diff_dir}" keep.py --max-complexity-allowed 10
    --cache-dir cache --color no)
  if(NOT WF_RC EQUAL 0)
    message(FATAL_ERROR "force-excluded cache second run failed: ${WF_RC}: ${WF_ERR}")
  endif()
  file(READ "${excluded_diff_dir}/cache/v/cache/functions" excluded_cache_json)
  string(REGEX MATCHALL "\"targets\"" excluded_target_count
    "${excluded_cache_json}")
  list(LENGTH excluded_target_count excluded_target_count_len)
  if(NOT excluded_target_count_len EQUAL 1)
    message(FATAL_ERROR "force-excluded path should not affect cache key: ${excluded_cache_json}")
  endif()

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

  # Top-level staged and diff_only keys are ignored.
  set(config_top_dir "${work_dir}/config_top_keys")
  file(MAKE_DIRECTORY "${config_top_dir}")
  file(WRITE "${config_top_dir}/mod.py"
    "def f(x):\n    if x:\n        if x:\n            return 1\n    return 0\n"
  )
  file(WRITE "${config_top_dir}/complexipy.toml"
    "staged = true\ndiff_only = \"HEAD\"\n"
  )
  wf_run_cog("${config_top_dir}" mod.py --max-complexity-allowed 2 --color no)
  if(NOT WF_RC EQUAL 1)
    message(FATAL_ERROR "top-level staged/diff_only should be ignored, got ${WF_RC}: ${WF_ERR}")
  endif()
  wf_require_absent("${WF_ERR}" "Warning:"
    "top-level staged/diff_only ignored")
  wf_require_absent("${WF_OUT}" "NEW" "top-level diff_only ignored")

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
  file(READ "${report_dir}/cognity-results.sarif" sarif_json)
  wf_require_contains("${sarif_json}" "\"level\": \"error\"" "sarif diff fails")
  wf_require_contains("${sarif_json}" "\"level\": \"note\"" "sarif diff allows")
  wf_require_contains("${sarif_json}" "\"baselineState\": \"updated\""
    "sarif baseline state")
  file(READ "${report_dir}/cognity-results.gitlab.json" gitlab_json)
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

# Parallel workers preserve file order in JSON rows and stderr errors.
set(order_dir "${work_dir}/order")
file(MAKE_DIRECTORY "${order_dir}")
set(order_files z.py b.py m.py a.py y.py c.py x.py d.py)
foreach(name ${order_files})
  string(REPLACE ".py" "" stem "${name}")
  file(WRITE "${order_dir}/${name}"
    "def fn_${stem}(x):\n    if x:\n        return 1\n    return 0\n"
  )
endforeach()
wf_run_cog("${order_dir}" ${order_files} -json --color no)
if(NOT WF_RC EQUAL 0)
  message(FATAL_ERROR "multi-file JSON run failed: ${WF_RC}: ${WF_ERR}")
endif()
set(prev_pos -1)
foreach(name ${order_files})
  string(FIND "${WF_OUT}" "\"path\": \"${name}\"" pos)
  if(pos EQUAL -1 OR pos LESS prev_pos)
    message(FATAL_ERROR "JSON row order mismatch for ${name}: ${WF_OUT}")
  endif()
  set(prev_pos ${pos})
endforeach()
string(ASCII 255 254 bad_bytes)
file(WRITE "${order_dir}/bad_b.py" "${bad_bytes}\n")
file(WRITE "${order_dir}/bad_a.py" "${bad_bytes}\n")
file(WRITE "${order_dir}/z2.py"
  "def fn_z2(x):\n    if x:\n        return 1\n    return 0\n"
)
file(WRITE "${order_dir}/a2.py"
  "def fn_a2(x):\n    if x:\n        return 1\n    return 0\n"
)
wf_run_cog("${order_dir}" z2.py bad_b.py a2.py bad_a.py -json --color no)
if(WF_RC EQUAL 0)
  message(FATAL_ERROR "invalid UTF-8 files should fail the run")
endif()
set(prev_pos -1)
foreach(name bad_b.py bad_a.py)
  string(FIND "${WF_ERR}" "Failed to process ${name}" pos)
  if(pos EQUAL -1 OR pos LESS prev_pos)
    message(FATAL_ERROR "stderr error order mismatch for ${name}: ${WF_ERR}")
  endif()
  set(prev_pos ${pos})
endforeach()
string(FIND "${WF_OUT}" "\"path\": \"z2.py\"" z2_pos)
string(FIND "${WF_OUT}" "\"path\": \"a2.py\"" a2_pos)
if(z2_pos EQUAL -1 OR a2_pos EQUAL -1 OR z2_pos GREATER a2_pos)
  message(FATAL_ERROR "JSON order with failed files mismatch: ${WF_OUT}")
endif()

# Diff coverage reuses cached ignore stacks across nested parents.
set(cov_dir "${work_dir}/ignore_cache")
file(MAKE_DIRECTORY "${cov_dir}")
wf_init_repo("${cov_dir}")
file(MAKE_DIRECTORY "${cov_dir}/sub/deep")
file(WRITE "${cov_dir}/sub/.gitignore" "skip_sub.py\n")
file(WRITE "${cov_dir}/sub/deep/.gitignore" "skip_deep.py\n")
foreach(rel keep.py sub/skip_sub.py sub/keep_sub.py
            sub/deep/skip_deep.py sub/deep/keep_deep.py)
  string(REPLACE "/" "_" stem "${rel}")
  string(REPLACE ".py" "" stem "${stem}")
  file(WRITE "${cov_dir}/${rel}"
    "def fn_${stem}(x):\n    if x:\n        return 1\n    return 0\n"
  )
endforeach()
wf_commit("${cov_dir}" initial)
file(APPEND "${cov_dir}/keep.py" "\n# changed\n")
file(APPEND "${cov_dir}/sub/skip_sub.py" "\n# changed\n")
file(APPEND "${cov_dir}/sub/keep_sub.py" "\n# changed\n")
file(APPEND "${cov_dir}/sub/deep/skip_deep.py" "\n# changed\n")
file(APPEND "${cov_dir}/sub/deep/keep_deep.py" "\n# changed\n")
wf_run_cog("${cov_dir}" . --diff-only HEAD -json --color no)
if(NOT WF_RC EQUAL 0)
  message(FATAL_ERROR "ignore cache diff run failed: ${WF_RC}: ${WF_ERR}")
endif()
foreach(name keep.py sub/keep_sub.py sub/deep/keep_deep.py)
  wf_require_contains("${WF_OUT}" "\"path\": \"${name}\"" "ignore cache keeps")
endforeach()
foreach(name sub/skip_sub.py sub/deep/skip_deep.py)
  wf_require_absent("${WF_OUT}" "\"path\": \"${name}\"" "ignore cache skips")
endforeach()

file(REMOVE_RECURSE "${outside_dir}")
file(REMOVE_RECURSE "${work_dir}")
