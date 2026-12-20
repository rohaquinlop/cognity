# Project subagent extension

This extension is based on the Pi subagent example. It runs each delegated
task in a separate `pi` process with an isolated context window.

Local changes:

- Project roles load from `.agents/agents/*.md`.
- The default agent scope is `both`, so user roles and project roles are
  available. Project roles override user roles with the same name.
- Project roles require a trusted repository. Pi prompts for confirmation
  when trust is missing or the role comes from another project.

Agent definitions are Markdown files with `name`, `description`, optional
`tools`, and optional `model` frontmatter. See `.agents/agents/`.

Use `/skill:delegate-work` for the delegation workflow.
