# Changelog

All notable changes to Cognity are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [Unreleased]

### Added

- Rust language analysis. (#170)
- Console report with a complexipy-style layout. (#161)

### Changed

- Resolve ignore paths once per entry during ignore matching. (#270)
- Analyze files in parallel across worker threads. (#271)
- Parse only the requested cache entry. (#272)
- Build ignored functions in the scoring pass. (#273)
- Evaluate console Unicode support once per report. (#207)
- Compute the delta glyph only when a delta note is needed. (#231)
- Exclude the Windows npm package from releases. (#150)
- Frame the docs site and home page as a multi-language tool. (#162, #166)

### Fixed

- Tighten console report layout and follow-ups. (#165, #182)
- Add ASCII fallbacks for the diff arrow and diff rules on legacy Windows consoles. (#186, #229)
- Include `README.md` in the main npm package. (#148)
- Fix README links and license metadata for the npm page. (#157)
- Set the wheel OS classifier from the platform tag. (#156)
- Link the static MSVC runtime on Windows. (#160)

## [0.1.0] - 2026-12-29

### Added

- Initial release with cognitive complexity analysis for Python, JavaScript, TypeScript/TSX, C, and C++.
- CLI, diff and staged checks, snapshots, cache workflows, refactoring rules and fix pipeline, Complexipy 9.0.0 configuration compatibility, PyPI wheels, npm packages, curl installer, and the Cognity language server.

See the [v0.1.0 release](https://github.com/rohaquinlop/cognity/releases/tag/v0.1.0) for the full list of changes.

[Unreleased]: https://github.com/rohaquinlop/cognity/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/rohaquinlop/cognity/releases/tag/v0.1.0
