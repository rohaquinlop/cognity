# Editor Integration

Cognity includes a Language Server Protocol (LSP) server for Python,
JavaScript, TypeScript/TSX, C, and C++. The server uses the same analyzer and
threshold logic as the CLI.

Start the server with either entry point:

```bash
cognity lsp
cognity-lsp
```

The server uses stdio JSON-RPC with `Content-Length` framing and full document
sync. The first argument `lsp` is reserved, matching Complexipy. To analyze a
path named `lsp`, run `cognity -- lsp`. Trailing arguments after `lsp` are
ignored.

## Features

This release ships threshold diagnostics only:

- `initialize` and `initialized`
- `textDocument/didOpen`, `textDocument/didChange`, and `textDocument/didClose`
- `textDocument/publishDiagnostics`
- `shutdown` and `exit`
- `workspace/didChangeConfiguration` reloads config and reanalyzes open files
- workspace folder configuration per root

Inlay hints, hover, and code actions are deferred.

Diagnostics are published for functions strictly above
`max-complexity-allowed`. A function at the threshold passes. Each diagnostic
contains severity `Warning`, a range, code `cognitive-complexity`, source
`cognity`, and a message such as:

```text
cognitive complexity 18 exceeds the allowed 15
```

## Configuration

The server reads the same config chain as the CLI from each workspace root:
`complexipy.toml`, `.complexipy.toml`, `pyproject.toml` under
`[tool.complexipy]`, then `cognity.toml`. The top-level
`max-complexity-allowed`, `exclude`, `paths`, `no-ignore`, and `languages`
settings apply to all supported languages.

```toml
max-complexity-allowed = 15
exclude = ["vendor/**"]

[lsp]
diagnostics = true
diagnostic-range = "name" # name or function
workspace-diagnostics = false
```

The same settings work in `pyproject.toml`:

```toml
[tool.complexipy]
max-complexity-allowed = 15

[tool.complexipy.lsp]
diagnostics = true
diagnostic-range = "name"
workspace-diagnostics = false
```

| Key | Default | Description |
| -- | -- | -- |
| `max-complexity-allowed` | `15` | Functions strictly above this value are reported. |
| `exclude` | `[]` | Glob patterns matched relative to the workspace root and the `paths` entries. |
| `paths` | `[]` | Folders used as exclude anchors and workspace diagnostic roots. Empty means the workspace root. |
| `no-ignore` | `false` | Analyze functions even when an inline ignore comment suppresses them. |
| `lsp.diagnostics` | `true` | Publish warnings for functions above the threshold. |
| `lsp.diagnostic-range` | `"name"` | Underline the function name (`name`) or the whole function (`function`). |
| `lsp.workspace-diagnostics` | `false` | Also publish warnings for files that are not open. |

The defaults are identical for Python, JavaScript, TypeScript, C, and C++.
Complexipy's `inlay-hints`, `per-line-hints`, and `hover` keys are accepted for
config compatibility and have no effect in this release.

## Neovim

```lua
vim.lsp.config("cognity", {
  cmd = { "cognity", "lsp" },
  filetypes = {
    "python", "javascript", "typescript", "typescriptreact",
    "c", "cpp",
  },
  root_markers = {
    "complexipy.toml", ".complexipy.toml", "pyproject.toml", "cognity.toml",
    ".git",
  },
})

vim.lsp.enable("cognity")
```

Use `cmd = { "cognity-lsp" }` when the standalone binary is preferred.

## Other editors

Configure the editor to start `cognity lsp` or `cognity-lsp` for the supported
file extensions. The server writes only protocol frames to stdout; logs go to
stderr.

## Limits

- Threshold diagnostics are the only published feature.
- The server declares full document sync. A change carrying a range is ignored.
- The server publishes diagnostics for open documents by default. Set
  `lsp.workspace-diagnostics = true` to scan workspace files too.
- Parse errors clear the file's diagnostics and log the error to stderr.
- The CLI-only gates (`--diff`, snapshots, and exit codes) remain CLI-only.
