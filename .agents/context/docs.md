# Documentation site

Load this file before changing `README.md`, `zensical.toml`, `docs/`, or the
docs workflow.

## Identity

Cognity is an independent project. The docs must read as Cognity docs, not as
a copy of another project's site.

- Write in Cognity's voice: native multi-language CLI and language server,
  Tree-sitter parsers, change gates, refactoring plans, and machine reports.
- Treat Complexipy 9.0.0 only as the Python score reference and compatibility
  contract. Do not lead pages with Complexipy comparisons.
- Do not copy prose, examples, page layouts, config blocks, or footers from
  complexipy or its docs site.
- State attribution for the Cognitive Complexity paper and Complexipy parity as
  facts. Keep the disclaimer short.

## Structure

The site uses Zensical with the `modern` variant. Configuration is
`zensical.toml`. Pages are grouped by Cognity tasks:

- `docs/start/` — installation, first analysis, languages
- `docs/run/` — commands, output formats, settings, inline markers
- `docs/gate/` — diff checks, snapshots, cache
- `docs/refactoring-rules.md` — rule reference (keep this path; rule `doc_url`
  values and tests point at `docs/refactoring-rules.md`)
- `docs/integrate/` — CI, editors, Complexipy parity
- `docs/reference/` — scoring model
- `docs/develop/` — contribution guide

When you move or rename a page, add a redirect in
`[project.plugins.redirects.redirect_maps]` in `zensical.toml`. Keep
`docs/diagnoses/` out of the published site through `exclude_docs`.

## Branding

- Theme: Zensical `modern` variant, teal primary, amber accent, Manrope text,
  JetBrains Mono code.
- Logo and favicon: `docs/img/cognity_icon.svg` (teal background, amber dot).
- Landing page: `docs/index.md` with `cog-*` classes from
  `docs/stylesheets/extra.css`.
- Do not reuse the Material purple palette or the complexipy theme config.

## Build

Python 3.11 or newer is required.

```bash
uvx --with-requirements requirements-docs.txt zensical serve
uvx --with-requirements requirements-docs.txt zensical build --strict
```

The docs workflow builds on pull requests and deploys to GitHub Pages on
pushes to `main` only.
