# Editors

Cognity ships a Language Server Protocol server for Python, JavaScript,
TypeScript/TSX, C, C++, and Rust. It uses the same analyzer and threshold logic
as the CLI.

Start the server in one of two ways:

```bash
cognity lsp
cognity-lsp
```

The first argument `lsp` reserves the command line. Trailing arguments after
`lsp` are ignored. To analyze a path named `lsp`, run `cognity -- lsp`.

The server speaks stdio JSON-RPC with `Content-Length` framing and full
document sync. Protocol frames go to stdout; logs go to stderr.

## Supported requests

- `initialize` and `initialized`
- `textDocument/didOpen`, `textDocument/didChange`, and `textDocument/didClose`
- `textDocument/publishDiagnostics`
- `shutdown` and `exit`
- `workspace/didChangeConfiguration` reloads config and reanalyzes open files
- Workspace folder configuration per root

Inlay hints, hover, and code actions are deferred.

## Diagnostics

The server publishes warnings for functions strictly above
`max-complexity-allowed`. A function at the threshold passes. Each diagnostic
contains severity `Warning`, a range, code `cognitive-complexity`, source
`cognity`, and a message such as:

```text
cognitive complexity 18 exceeds the allowed 15
```

## Settings

The server reads the same config chain as the CLI from each workspace root:
`cognity.toml`, then `complexipy.toml`, `.complexipy.toml`, and
`pyproject.toml` under `[tool.complexipy]`. The language server does not
expose `--compat`; it uses this default order.

The top-level `max-complexity-allowed`, `exclude`, `paths`, `no-ignore`, and
`languages` settings apply to every supported language.

```toml
# cognity.toml
max-complexity-allowed = 15
exclude = ["vendor/**"]

[lsp]
diagnostics = true
diagnostic-range = "name" # name or function
workspace-diagnostics = false
```

| Key | Default | Behavior |
| -- | -- | -- |
| `max-complexity-allowed` | `15` | Functions strictly above this value are reported. |
| `exclude` | `[]` | Glob patterns matched relative to the workspace root and `paths`. |
| `paths` | `[]` | Folders used as exclude anchors and workspace diagnostic roots. Empty means the workspace root. |
| `no-ignore` | `false` | Analyze functions even when an inline marker suppresses them. |
| `lsp.diagnostics` | `true` | Publish warnings above the threshold. |
| `lsp.diagnostic-range` | `"name"` | Underline the function name (`name`) or the whole function (`function`). |
| `lsp.workspace-diagnostics` | `false` | Also publish warnings for files that are not open. |

The same settings work in `cognity.toml`, `complexipy.toml`,
`.complexipy.toml`, and `pyproject.toml` under `[tool.complexipy]`.
`cognity.toml` also accepts snake_case names such as `max_complexity`. Python
settings match Complexipy 9.0.0. Every other language uses the same defaults.

The compatibility keys `inlay-hints`, `per-line-hints`, and `hover` are
accepted and have no effect in this release.

```toml
[tool.complexipy]
max-complexity-allowed = 15

[tool.complexipy.lsp]
diagnostics = true
diagnostic-range = "name"
workspace-diagnostics = false
```

## Neovim

```lua
vim.lsp.config("cognity", {
  cmd = { "cognity", "lsp" },
  filetypes = {
    "python", "javascript", "typescript", "typescriptreact",
    "c", "cpp", "rust",
  },
  root_markers = {
    "cognity.toml", "complexipy.toml", ".complexipy.toml", "pyproject.toml",
    ".git",
  },
})

vim.lsp.enable("cognity")
```

Use `cmd = { "cognity-lsp" }` when you prefer the standalone binary.

## Other editors

Start `cognity lsp` or `cognity-lsp` for the supported file extensions. The
server writes only protocol frames to stdout.

## Limits

- Threshold diagnostics are the only published feature.
- The server declares full document sync. A change with a range is ignored.
- Diagnostics publish for open documents by default. Set
  `lsp.workspace-diagnostics = true` to scan workspace files too.
- A parse error clears the file's diagnostics and logs the error to stderr.
- CLI-only gates (`--diff`, snapshots, and exit codes) stay CLI-only.
