---
name: create-pr
description: >
    Create a GitHub Pull Request, or write a PR description, with title/body generated
    from the git diff. Supports optional target branch (defaults to main). Load it
    before creating or writing a PR description. Invoke whenever the user asks to create a
    PR, open a pull request, summarize branch changes, or submit changes via GitHub CLI.
---

# Create PR

Generates a PR title and body from `git diff`, writes it to `PR_DESCRIPTION.md` inside the git directory, then submits with `gh pr create`.

If the user only asks for a description (e.g. "summarize the branch changes", "write a PR description"), stop after step 1 of the workflow — write `PR_DESCRIPTION.md` and do not create the PR.

## Repo instructions take precedence

Before generating anything, check for repo-local rules:

- root `AGENTS.md` or `CONTRIBUTING.md`
- the repo's PR template, whatever its path and case (for example `.github/PULL_REQUEST_TEMPLATE.md`)
- repo-local PR workflow skills (for example `pushing-commits-to-the-repo`)

If the repo defines a PR workflow, title convention, template, label rules, or required sections, follow those instead of the generic template below. Do not double-run conflicting steps from a repo skill. Use the generic template only as a fallback.

Set the output path once and use it throughout:

```bash
PR_DESCRIPTION_PATH="$(git rev-parse --git-dir)/PR_DESCRIPTION.md"
```

This keeps the file out of the working tree so it is never committed or left as untracked noise. In a worktree it lives in that worktree's git dir.

## Usage

The user may specify a target branch. If omitted, default is `main`.

Examples:
- "Create a PR" → targets `main`
- "Create a PR for staging" → targets `staging`
- "Create a PR against release-v2" → targets `release-v2`

## Preconditions

Follow the global pre-push review gate before creating a PR.

## PR Description Format

When generating the PR description:

1. Run `git diff <base>...HEAD` (where `<base>` is the target branch) to see all changes on this branch.
2. Create or overwrite `PR_DESCRIPTION_PATH` (`$(git rev-parse --git-dir)/PR_DESCRIPTION.md`).
3. Write the PR description into `PR_DESCRIPTION_PATH`, following repo-local rules first and the fallback template below second.
4. Final response must mention the file path and briefly summarize what was written.

Output requirements:

- Use the write tool to create or update `PR_DESCRIPTION_PATH`.
- Print the description only in chat when the user asks for chat-only output.
- If `PR_DESCRIPTION_PATH` was not written, the task is incomplete.

### Template

The file has a title block and a body block. The title is the first non-empty line after `## Title suggestion`. The body is everything after `## Body`.

If the repo has its own PR template or conventions, use those structure rules instead of the headings below. Whatever the template, keep the pre-push review line and the deferred findings line in its validation section (add a `## Validation` section if the template has none). In particular, follow the repo's title convention (for example `type(scope): description` when the repo uses Conventional Commits, or an imperative sentence otherwise; wrap code identifiers in backticks) and its issue-link placement. Never invent an issue reference: only add `Closes #<N>` when the branch actually resolves an issue (found in the user's request, branch name, commit messages, or an existing PR/issue link).

```markdown
## Title suggestion

<imperative sentence naming the change>

## Body

Closes #<issue-number>

## What

One sentence explaining what this PR does.

## Why

Brief context on why this change is needed.

## Changes

- Bullet points of specific changes made
- Group related changes together
- Mention any files deleted or renamed

## Validation

- Commands run and their results
- Pre-push review: `current at <full-head-sha>`, tree `<full-head-tree>`, scope `<scope-start-sha>..<full-head-sha>`, result clean, or findings and their fixes
- Deferred findings: `<list, or "none">`
```

Omit the `Closes #<issue-number>` line entirely when there is no issue. `<scope-start-sha>` is the merge base for a full review and the last reviewed SHA for a follow-up review.

## Line wrapping — do not hard-wrap

GitHub renders every newline in a PR body as a literal `<br>`. Hard-wrapped prose therefore displays with breaks mid-sentence, giving the description a ragged, "jumpy" look instead of clean full-width paragraphs.

Write each paragraph, bullet, and numbered item as **one unwrapped line**, however long it gets, and let GitHub do the wrapping.

- Do not wrap prose at 80 or 100 columns, even when the repo's code style does. That convention applies to code, not to PR bodies.
- One bullet = one line. No indented continuation lines underneath a bullet.
- Use blank lines only to separate blocks: between paragraphs, and around headings, lists, tables and code fences.
- Table rows are single lines already — keep them that way.
- Fenced code blocks are exempt; newlines inside them are literal and intended.

The same applies to anything else GitHub renders as user content: issue bodies, PR comments, and review comments.

Verify after posting, and expect `0`:

```bash
gh api repos/<owner>/<repo>/pulls/<n> \
  -H "Accept: application/vnd.github.html+json" --jq '.body_html' \
  | grep -o "<br>" | wc -l
```

## Scope — stick to the template

Describe what the PR does, and nothing else. Do not invent sections beyond the applicable template (the repo's own template if present, otherwise the fallback above), except the validation section the template rules above require when the template has none — no reviewer notes, editorial asides, self-assessment, or commentary on work deliberately left undone or out of scope.

If something like that seems worth saying, raise it with the user directly in conversation and let them decide whether it belongs in the PR.

## Workflow

1. **Generate the PR description** following the format above — run `git diff <target-branch>...HEAD`, then create `PR_DESCRIPTION_PATH` with the title and body.
2. **Determine target branch**: if user specified a branch, use that; otherwise `main`.
3. **Check the pre-push review before creating the PR**:
   - Follow the global pre-push review gate.
   - Compare the reviewed SHA/tree with `git rev-parse HEAD` and `git rev-parse 'HEAD^{tree}'`.
   - Confirm the reviewed SHA/tree, result, and deferred findings are in the template's validation section (`## Validation` in the fallback). If missing or stale, update that section in `PR_DESCRIPTION_PATH` before creating the PR.
4. **Read `PR_DESCRIPTION_PATH`** to extract title and body:
   - **Title**: the first non-empty line after `## Title suggestion`. Do not include the header itself.
   - **Body**: everything after `## Body` (inclusive of any leading `Closes #N` line). This excludes the `## Title suggestion` block entirely.

   Extraction example:
   ```bash
   # Title: first non-empty line after "## Title suggestion"
   TITLE=$(sed -n '/^## Title suggestion/,/^##/{/^##/d;/^$/d;p;}' "$PR_DESCRIPTION_PATH" | head -1)
   # Body: everything after "## Body" to end of file
   BODY=$(awk '/^## Body$/{found=1;next} found{print}' "$PR_DESCRIPTION_PATH")
   ```
5. **Create PR via `gh pr create`**:

   ```bash
   gh pr create \
     --base <target-branch> \
     --title "$TITLE" \
     --body "$BODY"
   ```

   - If on a fork, add `--repo <owner>/<repo>` inferred from `git remote get-url origin`.
   - If the branch has no remote, prompt to push first with `git push -u origin HEAD`.
   - If `gh` is not authenticated, report error and stop.

6. **Verify line wrapping** with the `body_html` check above — expect `0`.
7. **Report result**: output the PR URL, the reviewed SHA/tree and result, and a summary. Leave `PR_DESCRIPTION_PATH` in place for reference.

## Edge Cases

| Scenario | Action |
|----------|--------|
| No commits on branch vs base | Warn user: no diff to create PR from |
| Branch already has open PR | Detect with `gh pr list --head "$BRANCH"`; reuse or abort |
| Unpushed branch | Offer to push before creating PR |
| `gh` not installed | Report error, suggest `brew install gh` |
| `gh` not authenticated | Report error, suggest `gh auth login` |
| Review missing or stale for current `HEAD` | Follow the global pre-push review gate; do not create the PR until it is clean |

## Parameter Detection

Parse the user's request for a target branch:

| Phrase | Branch |
|--------|--------|
| "for X" | X |
| "against X" | X |
| "into X" | X |
| "to X" | X |
| "base X" | X |
| No branch mention | `main` |
