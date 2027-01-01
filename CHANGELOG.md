# Changelog

All notable changes to Cognity are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [Unreleased]

### Added

- Rust language analysis. (#170)

### Changed

- Speed up analysis on large repositories with parallel file analysis, faster
  ignore matching, requested-entry cache parsing, and cheaper console report
  rendering. (#207, #231, #270, #271, #272, #273)
- Frame the home page and README as a multi-language tool. (#162, #166)
- Keep `--top` console rows grouped by file instead of interleaving them;
  plain `--top` output stays in descending score order. (#165)
- Replace the default console table with a file-grouped console report. (#161)
- Exclude the Windows npm package from releases. (#150)
- Raise the minimum CMake version for source builds to 3.20. (#346)

### Fixed

- Keep a leading UTF-8 BOM when a fix rewrites line 1 of a file. (#337)
- Fall back to ASCII category icons on legacy Windows consoles. (#337)
- Normalize LSP document text without re-decoding bytes, so a coding cookie in
  an open buffer cannot trigger a second decode or fail. (#330)
- Add ASCII fallbacks for the diff arrow, delta note glyph, and diff rules on
  legacy Windows consoles. (#182, #186, #229)
- Link the static MSVC runtime on Windows. (#160)
- Fix README links and license metadata for the npm page. (#157)
- Set the wheel OS classifier from the platform tag. (#156)
- Report an error when the parser cannot load a language grammar. (#154)
- Report an error when the parser cannot be created. (#305)
- Include `README.md` in the main npm package. (#148)

## [0.1.0] - 2026-12-29

### Added

- Initial release with cognitive complexity analysis for Python, JavaScript,
  TypeScript/TSX, C, and C++.
- CLI, diff and staged checks, snapshots, cache workflows, refactoring rules
  and fix pipeline, Complexipy 9.0.0 configuration compatibility, PyPI wheels,
  npm packages, curl installer, and the Cognity language server.

See the [v0.1.0 release][0.1.0] for the full list of changes.

[Unreleased]: https://github.com/rohaquinlop/cognity/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/rohaquinlop/cognity/releases/tag/v0.1.0
