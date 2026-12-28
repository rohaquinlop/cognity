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
sync. The first argument `lsp` starts the server. Trailing arguments after
`lsp` are ignored. To analyze a path named `lsp`, run `cognity -- lsp`.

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

The server reads the same config chain as the CLI from each workspace root.
Cognity checks `cognity.toml` first, then the compatibility config names
described in
[Complexipy Compatibility Settings](#complexipy-compatibility-settings). The
top-level `max-complexity-allowed`, `exclude`, `paths`, `no-ignore`, and
`languages` settings apply to all supported languages.

```toml
# cognity.toml
max-complexity-allowed = 15
exclude = ["vendor/**"]

[lsp]
diagnostics = true
diagnostic-range = "name" # name or function
workspace-diagnostics = false
```

The same settings work in `cognity.toml`, `complexipy.toml`,
`.complexipy.toml`, and `pyproject.toml` under `[tool.complexipy]`.
`cognity.toml` also accepts snake_case names such as `max_complexity`.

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

## Complexipy Compatibility Settings

The server accepts the Cognity config file and the compatibility config names
from the Complexipy 9.0.0 contract. It checks them in the default CLI order and
uses the first valid file:

1. `cognity.toml`
2. `complexipy.toml`
3. `.complexipy.toml`
4. `pyproject.toml` under `[tool.complexipy]`

Compatibility config names stay accepted. The CLI `--compat complexipy` option
restores the legacy order (`complexipy.toml`, `.complexipy.toml`,
`pyproject.toml` under `[tool.complexipy]`, then `cognity.toml`). The language
server does not expose `--compat`; it uses the default order.

The same settings work in the compatibility config names:

```toml
[tool.complexipy]
max-complexity-allowed = 15

[tool.complexipy.lsp]
diagnostics = true
diagnostic-range = "name"
workspace-diagnostics = false
```

Python settings match Complexipy 9.0.0. JavaScript, TypeScript, C, and C++ use
the same defaults: `max-complexity-allowed = 15`, `diagnostics = true`,
`diagnostic-range = "name"`, and `workspace-diagnostics = false`. The
compatibility keys `inlay-hints`, `per-line-hints`, and `hover` are accepted
and have no effect in this release.

## Neovim

```lua
vim.lsp.config("cognity", {
  cmd = { "cognity", "lsp" },
  filetypes = {
    "python", "javascript", "typescript", "typescriptreact",
    "c", "cpp",
  },
  root_markers = {
    "cognity.toml", "complexipy.toml", ".complexipy.toml", "pyproject.toml",
    ".git",
  },
})

vim.lsp.enable("cognity")
```

Use `cmd = { "cognity-lsp" }` when the standalone binary is preferred.

## Other Editors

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
