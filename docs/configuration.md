# Configuration

Cognity reads one config file from the invocation directory. It checks these
files in order and uses the first valid file:

1. `cognity.toml`
2. `complexipy.toml` (compatibility config name)
3. `.complexipy.toml` (compatibility config name)
4. `pyproject.toml` under `[tool.complexipy]` (compatibility config name)

Compatibility config names stay accepted in both modes.

With `--compat complexipy` (or `--compat=complexipy`), Cognity restores the
legacy search order: `complexipy.toml`, `.complexipy.toml`, `pyproject.toml`
under `[tool.complexipy]`, then `cognity.toml`.

Config files are not merged. A lower-precedence file with settings produces a
shadow warning. An invalid or skipped file produces a warning and falls
through to the next candidate. CLI flags always override config values.

Config paths must stay inside the invocation directory unless supplied on the
CLI. Config `paths`, `output`, and `cache-dir` must stay inside the invocation
directory; pass paths outside it on the command line. Use `--config <path>` to
load a specific file and `--isolated` to skip config files.

## Example

```toml
# cognity.toml
paths = ["src", "include"]
exclude = ["node_modules", "dist"]
max-complexity-allowed = 15
detail = "normal" # or "low"
sort = "asc" # asc, desc, or file_name
color = "auto" # auto, yes, or no
languages = ["py", "js", "ts", "c", "cpp"]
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

`cognity.toml` accepts the same keys and also snake_case names such as
`max_complexity`. The compatibility config names accept the same setting
schema in both modes.

## Keys

| Key | Default | Description |
| -- | -- | -- |
| `paths` | `[]` | Folders to analyze. |
| `exclude` | `[]` | Glob patterns to exclude. |
| `max-complexity-allowed` | `15` | Functions strictly above this value fail. |
| `detail` | `"normal"` | Output detail: `low` or `normal`. |
| `sort` | `"asc"` | Sort order: `asc`, `desc`, or `file_name`. |
| `color` | `"auto"` | Color output: `auto`, `yes`, or `no`. |
| `languages` | all | Language filter such as `["py", "js"]`. |
| `failed` | `false` | Show only functions over the threshold. |
| `output-format` | `[]` | One or more of `csv`, `json`, `gitlab`, `sarif`. |
| `output` | unset | Report path or directory. |
| `no-ignore` | `false` | Analyze functions that ignore markers suppress. |
| `report-ignored` | `false` | Report inline ignore markers. |
| `force-exclude` | `false` | Apply excludes to explicit file arguments. |
| `check-script` | `false` | Include module scope and the `<module>` row. |
| `snapshot-create` | `false` | Rewrite `cognity-snapshot.json` on each run. |
| `snapshot-ignore` | `false` | Skip snapshot checks. |
| `cache-dir` | `".cognity_cache"` | Per-function cache directory. |
| `select` | unset | Rule selection for the Python rule provider. |
| `ignore` | unset | Rule ignore list for the Python rule provider. |

Config keys `select` and `ignore` configure rule selection for the Python rule
provider. `--suggest-refactors`, `--fix`, `--dry-run`, and `--explain` are
CLI-only; config keys with those names are ignored.

## Diff settings

`[diff]` sets the default comparison policy:

```toml
[diff]
branch = "main" # default reference for --diff and --diff-only
staged = true # compare staged changes by default
```

`branch = ""` disables the section, including `staged`. CLI flags override
config values. Only `branch` and `staged` under `[diff]` apply; top-level
`staged` and `diff_only` keys are ignored.

`snapshot-create = true`, `[diff] branch`, and `[diff] staged` print a warning
when they change the exit-code gate, unless the matching CLI flag, `--config`,
or `--isolated` pins the run. `snapshot-create`, `snapshot-ignore`, and
`cache-dir` apply from config.

## Language server settings

The `[lsp]` section uses one configuration model for every supported language.
All supported languages use the same defaults: `max-complexity-allowed = 15`,
`diagnostics = true`, `diagnostic-range = "name"`, and
`workspace-diagnostics = false`.

| Key | Default | Description |
| -- | -- | -- |
| `lsp.diagnostics` | `true` | Publish warnings for functions above the threshold. |
| `lsp.diagnostic-range` | `"name"` | Underline the function name (`name`) or the whole function (`function`). |
| `lsp.workspace-diagnostics` | `false` | Also publish warnings for files that are not open. |

The server also accepts `inlay-hints`, `per-line-hints`, and `hover` as
compatibility settings; those features are deferred. See
[Editor Integration](editors.md) for editor setup and settings.

See [CLI Options](cli-reference.md) for every flag and
[Compatibility with Complexipy](compatibility.md) for the compatibility
contract.
