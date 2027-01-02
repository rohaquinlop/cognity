# Installation

Each install channel provides `cognity` for the command line and `cognity-lsp`
for the standalone language server. `cognity lsp` starts the same server.

## PyPI

```bash
pip install cognity
# or
uv tool install cognity
```

| Platform | Wheel targets |
| -- | -- |
| Linux | x86_64 and aarch64, glibc 2.28 or newer |
| macOS | 11 or newer, x86_64 and arm64 |
| Windows | x86_64 |

Other platforms build from source.

## npm

```bash
npm install -g cognity
# or run without a global install
npx cognity src/
```

Node.js 18 or newer is required. The `cognity` package selects one platform
package at install time.

| Platform | npm targets |
| -- | -- |
| Linux | x86_64 and arm64, glibc 2.28 or newer |
| macOS | x86_64 and arm64 |

!!! warning "musl Linux is not supported"

    The npm package ships the glibc Linux binary. On musl systems such as
    Alpine, npm installs the glibc package and the launcher fails at spawn
    time. Build from source on those systems.

## Release installer

The POSIX installer fetches a release archive for Linux or macOS:

```bash
curl -fsSL https://raw.githubusercontent.com/rohaquinlop/cognity/main/scripts/install.sh | sh
```

- Supported systems: Linux and macOS on x86_64 and aarch64.
- Binaries go to `$HOME/.local/bin`. Re-run the command to update.
- Pin a version with `sh -s -- --version v0.1.0`.
- Choose another prefix with `sh -s -- --prefix /path`.

## Build from source

You need CMake 3.20 or newer, a C++23 compiler, and Git. If your system CMake
is older, install a newer one, for example with `uv tool install cmake`.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
cmake --install build --prefix "$HOME/.local"
```

The built binaries are also at `build/cognity` and `build/cognity-lsp`. The
first configure downloads the Tree-sitter grammars, so it needs network access.
`bash scripts/build.sh` runs the same build and adds
`-DFETCHCONTENT_UPDATES_DISCONNECTED=ON`, clearing a cached
`FETCHCONTENT_FULLY_DISCONNECTED`; pass `--fetch off` for a fully disconnected
configure. `scripts/check.sh` passes the same flags, and configures fully
disconnected when `FETCHCONTENT_CACHE_HIT=true`.

## Git for change gates

`--diff`, `--diff-only`, and `--staged` invoke Git. Install Git and run Cognity
inside a Git repository to use them. Without Git or a valid reference, Cognity
warns and reports affected functions as NEW. Plain analysis does not need Git.

## Check the install

```bash
cognity --version
```

Then continue to [the first analysis](first-run.md).
