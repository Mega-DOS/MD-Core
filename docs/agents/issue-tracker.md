# GitHub Issues

Use GitHub Issues in `Mega-DOS/MD-Core` for tickets and specs. Run `gh` from this checkout. Before the first issue creation in a session, verify the target with `gh repo view --json nameWithOwner`. If it differs, confirm the destination with the user before publishing.

**PRs as a request surface: no.**

Triage issues only. If a bare number could refer to a pull request, check with `gh pr view <n>` before using `gh issue view <n>`.

## Issue operations

- Publish with `gh issue create --title "..." --body-file -`, passing Markdown on standard input.
- Fetch with `gh issue view <n> --json number,title,body,labels,comments`. List open work with `gh issue list --state open` and filter with `--label` as needed.
- Change labels with `gh issue edit <n> --add-label <label>` or `--remove-label <label>`. Use the mappings in [Triage labels](triage-labels.md).
- Comment with `gh issue comment <n> --body-file -`. Post the explanation before closing with `gh issue close <n>`.
- Link children with `gh issue create --parent <parent>` or `gh issue edit <parent> --add-sub-issue <child>`.
- Record native dependencies with `gh issue create --blocked-by <n>,<n>` or `gh issue edit <child> --add-blocked-by <blocker>`.
- Check open blockers with `gh api repos/Mega-DOS/MD-Core/issues/<n> --jq .issue_dependencies_summary.blocked_by`. Work is unblocked when every blocker has closed.

If native links are unavailable, put `Part of #<parent>` and `Blocked by: #<n>, #<n>` at the top of the child as applicable. Track children in a task list on the parent.

## Wayfinding

Use one `wayfinder:map` issue per map. Give each child its `wayfinder:<type>` label (`research`, `prototype`, `grilling` or `task`). Keep triage labels off these issues.

In map order, choose the first open, unassigned child with no open blockers. Claim it with `gh issue edit <n> --add-assignee @me` before making other changes. Comment with the answer, close the child and add a summary and link under `## Decisions so far` on the map.
