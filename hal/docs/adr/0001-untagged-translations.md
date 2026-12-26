# Retire x64 grants with untagged root switches

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

The kernel reuses one process root and must revoke a driver's temporary
mappings before another launch. On this single CPU we accept four-level
paging, reject active PCIDs and clear global-page enable at takeover.
This gives up cached translations across [root changes](../../protection.c)
so every reload can retire the previous permissions without tracking
which address-space tags still hold grants.
