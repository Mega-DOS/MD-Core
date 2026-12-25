# Domain docs

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

Use the [context map](../../CONTEXT-MAP.md) to follow execution across components. Before exploring code, read the [glossary map](../../GLOSSARY-MAP.md) and the glossary for each affected context. Check relevant architecture decision records (ADRs) in both `docs/adr/` at the repository root and `<context>/docs/adr/` in the affected components. If a file or directory is absent, continue silently.

## Where to record decisions

- Keep definitions in the owning component’s `GLOSSARY.md`. Link to that definition from other contexts. Use these terms consistently in code, tests, issues and proposals.
- Record implementation decisions shared by multiple contexts in the root `docs/adr/`. Keep decisions confined to one component in its own `docs/adr/`. Create a directory with its first record.
- Use `domain-modeling` to capture settled terms and decisions. Add a context to the map when it acquires its own vocabulary. A new source directory alone does not require a new glossary.

The [Mega-DOS design repository](https://github.com/Mega-DOS/MD-Design) holds the shared OS vocabulary, specifications and architecture decisions. Link to those contracts when a change crosses repositories. If a proposal conflicts with an ADR, identify the repository, context, number and title, then explain the conflict and why the decision merits another look.
