# Installation

Every install channel provides two binaries: `cognity` for the command line
and `cognity-lsp` for the standalone language server. The `cognity lsp`
subcommand starts the same server.

## PyPI wheels

```bash
pip install cognity
# or
uv tool install cognity
```

Wheels cover:

| Platform | Targets |
| -- | -- |
| Linux | x86_64 and aarch64, glibc 2.28 or newer (`manylinux_2_28`) |
| macOS | 11 or newer, x86_64 and arm64 |
| Windows | x86_64 |

Other platforms build from source with CMake.

## npm packages

```bash
npm install -g cognity
# or run without a global install
npx cognity src/
```

Node.js 18 or newer is required. The main `cognity` package selects one
platform package at install time:

| Platform | Targets |
| -- | -- |
| Linux | x86_64 and arm64, glibc 2.28 or newer |
| macOS | x86_64 and arm64 |
| Windows | x64 |

!!! warning "musl Linux systems"

    The npm package does not cover musl Linux systems such as Alpine. npm
    installs the glibc Linux binary there, and the launcher fails at spawn
    time. Use the PyPI wheel or build from source on those systems.

## Release installer

The POSIX installer downloads a release archive for Linux or macOS:

```bash
curl -fsSL https://raw.githubusercontent.com/rohaquinlop/cognity/main/scripts/install.sh | sh
```

- It supports Linux and macOS on x86_64 and aarch64.
- It installs into `$HOME/.local/bin`. Re-run the same command to update.
- Pin a version with `sh -s -- --version v0.1.0`.
- Choose another prefix with `sh -s -- --prefix /path`.

## Build from source

Requirements:

- CMake 3.16 or newer
- A C++23 compiler
- Git

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
cmake --install build --prefix "$HOME/.local"
```

The binary is also available at `build/cognity`. The first configure fetches
the Tree-sitter grammars from GitHub, so it needs network access. You can also
run `bash scripts/build.sh`.

## Git for the diff options

The `--diff`, `--diff-only`, and `--staged` options run Git. Install Git and
run Cognity inside a Git repository to use them. Without Git, or with a
missing reference, Cognity prints a warning and treats the affected functions
as NEW. Plain analysis does not need Git.

## Verify the install

```bash
cognity --version
```

The LSP server starts with `cognity lsp` or `cognity-lsp`.

See [Quick Start](quick-start.md) for the first commands.
