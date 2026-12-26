# Follow Mega-DOS from power-on to the prompt

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

[Run the monitor](README.md#run-the-monitor) first. When you see `*`, the
PC has already changed hands. To see where that happens, start at the
bottom of [boot/loader.c](boot/loader.c) in `efi_main`. To see who prints
the star, start at the bottom of [monitor/monitor.c](monitor/monitor.c).

## Where code belongs

Choose the lowest layer that needs to understand the behavior. The
[six layers](https://github.com/Mega-DOS/MD-Design/blob/5451a303d4868f66b2612000a5c56ba2c9e86317/docs/specs/13-kernel-and-ports.md#where-behavior-belongs)
describe responsibilities. Several can share a privilege level, and
one component can serve several layers.

| Layer | Fundamental ingredients | Where to start in MD-Core |
| --- | --- | --- |
| Hardware | Storage, computation, interrupts, physical time | Stage 0 uses the emulated [Q35 machine](tools/q35.py), its clock and NVMe controller. |
| HAL | Machine state, translations, hardware protection | The [HAL](hal/docs/README.md) maps memory, programs the timer, routes interrupts and confines DMA. |
| Microkernel | Execution, isolation, authority, communication, synchronization | The [microkernel](microkernel/docs/README.md) owns startup, Process lifetime, preemption and grants. The [armed monitor](monitor/README.md) is its privileged developer interface. |
| Executive | Objects, streams, interfaces, services, namespaces | User-space services are planned. Stage 0 already uses a [stream library](monitor/stream.c) and a ring 3 [NVMe driver](driver/docs/README.md). |
| Filesystem | Persistent objects, datasets, revisions, transactions | Planned. The filesystem will give selected [Executive objects](https://github.com/Mega-DOS/MD-Design/blob/5451a303d4868f66b2612000a5c56ba2c9e86317/docs/specs/10-executive-and-dos.md#what-is-an-object) persistent identity and revisions. Today's [block reader](driver/docs/README.md#read-a-block) reads sectors. |
| Applications | Documents, projects, environments, user experiences | [Copy and count](programs/docs/README.md) are ordinary programs today. Editors and project tools will build on the services above. |

**Across layers.** The [host tools](tools/docs/README.md) build and test
the guest. The [boot adapter](boot/docs/README.md) leaves UEFI and hands
its evidence to the kernel. The [boot adapter decodes the device path](boot/route.c)
and the [board matches the route](hal/q35/route.h). The driver decodes
[namespace formats](driver/namespace.h), bounds the [GPT array](driver/gpt.h) and [validates partitions](driver/gpt.c).
On ArmVirt the [UEFI bounds check](boot/map.c) precedes the
[device tree walk](hal/virt/tree.c). The [board binding](hal/virt/binding.c)
keeps only numeric ranges for accounting. Before [PL011 output](hal/virt/pl011.h),
the [Arm CPU](hal/aarch64/cpu.h) checks the inherited [device mapping](hal/aarch64/translation.h).
The HAL owns [controller evidence](hal/q35/identity.h),
[x64 takeover](hal/x86_64/cpu.c), [capability checks](hal/x86_64/capabilities.h),
[PCI register ranges](hal/q35/bar.c), [MSI-X exclusion](hal/q35/msix.c),
[ACPI fields](hal/q35/acpi.h), [console resources](hal/q35/resources.c),
[UART probe](hal/q35/uart_io.h), [interrupt topology](hal/q35/madt.c),
[APIC programming](hal/q35/apic.c), [DMAR routing](hal/q35/dmar.c), [VT-d register validation](hal/q35/vtd_layout.c)
and [temporary CPU mappings](hal/x86_64/window.c). For the screen the HAL maps the framebuffer,
the [shared renderer](display/docs/README.md) draws into a supplied
surface. The [monitor](monitor/monitor.c) and the loader's
[missing-console stop](boot/docs/README.md#when-the-serial-console-is-missing)
use the same [bitmap font](display/font.h).
A future console service can reuse the renderer. Likewise, the Executive
defines what an open stream means. The monitor can use a freestanding
byte library before services start because the library uses its caller's
authority.

**Placement rules for future work.** The [microkernel boundary](https://github.com/Mega-DOS/MD-Design/blob/5451a303d4868f66b2612000a5c56ba2c9e86317/docs/specs/07-microkernel-and-hal.md#k1--what-stays-in-the-kernel)
protects a grant because it binds rights to a recipient, scope and
lifetime. A notification can coalesce arrivals when the source retains
the actual queue or count. A deadline can belong to a single wait because
expiry is one way that wait can finish. If data arrives first, the
deadline goes away with the wait. No separate timer object is needed.
The HAL reads counters and arms the timer. The kernel enforces deadlines
and wakes the thread once. A service above it can offer [scheduled
notifications](https://github.com/Mega-DOS/MD-Design/blob/5451a303d4868f66b2612000a5c56ba2c9e86317/docs/specs/13-kernel-and-ports.md#waiting-and-time).
These rules leave the private data structures open.

Keep component READMEs short. Put the walkthrough in `docs/README.md` and link to it from the directory. Keep old heading links working when moving material.

When adding a component, identify its owner here, link directly to its
code or walkthrough and add a reading route below. Keep definitions in
the [owning glossary](GLOSSARY-MAP.md).

## Follow two commands on Q35

- [`run copy source dest log`](programs/docs/README.md) starts with
  [image validation](monitor/docs/program.md) and buffer reservations.
  [Process](microkernel/docs/README.md#follow-a-process-result) owns the
  running copy, its stream grants and its lifetime. The [HAL](hal/docs/user.md)
  installs protected mappings and enters ring 3. The monitor uses the
  result to decide which buffers are complete.
- [`read 1`](driver/docs/README.md#read-a-block) launches the isolated
  driver. The HAL confines its [controller access and DMA](hal/docs/driver-dma.md).
  After the driver reads the GPT blocks and requested sector, Process
  waits for device retirement before releasing a successful result.
  The monitor [matches the boot disk](monitor/disk.c) before showing
  the 512 bytes, starting with `4546492050415254` (`EFI PART`).

## Reading order

There are two computers in this story. Your **host** builds the disk and
runs QEMU. The **guest** is the emulated PC. Its firmware loads one file
containing the loader, kernel, hardware abstraction layer (HAL) and monitor.

| Question | Read | Follow in the source |
| --- | --- | --- |
| How do I check both UEFI guests? | [Prepare the host and read all three reports](tools/docs/README.md#check-both-uefi-guests) | [Combined run](tools/regression.py) → [Engine and firmware selection](tools/engine.py) · [Failure fixtures](tools/test_regression.py) |
| What selects the CPU and the board? | [Port selection](tools/docs/README.md#select-the-cpu-and-board) · [HAL responsibilities](hal/docs/README.md#cpu-and-board-responsibilities) | [Build inputs](tools/ports.py) → [CPU](hal/x86_64/cpu.h) · [Board](hal/q35/board.h) → [Timer](hal/q35/timer.c) |
| Which code can build on both CPUs? | [Portability rule](docs/adr/0001-guest-portability.md) · [Run the host check](tools/docs/README.md#check-guest-portability) | [Inventory](tools/guest_sources.py) → [Compile and inspect](tools/portable.py) → [Failure fixtures](tools/test_portable.py) |
| How do C and assembly become a bootable disk? | [Host tools](tools/docs/README.md) | [compile_image](tools/build.py) → [disk_image](tools/disk.py) → [guest](tools/q35.py) |
| How does C call firmware and then leave it? | [Boot](boot/docs/README.md) | [efi_main](boot/loader.c) → [firmware_exit](boot/efi.S) → [enter](hal/x86_64/takeover.S) |
| How far does Arm boot? | [Serial checkpoint](boot/docs/README.md#armvirt-serial-checkpoint) | [ArmVirt](tools/virt.py) → [Device tree](hal/virt/tree.c) → [Stack switch](hal/aarch64/takeover.S) → [PL011 report](hal/virt/start.c) · [Stack check](tools/arm_stack.py) |
| Which controller did firmware boot? | [Boot route](boot/docs/README.md#which-controller-did-firmware-use) | [UEFI path](boot/route.c) → [PCI scan](hal/q35.c) → [Requester and disk](monitor/disk.c) · [Fixtures](boot/tests/test_route.c) |
| Where did firmware put PCIe configuration space? | [Q35 discovery](hal/docs/README.md#where-the-pcie-window-came-from) | [Host bridge](hal/q35.c) → [ACPI checks](hal/q35/discovery.c) → [Host fixtures](hal/tests/test_discovery.c) |
| How does RAM get counted? | [Map walkthrough](microkernel/docs/README.md#read-a-line-of-map) | [UEFI ranges](boot/map.c) → [Board profile](hal/q35.c) → [Shared ledger](microkernel/memory.c) · [Fixtures](microkernel/tests/test_memory.c) |
| What has to succeed before the prompt? | [Microkernel](microkernel/docs/README.md) | [kernel_entry](microkernel/start.c) runs the checklist |
| Which instructions change the machine? | [HAL](hal/docs/README.md) | [Device stop](hal/q35.c), [page tables](hal/protection.c), [CPU entry](hal/entry.S) and [COM1](hal/serial.c) |
| Which inherited CPU modes can run? | [Before using the CPU](hal/docs/README.md#before-using-the-cpu) | [Native samples](hal/x86_64/cpu.c) → [Checks](hal/x86_64/capabilities.h) → [Root switches](hal/protection.c) |
| What can arm the developer console? | [Console and reset](hal/docs/README.md#which-port-can-arm-the-monitor) | [ACPI](hal/q35/discovery.c) → [Board policy](hal/q35/resources.c) → [Device checks](hal/q35/uart_io.h) → [Operator input](hal/serial.c) |
| How does a key wake the monitor? | [Interrupt wiring](hal/docs/README.md#where-the-interrupt-routes-came-from) | [MADT](hal/q35/madt.c) → [Controllers](hal/q35/apic.c) → [Serial and keyboard](hal/serial.c) → [QMP observations](tools/check_apic.py) |
| Which unit translates a device address? | [Match the requester](hal/docs/dma.md#which-unit-checks-this-requester) | [XSDT](hal/q35/discovery.c) → [DMAR scopes](hal/q35/dmar.c) → [Register page](hal/q35/bar.c) → [Capabilities](hal/q35/vtd_layout.c) |
| Can NVMe still write a page after we revoke access? | [Three DMA attempts](hal/docs/dma.md) | [Takeover](hal/q35.c) → [VT-d tables](hal/vtd.c) → [Identify](hal/nvme_probe.c) → [QEMU evidence](tools/check_dma.py) |
| Who decides whether CONT can run? | [Follow a Process result](microkernel/docs/README.md#follow-a-process-result) | [Process](microkernel/process.c) → [CPU events](hal/execution.h) → [x64 implementation](hal/x86_64/execution.c) · [Host substitute](microkernel/tests/test_process.c) |
| How does a user fault return to the monitor? | [Ring 3](hal/docs/user.md) | [Process](microkernel/process.c) → [Mappings](hal/protection.c) → [Stack switch](hal/switch.S) → [Test](tools/check_process.py) |
| How does an upload become a process? | [RUN and CONT](monitor/docs/operator.md#run-an-uploaded-program) · [Program image](monitor/docs/program.md) | [PE checks and staging](monitor/program.c) → [Process copy and result](microkernel/process.c) → [Live guest](tools/check_program_image.py) |
| How does one program read another’s result? | [Copy a binary file](programs/docs/README.md) · [Raw calls](monitor/docs/program.md#counted-raw-transfers) | [Build](tools/build_programs.py) → [Entry](programs/start.S) → [copy](programs/copy.c) → [Stream grants](programs/streams.h) → [count](programs/count.c) → [COM1 and QMP checks](tools/check_streams.py) |
| Where do a tool’s diagnostics go? | [Separate writers](monitor/docs/program.md#keeping-diagnostics-separate) | [Reserve both buffers](monitor/buffers.c) → [Grant and write](microkernel/process.c) → [Compare exports and screen](tools/docs/README.md#how-to-check-program-diagnostics) |
| What keeps MSI-X out of a driver grant? | [BAR and interrupt checks](hal/docs/driver-dma.md#bind-before-dispatch) | [Aperture size](hal/q35/bar.c) → [MSI-X](hal/q35/msix.c) → [Supervisor mapping](hal/x86_64/window.c) → [Live checks](tools/check_driver_dma.py) |
| How can a driver survive a failed launch? | [Driver queues](driver/docs/README.md) · [DMA binding](hal/docs/driver-dma.md) | [Private launch](microkernel/process.c) → [Ring 3 driver](driver/nvme.c) → [Reset](hal/q35.c) → [Hardware check](tools/check_driver_dma.py) |
| Which disk did we read? | [READ 1](driver/docs/README.md#read-a-block) | [Firmware evidence](boot/loader.c) → [Controller](hal/q35/identity.h) → [User I/O](driver/nvme.c) → [Namespace](driver/namespace.h) → [GPT](driver/gpt.h) → [Match](monitor/disk.c) → [Host comparison](tools/check_storage.py) |
| How does `*` become pixels? | [Bitmap text](display/docs/README.md) | [Firmware mode](boot/loader.c) → [bounds](hal/video.c) → [prompt](monitor/monitor.c) → [draw](display/text.c) |
| How does a key become text? | [PS/2 input](hal/docs/README.md#how-the-keyboard-wakes-the-cpu) | [Controller](hal/keyboard.c) → [scan codes](hal/keys.c) → [separate lines](monitor/docs/README.md#two-inputs-at-one-prompt) → [preview](display/text.c) |
| Where does `CREATE SOURCE 64K` get its RAM? | [Buffer walkthrough](monitor/docs/README.md#follow-a-named-buffer) | [Commands](monitor/monitor.c) → [reservations and byte bounds](monitor/buffers.c) → [lifetime tests](monitor/tests/test_buffers.c) |
| How does Billy get the computer? | [Type, inspect, patch and run 18 bytes](monitor/docs/billy.md) | [Two Q35 sessions](tools/check_billy.py) → [Machine state at entry](hal/docs/README.md#what-go-leaves-running) |
| How do I enter bytes by hand? | [Spaced and compact input](monitor/docs/operator.md#enter-bytes-by-hand) | [Line dispatch](monitor/monitor.c) → [Pair checks](monitor/hex.c) → [Host cases](monitor/tests/test_buffers.c) → [Both consoles](tools/check_buffers.py) |
| How can I put a buffer at a physical address? | [Place bytes](monitor/docs/operator.md#place-bytes-in-scratch) · [Range checks](monitor/docs/README.md#how-place-bounds-the-copy) | [Origin](monitor/monitor.c) → [Bounded copy](monitor/buffers.c) → [Q35 evidence](tools/check_billy.py) |
| Can I change one byte without editing the original? | [Patch a copy](monitor/docs/operator.md#patch-a-copy) | [PEEK and POKE](monitor/monitor.c) → [Keyboard patch and serial inspection](tools/check_billy.py) |
| How does `go` surrender the guest? | [Try eight bytes](monitor/docs/operator.md#give-up-the-machine) · [Machine state at entry](hal/docs/README.md#what-go-leaves-running) | [Command](monitor/monitor.c) → [Device retirement](hal/q35.c) → [Permissions](hal/protection.c) → [Jump](hal/handoff.S) → [Q35 checks](tools/check_billy.py) |
| How does `EXAM` read a row safely? | [Hex and ASCII](monitor/docs/README.md#how-exam-reads-a-row) | [Command and scratch bounds](monitor/monitor.c) → [named page lookup](monitor/buffers.c) → [guest checks](tools/check_buffers.py) |
| Why does BREAK leave five bytes marked `INCOMPLETE`? | [Interrupt an upload](monitor/docs/README.md#interrupt-an-upload) | [Frame reader](monitor/transfer.c) → [UART reset](hal/docs/README.md#why-a-fifo-flush-isnt-enough) → [Q35 adapter](tools/docs/README.md#how-to-replace-a-broken-connection) → [live test](tools/check_recovery.py) |
| How does a file cross COM1? | [Operator commands](monitor/docs/operator.md#transfer-host-files) and [frame walkthrough](monitor/docs/README.md#follow-a-file-through-com1) | [Host file client](tools/artifacts.py) → [wire format](monitor/serial-protocol.md#multiple-frames) → [guest](monitor/transfer.c) → [round-trip test](tools/check_artifacts.py) |
| What happens when I type `HELP`? | [Monitor](monitor/docs/README.md) | [monitor and command](monitor/monitor.c) → [put_byte](monitor/stream.c) → [serial_write](hal/serial.c) |

The kernel calls the HAL several times. Keep [start.c](microkernel/start.c)
open beside the HAL source so you can always get back to the next step.

## Where to look when something goes wrong

| Symptom | First place to look |
| --- | --- |
| No EFI file | [Build and stack checks](tools/docs/README.md#why-a-build-can-stop-before-linking) |
| Firmware output, no native banner | [The last two firmware calls](boot/docs/README.md#the-last-two-firmware-calls) |
| A native `STOP` message | [Startup checks](microkernel/docs/README.md#where-startup-can-stop) |
| QEMU reports a device write fault | [Expected faults and startup refusals](tools/docs/README.md#how-to-check-dma-isolation) |
| COM1 works but the screen is blank | [Display fixture](tools/docs/README.md#how-to-check-the-display) and [video mapping](hal/docs/README.md#which-video-pages-are-safe) |
| A framebuffer capture has text but the window is blank | [Window drawing](tools/docs/README.md#how-the-framebuffer-reaches-the-mac) → [Python viewer](tools/window.py) → [Mac window](tools/mac_view.m) |
| The window shows the prompt but keys do nothing | [Keyboard window](tools/docs/README.md#how-to-try-the-keyboard) and [IRQ1](hal/docs/README.md#how-the-keyboard-wakes-the-cpu) |
| `READY LOAD` appeared but there is no prompt | [Interrupt a binary upload](monitor/docs/operator.md#try-break-during-an-upload) and [resynchronize](monitor/serial-protocol.md#abort-and-resynchronize) |
| Banner appears, input stalls | [The sleeping CPU](hal/docs/README.md#how-a-byte-wakes-the-cpu) |
| A command reaches the prompt but produces the wrong answer | [Command processing](monitor/docs/README.md) and [guest checks](tools/check_guest.py) |

## Where facts belong

- The [operator guide](monitor/docs/operator.md) lists working commands. The
  [wire reference](monitor/serial-protocol.md) defines binary transfers and recovery.
- The [glossary map](GLOSSARY-MAP.md) points to the owner of each term.
  The [domain guide](docs/agents/domain.md) explains where to record decisions.
- The [first run](boot/docs/first-boot.md) records measurements.
  The [design repository](https://github.com/Mega-DOS/MD-Design) holds the
  system contracts, including work the current guest cannot do yet.
