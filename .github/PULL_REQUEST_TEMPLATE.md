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

- [ ] `scripts/check.sh all` passes (format, build, tests, lint)
- [ ] Added a `CHANGELOG.md` entry under `Unreleased` for user-visible changes (see [contributing guide](docs/develop/contribute.md))
- [ ] PR title follows [Conventional Commits](https://www.conventionalcommits.org/): `type(scope): description`

## Validation

- `scripts/check.sh all` at `<sha>`: exit `<code>`
- Pre-push review: result `<clean|findings>` at `<sha>` (tree `<tree>`); scope `<base>..<sha>`
- Deferred findings: `<issue numbers or none>`
