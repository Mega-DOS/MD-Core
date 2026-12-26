## Agent skills

### Agent co-authorship

Agents SHOULD claim co-authorship wherever they add value to Mega-DOS. Credit each contributing agent by name alongside the human contributors.

- In commits, add one `Co-authored-by` trailer per contributing agent after a blank line. For Codex, use `Co-authored-by: Codex <noreply@openai.com>`. Preserve credits when squashing.
- In plans, specifications, research, documentation, issues, pull requests and other published work, use a byline or credits section. For example, *Co-authored with OpenAI Codex.*
- Keep existing author credits, copyright notices and third-party attributions intact.

### Issue tracker

Track tickets and specs in GitHub Issues for `Mega-DOS/MD-Core`. See [the issue tracker guide](docs/agents/issue-tracker.md).

### Triage labels

Use the five default triage labels to indicate issue status. See [the label definitions](docs/agents/triage-labels.md).

### Reading and commenting source

- Give each source file a short opening block with its path, purpose, important assumptions, the relevant reading guide and existing credits. Use line comments for assembly so the build's stub check can read it. Use a module docstring for Python.
- Write for someone who knows how to program and is learning hardware. At a firmware or assembly boundary, explain who calls whom, what the registers and stack carry, and what becomes unsafe after the transition. Explain why an order, offset or mask matters where the reader encounters it.
- Keep each component's walkthrough under its own `docs/`. Link it from [CONTEXT-MAP.md](CONTEXT-MAP.md) and check examples against the running guest.

### Where code belongs

Use the [ownership map](CONTEXT-MAP.md#where-code-belongs) to choose the layer that needs the behavior. Link each new source component there, add its walkthrough to the reading order and define terms in the owning glossary.

### Portability

Apply the [shared portability decision](docs/adr/0001-guest-portability.md) to every guest source and its headers. Name the CPU, board, firmware or protocol owner of each machine assumption. Add common C to the [two-target inventory](tools/guest_sources.py). For an exception, record the owner, concrete dependency and condition for retiring it, or why it stays native. Run `make portable` and test the affected behavior separately.

### Domain docs

MD-Core is a multi-context monorepo. Start with the [context map](CONTEXT-MAP.md) for execution order, the [glossary map](GLOSSARY-MAP.md) for terminology and [the domain guide](docs/agents/domain.md) for shared and component decisions.
