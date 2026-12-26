# Follow Mega-DOS from power-on to the prompt

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

[Run the monitor](README.md#run-the-monitor) first. When you see `*`, the
PC has already changed hands. To see where that happens, start at the
bottom of [boot/loader.c](boot/loader.c) in `efi_main`. To see who prints
the star, start at the bottom of [monitor/monitor.c](monitor/monitor.c).

## Reading order

There are two computers in this story. Your **host** builds the disk and
runs QEMU. The **guest** is the emulated PC. Its firmware loads one file
containing the loader, kernel, hardware abstraction layer (HAL) and monitor.

| Question | Read | Follow in the source |
| --- | --- | --- |
| How do C and assembly become a bootable disk? | [Host tools](tools/docs/README.md) | [compile_image](tools/build.py) → [disk_image](tools/disk.py) → [guest](tools/q35.py) |
| How does C call firmware and then leave it? | [Boot](boot/docs/README.md) | [efi_main](boot/loader.c) → [firmware_exit and enter](boot/efi.S) |
| What has to succeed before the prompt? | [Microkernel](microkernel/docs/README.md) | [kernel_entry](microkernel/start.c) runs the checklist |
| Which instructions change the machine? | [HAL](hal/docs/README.md) | [Device stop](hal/q35.c), [page tables](hal/protection.c), [CPU entry](hal/entry.S) and [COM1](hal/serial.c) |
| Can NVMe still write a page after we revoke access? | [Three DMA attempts](hal/docs/dma.md) | [Takeover](hal/q35.c) → [VT-d tables](hal/vtd.c) → [Identify](hal/nvme_probe.c) → [QEMU evidence](tools/check_dma.py) |
| How does a user fault return to the monitor? | [Ring 3](hal/docs/user.md) | [Process](microkernel/process.c) → [Mappings](hal/protection.c) → [Stack switch](hal/switch.S) → [Test](tools/check_process.py) |
| How does an upload become a process? | [RUN and CONT](monitor/README.md#run-an-uploaded-program) · [Program image](monitor/docs/program.md) | [PE checks and staging](monitor/program.c) → [Process copy and result](microkernel/process.c) → [Live guest](tools/check_program_image.py) |
| How does one program read another’s result? | [Copy a binary file](programs/docs/README.md) · [Raw calls](monitor/docs/program.md#counted-raw-transfers) | [Build](tools/build_programs.py) → [Entry](programs/start.S) → [copy](programs/copy.c) → [Stream grants](programs/streams.h) → [count](programs/count.c) → [COM1 and QMP checks](tools/check_streams.py) |
| Where do a tool’s diagnostics go? | [Separate writers](monitor/docs/program.md#keeping-diagnostics-separate) | [Reserve both buffers](monitor/buffers.c) → [Grant and write](microkernel/process.c) → [Compare exports and screen](tools/docs/README.md#how-to-check-program-diagnostics) |
| How can a driver survive a failed launch? | [Driver queues](driver/docs/README.md) · [DMA binding](hal/docs/driver-dma.md) | [Private launch](microkernel/process.c) → [Ring 3 driver](driver/nvme.c) → [Reset](hal/q35.c) → [Hardware check](tools/check_driver_dma.py) |
| Which disk did we read? | [READ 1](driver/docs/README.md#read-a-block) | [Firmware evidence](boot/loader.c) → [User I/O](driver/nvme.c) → [Match](monitor/disk.c) → [Host comparison](tools/check_storage.py) |
| How does `*` become pixels? | [Bitmap text](display/docs/README.md) | [Firmware mode](boot/loader.c) → [bounds](hal/video.c) → [prompt](monitor/monitor.c) → [draw](display/text.c) |
| How does a key become text? | [PS/2 input](hal/docs/README.md#how-the-keyboard-wakes-the-cpu) | [Controller](hal/keyboard.c) → [scan codes](hal/keys.c) → [separate lines](monitor/docs/README.md#two-inputs-at-one-prompt) → [preview](display/text.c) |
| Where does `CREATE SOURCE 64K` get its RAM? | [Buffer walkthrough](monitor/docs/README.md#follow-a-named-buffer) | [Commands](monitor/monitor.c) → [reservations and byte bounds](monitor/buffers.c) → [lifetime tests](monitor/tests/test_buffers.c) |
| How does Billy get the computer? | [Type, inspect, patch and run 18 bytes](monitor/docs/billy.md) | [Two Q35 sessions](tools/check_billy.py) → [Machine state at entry](hal/docs/README.md#what-go-leaves-running) |
| How do I enter bytes by hand? | [Spaced and compact input](monitor/README.md#enter-bytes-by-hand) | [Line dispatch](monitor/monitor.c) → [Pair checks](monitor/hex.c) → [Host cases](monitor/tests/test_buffers.c) → [Both consoles](tools/check_buffers.py) |
| How can I put a buffer at a physical address? | [Place bytes](monitor/README.md#place-bytes-in-scratch) · [Range checks](monitor/docs/README.md#how-place-bounds-the-copy) | [Origin](monitor/monitor.c) → [Bounded copy](monitor/buffers.c) → [Q35 evidence](tools/check_billy.py) |
| Can I change one byte without editing the original? | [Patch a copy](monitor/README.md#patch-a-copy) | [PEEK and POKE](monitor/monitor.c) → [Keyboard patch and serial inspection](tools/check_billy.py) |
| How does `go` surrender the guest? | [Try eight bytes](monitor/README.md#give-up-the-machine) · [Machine state at entry](hal/docs/README.md#what-go-leaves-running) | [Command](monitor/monitor.c) → [Device retirement](hal/q35.c) → [Permissions](hal/protection.c) → [Jump](hal/handoff.S) → [Q35 checks](tools/check_billy.py) |
| How does `EXAM` read a row safely? | [Hex and ASCII](monitor/docs/README.md#how-exam-reads-a-row) | [Command and scratch bounds](monitor/monitor.c) → [named page lookup](monitor/buffers.c) → [guest checks](tools/check_buffers.py) |
| Why does BREAK leave five bytes marked `INCOMPLETE`? | [Interrupt an upload](monitor/docs/README.md#interrupt-an-upload) | [Frame reader](monitor/transfer.c) → [UART reset](hal/docs/README.md#why-a-fifo-flush-isnt-enough) → [Q35 adapter](tools/docs/README.md#how-to-replace-a-broken-connection) → [live test](tools/check_recovery.py) |
| How does a file cross COM1? | [Operator commands](monitor/README.md#transfer-host-files) and [frame walkthrough](monitor/docs/README.md#follow-a-file-through-com1) | [Host file client](tools/artifacts.py) → [wire format](monitor/serial-protocol.md#multiple-frames) → [guest](monitor/transfer.c) → [round-trip test](tools/check_artifacts.py) |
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
| `READY LOAD` appeared but there is no prompt | [Interrupt a binary upload](monitor/README.md#try-break-during-an-upload) and [resynchronize](monitor/serial-protocol.md#abort-and-resynchronize) |
| Banner appears, input stalls | [The sleeping CPU](hal/docs/README.md#how-a-byte-wakes-the-cpu) |
| A command reaches the prompt but produces the wrong answer | [Command processing](monitor/docs/README.md) and [guest checks](tools/check_guest.py) |

## Where facts belong

- The [operator guide](monitor/README.md) lists working commands. The
  [wire reference](monitor/serial-protocol.md) defines binary transfers and recovery.
- The [glossary map](GLOSSARY-MAP.md) points to the owner of each term.
  The [domain guide](docs/agents/domain.md) explains where to record decisions.
- The [first run](boot/README.md#first-serial-run) records measurements.
  The [design repository](https://github.com/Mega-DOS/MD-Design) holds the
  system contracts, including work the current guest cannot do yet.
