# MD-Core

MD-Core is the implementation monorepo for [Mega-DOS](https://mega-dos.dev/). The [design repository](https://github.com/Mega-DOS/MD-Design) holds the specifications and architecture decisions.

Stage 0 boots an interactive monitor on the disposable Q35 reference machine. Operate it over COM1, the emulated PS/2 keyboard or both. [Run it](#run-the-monitor), try the [monitor tutorial](https://mega-dos.dev/docs/quick-start/) or read the [first boot measurements](boot/README.md#first-serial-run).

[Follow the code in execution order](CONTEXT-MAP.md), from the host compiler to a command on COM1.
The [glossary map](GLOSSARY-MAP.md) lists the terms each component owns.

| Component | Responsibility |
| --- | --- |
| [tools/](tools/docs/README.md) | Cross-build the EFI application, create the virtual disk and operate QEMU on the host. |
| [boot/](boot/README.md) | Read the temporary image's boot source, finish UEFI I/O and enter the native kernel. |
| [hal/](hal/README.md) | Take control of the hardware and expose the platform operations the microkernel needs. |
| [microkernel/](microkernel/README.md) | Enforce isolation, manage execution and control grants. |
| [display/](display/docs/README.md) | Draw a caller's bitmap font directly into a checked pixel surface. |
| [driver/](driver/docs/README.md) | Run NVMe admin commands in ring 3 with a private device binding. |
| [monitor/](monitor/README.md) | Give the developer a privileged interface to the machine before DOS exists. See the [serial protocol](monitor/serial-protocol.md). |

## Run the monitor

Use a POSIX host with Python 3.9 or later, Make, Clang with x64 COFF and C23
support, and LLVM's `lld-link`. The build can also use `zig lld-link`. To
install just a local toolchain fallback, run
`python3 -m pip install --no-deps --target .build/tools ziglang==0.14.1`.

Use QEMU with `pc-q35-10.0`, Intel IOMMU and NVMe support. The runner finds
`qemu-system-x86_64` on PATH or builds a small [CLI adapter](tools/utm.c)
for UTM 5 on macOS. Set `QEMU` to select a particular executable.

Place the two [pinned OVMF files](https://github.com/Mega-DOS/MD-Design/blob/main/research/small-uefi.md#repeat-the-experiment)
in `.build/firmware/` as `edk2-x86_64-code.fd` and `edk2-i386-vars.fd`.
Alternatively supply `Q35_ARGS="--code /path/code.fd --vars /path/vars.fd"`
to Make. Include `--resources /path/to/qemu` there if the emulator needs
an explicit QEMU data directory.

```sh
make build    # Cross-build .build/monitor.efi
make test     # Run host checks and the disposable guest suite
make programs # Cross-build count, copy and the stream test programs
make billy    # Exercise hand entry, editing and privileged transfer on Q35
make native   # Exercise programs, streams, driver recovery and native reads
make dma      # Trace NVMe DMA and check four startup refusals
make run      # Operate COM1 interactively
make display  # Add VGA and refresh .build/live.png at each prompt
make keyboard # Open the guest display with AppKit on macOS or Tk elsewhere
make recovery # Break a COM1 upload, replay stale commands and check guest RAM
make artifacts # Send monitor.efi through the running monitor and verify the returned file
```

At `*`, try [the commands](monitor/README.md#at-the-prompt). Type `:break`
for a real serial line BREAK or `:quit` to exit. These two commands belong
to the host. The host terminal edits serial input. Each launch uses a fresh
variables copy and disposable GPT disk. The tests need no network, host drive
or window. Never boot this temporary image on physical hardware.

Try [Billy Gets the Computer](monitor/docs/billy.md) for a complete
18-byte program you can type at the prompt. The final `go` hands that
disposable guest to your program. Start a fresh guest for each run.

Run `TEST NVME`, `TEST DRIVERFAULT` and `READ 1` to [read the GPT header](driver/docs/README.md#read-a-block)
after recovering from a deliberate driver failure. Block numbers are decimal.
The [host checks](tools/docs/README.md#how-to-check-native-reads) also swap
the disposable backing disk after boot to exercise identity checks.

During startup, expect QEMU to report a VT-d write permission error.
The HAL deliberately checks two denied writes before the prompt. Type
`STATUS` to see the controller identity, addresses and saved faults.
[Follow the three attempts](hal/docs/dma.md) or [check the emulator trace](tools/docs/README.md#how-to-check-dma-isolation).

To [see the framebuffer](display/docs/README.md), open `.build/live.png`
after `make display` reaches the prompt. Try `HELP`, `STATUS` and `MAP`.
The guest draws the text. The host captures it without opening a window.

For [keyboard input](monitor/README.md#use-the-keyboard), run `make keyboard`
on a graphical desktop. macOS uses Clang and AppKit. Other hosts need a
Python that includes `tkinter`. Click the window, type
`HELX`, press Backspace, type `P` and press Return. The terminal remains
connected to COM1. Close the window or type `:quit` in the terminal to exit.

[Launch a program in ring 3](monitor/README.md#run-an-uploaded-program)
with `RUN`, send `:break`, inspect `REGS`, resume with `CONT` and end with
`ABORT`. Use the [example generator](tools/program.py) to create the images.

[Run the standalone copy tool](programs/docs/README.md) with
`run copy source dest log`. Build it with `make programs`, upload
`.build/copy.exe` and pass the result straight to another program in RAM.

Try [named RAM buffers](monitor/README.md#try-a-named-buffer) on either input.
`CREATE SOURCE 64K` reserves 64 KiB. `PUT SOURCE 42494C4C59` gives it
five bytes. Try [`EXAM SOURCE 0`](monitor/README.md#examine-memory) to
see `BILLY` beside its hex bytes. Compare `PEEK SOURCE 4` with `PEEK SOURCE 5`, then use
`BUFFERS` and `DROP SOURCE`.

To [try BREAK during an upload](monitor/README.md#try-break-during-an-upload),
run `make recovery`. The host replaces COM1 without restarting QEMU.
Compare the incomplete and verified results in `.build/recovery.png`.

To [move a file through guest RAM](monitor/README.md#transfer-host-files),
use `:load NAME PATH`, `:save NAME PATH` or `:dump NAME PATH` in the host
terminal. Run `make artifacts Q35_ARGS=--serial` to keep the same guest
at the COM1 prompt after the automated round trip. Use `--keyboard` in
place of `--serial` for the optional desktop window. Try `PEEK BOOT 0` and `PEEK BOOT 1`
to read the first two bytes of its own EFI image. `EXAM BOOT 40` shows
the next 64 bytes starting at hexadecimal offset `40`.

## License

Original code is licensed under the [MIT License](LICENSE). Copyright © 2026 Mega-DOS contributors.

Third-party components retain their own licenses and attribution notices.

## Credits

OpenAI Codex co-authored the repository layout, [agent instructions](AGENTS.md) and [GitHub issue workflow](docs/agents/issue-tracker.md).
Mega-DOS contributors and OpenAI Codex co-authored the Stage 0 monitor, temporary loader, HAL, microkernel entry, bitmap renderer and host tools.
