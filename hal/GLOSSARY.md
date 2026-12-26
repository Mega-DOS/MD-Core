# Hardware abstraction layer

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

**HAL**

The machine-specific part of the bootstrap core that controls privileged processor operations and hardware protection.

**CPU event**

The reason user execution [returned to the kernel](execution.h). A call requests a service, preemption gives the kernel a scheduling choice, and an exit or fault ends execution. The HAL keeps the saved registers private.

**Firmware handoff**

The transfer of control from firmware and the boot program to the native system. The system assumes responsibility for resources and device activity inherited at handoff.

**DMA requester**

The hardware identity attached to a direct memory access (DMA) request. The remapping unit uses it to select the device's permissions.

**DMA mapping**

A translation from a device address to physical memory with read or write permission for a **DMA requester**. It is distinct from a [process grant](../microkernel/GLOSSARY.md).

**DMA isolation**

Hardware enforcement of the **DMA mappings** that limit which memory each **DMA requester** may read or write.

**BREAK**

A serial line condition distinct from all byte values. On an armed [developer console](../monitor/GLOSSARY.md), it requests entry to the machine monitor.

**Linear framebuffer**

A region of display memory where software can draw pixels directly. Its stride is the distance between the starts of consecutive rows.
