# Hardware abstraction layer

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

**HAL**

The machine-specific part of the bootstrap core that controls privileged processor operations and hardware protection.

**Firmware handoff**

The transfer of control from firmware and the boot program to the native system. The system assumes responsibility for resources and device activity inherited at handoff.

**BREAK**

A serial line condition distinct from all byte values. On an armed [developer console](../monitor/GLOSSARY.md), it requests entry to the machine monitor.

**Linear framebuffer**

A region of display memory where software can draw pixels directly. Its stride is the distance between the starts of consecutive rows.
