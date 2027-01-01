## What

One sentence explaining what this PR does.

## Why

Brief context on why this change is needed.

## Changes

- Bullet points of specific changes made
- Group related changes together
- Mention any files deleted or renamed

## Related issue

Closes #<!-- issue number -->

## Checklist

- [ ] `scripts/check.sh all` passes (format, test, complexity, lint)
- [ ] Added a `CHANGELOG.md` entry under `Unreleased` for user-visible changes (see [contributing guide](docs/develop/contribute.md))
- [ ] PR title follows [Conventional Commits](https://www.conventionalcommits.org/): `type(scope): description`

## Validation

<!-- Agent-authored PRs fill these in; other PRs may leave them out. -->

- `scripts/check.sh all` at `<sha>`: exit `<code>`
- Pre-push review: result `<clean|findings>` at `<sha>` (tree `<tree>`); scope `<scope-start-sha>..<sha>`
- Deferred findings: `<list or none>`
