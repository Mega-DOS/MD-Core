# Hardware abstraction layer

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

**HAL**

The machine-specific part of the bootstrap core that controls privileged processor operations and hardware protection.

**Physical address width**

The number of address bits the CPU can put in a page-table entry for a physical frame. Installed RAM can occupy only part of that address space.

**Cache line**

The unit a CPU writes back and invalidates with one CLFLUSH.

**PCID**

A process-context identifier lets a CPU retain translations from different address spaces across a page-table switch.

**CPU event**

The reason user execution [returned to the kernel](execution.h). A call requests a service, preemption gives the kernel a scheduling choice, and an exit or fault ends execution. The HAL keeps the saved registers private.

**Firmware handoff**

The transfer of control from firmware and the boot program to the native system. The system assumes responsibility for resources and device activity inherited at handoff.

**Boot route**

The [UEFI device path](../boot/docs/README.md#which-controller-did-firmware-use) from the firmware root through a PCI function to the boot namespace and partition. The HAL matches the root and function to the hardware before granting DMA.

**NVMe namespace**

A controller's numbered address space of logical blocks. The namespace ID selects it for a command. A controller can expose several namespaces.

**EUI-64**

An eight-byte identifier a namespace may report. All-zero bytes mean no usable identifier.

**GPT**

A GUID partition table. The disk header identifies the disk and describes the entry array. The partition number selects a one-based entry. Each occupied entry identifies the partition and gives its inclusive range of blocks.

**ECAM**

The PCI Express enhanced configuration access mechanism. The host bridge decodes a physical window with one 4 KiB page per function. The ACPI MCFG table describes its base, segment and buses. [Board discovery](docs/README.md#where-the-pcie-window-came-from) checks that description against the decoder.

**FADT**

The Fixed ACPI Description Table. Its boot architecture flags describe legacy hardware such as the keyboard controller. It can also describe a reset register and the value to write there.

**SPCR**

The Serial Port Console Redirection Table. It describes the firmware console, including how to access its serial registers and which interrupt it uses.

**Designated console**

The device authorized to carry developer commands. Being able to print an emergency diagnostic on a port is a separate capability.

**APIC**

An advanced programmable interrupt controller. The I/O APIC routes an external signal to the processor. The local APIC delivers it to the CPU and also supplies the one-shot timer.

**MADT**

The ACPI multiple APIC description table. It names the processors, interrupt controllers, nonmaskable interrupt inputs and any changes to legacy interrupt routing.

**Global system interrupt**

The firmware number of an interrupt input. Subtract the I/O APIC's first global system interrupt from that number to find the pin. The interrupt vector names the CPU handler and is chosen separately.

**BAR**

A PCI base address register. [The HAL](docs/driver-dma.md#bind-before-dispatch) measures the full decoded range and grants selected pages inside it.

**MSI-X**

A PCI interrupt mechanism with a vector table and pending bits in device memory. Both stay private on the polled Q35 NVMe path.

**DMA requester**

The hardware identity attached to a direct memory access (DMA) request. The remapping unit uses it to select the device's permissions.

**DMAR**

The ACPI DMA remapping table. Each hardware unit definition (DRHD) describes an Intel VT-d register block and which devices it covers. The HAL [matches scopes to PCI functions](docs/dma.md#which-unit-checks-this-requester) before accessing the unit.

**IOTLB**

The remapping unit's cache of translations for device addresses. Removing an entry from a page table requires a matching cache invalidation before the HAL can rely on that change.

**DMA mapping**

A translation from a device address to physical memory with read or write permission for a **DMA requester**. It is distinct from a [process grant](../microkernel/GLOSSARY.md).

**DMA isolation**

Hardware enforcement of the **DMA mappings** that limit which memory each **DMA requester** may read or write.

**BREAK**

A serial line condition distinct from all byte values. On an armed [developer console](../monitor/GLOSSARY.md), it requests entry to the machine monitor.

**Linear framebuffer**

A region of display memory where software can draw pixels directly. Its stride is the distance between the starts of consecutive rows.
