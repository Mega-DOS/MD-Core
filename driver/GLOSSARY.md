# Storage driver

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

**NVMe namespace**

A controller's numbered address space of logical blocks. The namespace ID selects it for a command. A controller can expose several namespaces.

**EUI-64**

An eight-byte identifier a namespace may report. All-zero bytes mean no usable identifier.

**GPT**

A GUID partition table. The disk header identifies the disk and describes the entry array. The partition number selects a one-based entry. Each occupied entry identifies the partition and gives its inclusive range of blocks.
