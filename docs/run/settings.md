# Settings

Cognity loads one config file from the invocation directory. It uses the first
valid file and does not merge files.

## Search order

1. `cognity.toml`
2. `complexipy.toml`
3. `.complexipy.toml`
4. `pyproject.toml` under `[tool.complexipy]`

The compatibility names stay accepted in both modes. With
`--compat complexipy` (or `--compat=complexipy`), the order becomes
`complexipy.toml`, `.complexipy.toml`, `pyproject.toml` under
`[tool.complexipy]`, then `cognity.toml`.

A lower-precedence file with settings produces a shadow warning. An invalid or
skipped file warns and falls through to the next candidate. CLI flags override
config values.

Config paths must stay inside the invocation directory unless you pass them on
the command line. Config `paths`, `output`, and `cache-dir` must stay inside the
invocation directory. Use `--config <path>` for one specific file and
`--isolated` to skip config loading.

## Example file

```toml
# cognity.toml
paths = ["src", "include"]
exclude = ["node_modules", "dist"]
max-complexity-allowed = 15
detail = "normal" # or "low"
sort = "asc" # asc, desc, or file_name
color = "auto" # auto, yes, or no
languages = ["py", "js", "ts", "c", "cpp", "rust"]
failed = false
output-format = ["json"]
output = "reports/cognity.json"
no-ignore = false
report-ignored = false
force-exclude = false
check-script = false # include module scope and <module> row
snapshot-create = false # rewrite cognity-snapshot.json on each run
snapshot-ignore = false # skip snapshot checks
cache-dir = ".cognity_cache"

[lsp]
diagnostics = true # publish warnings for functions above the threshold
diagnostic-range = "name" # name or function
workspace-diagnostics = false # also analyze files that are not open
```

`cognity.toml` accepts these keys and snake_case names such as
`max_complexity`. The compatibility names accept the same schema in both modes.

## Keys

| Key | Default | Behavior |
| -- | -- | -- |
| `paths` | `[]` | Folders to analyze. |
| `exclude` | `[]` | Glob patterns to exclude. |
| `max-complexity-allowed` | `15` | Functions strictly above this fail. |
| `detail` | `"normal"` | Output detail: `low` or `normal`. |
| `sort` | `"asc"` | Sort order: `asc`, `desc`, or `file_name`. |
| `color` | `"auto"` | Color mode: `auto`, `yes`, or `no`. |
| `languages` | all | Language filter such as `["py", "js"]`. |
| `failed` | `false` | Show only functions over the threshold. |
| `output-format` | `[]` | `csv`, `json`, `gitlab`, `sarif`. |
| `output` | unset | Report path or directory. |
| `no-ignore` | `false` | Score functions that markers suppress. |
| `report-ignored` | `false` | Report inline markers. |
| `force-exclude` | `false` | Apply excludes to explicit file arguments. |
| `check-script` | `false` | Include module scope and the `<module>` row. |
| `snapshot-create` | `false` | Rewrite `cognity-snapshot.json` on each run. |
| `snapshot-ignore` | `false` | Skip snapshot checks. |
| `cache-dir` | `".cognity_cache"` | Per-function cache directory. |
| `select` | unset | Rule selection for the Python rule provider. |
| `ignore` | unset | Rule ignore list for the Python rule provider. |

`select` and `ignore` configure rule selection. `--suggest-refactors`, `--fix`,
`--dry-run`, and `--explain` are CLI-only; config keys with those names are
ignored.

## Diff section

```toml
[diff]
branch = "main" # default reference for --diff and --diff-only
staged = true # compare staged changes by default
```

`branch = ""` disables the section, including `staged`. Only `[diff] branch`
and `[diff] staged` apply; top-level `staged` and `diff_only` keys are ignored.
CLI flags override config values.

`snapshot-create = true`, `[diff] branch`, and `[diff] staged` print a warning
when they change the exit-code gate, unless the matching CLI flag or
`--isolated` pins the run. `snapshot-create`, `snapshot-ignore`, and `cache-dir`
apply from config.

## Language server section

| Key | Default | Behavior |
| -- | -- | -- |
| `lsp.diagnostics` | `true` | Publish warnings above the threshold. |
| `lsp.diagnostic-range` | `"name"` | Underline the name (`name`) or the function (`function`). |
| `lsp.workspace-diagnostics` | `false` | Also publish warnings for files that are not open. |

The server accepts `inlay-hints`, `per-line-hints`, and `hover` as
compatibility settings. Those features are deferred. See
[Editor integration](../integrate/editors.md).

For every flag, see [Commands and options](commands.md).
