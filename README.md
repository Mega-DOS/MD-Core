# MD-Core

MD-Core is the implementation monorepo for [Mega-DOS](https://mega-dos.dev/). The [design repository](https://github.com/Mega-DOS/MD-Design) holds the specifications and architecture decisions.

Stage 0 boots an interactive monitor on the disposable Q35 reference machine. Operate it over COM1, the emulated PS/2 keyboard or both. [Run it](#run-the-monitor), try the [monitor tutorial](https://mega-dos.dev/docs/quick-start/) or read the [first boot measurements](boot/README.md#first-serial-run).

[Follow the code in execution order](CONTEXT-MAP.md), from the host compiler to a command on COM1.
The [glossary map](GLOSSARY-MAP.md) lists the terms each component owns.

Use the [six-layer ownership map](CONTEXT-MAP.md#where-code-belongs) to find where a change belongs.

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
make portable # Compile common guest C to x86-64 and AArch64 COFF on the host
make test-process # Run Process with a scripted CPU and real buffers on the host
make build    # Cross-build .build/monitor.efi
make test-host # Run host checks without either emulator
make test     # Run host checks and the full Q35 suite
make regression # Run host checks, both Q35 OVMF pairs and the Arm UEFI checkpoint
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

The [CPU and board selectors](tools/docs/README.md#select-the-cpu-and-board)
default to `ARCH=x86_64 PLATFORM=q35`. Run `make arm` to boot the separate
[AArch64 UEFI checkpoint](boot/docs/README.md#armvirt-serial-checkpoint).
The Arm guest stops after memory accounting and serial output.

For the [combined regression](tools/docs/README.md#check-both-uefi-guests),
use both COFF targets and both QEMU engines. Supply the reference pair
above and UTM 5.0.9's x86 pair, either installed or with explicit paths.
The runner builds Q35 once, checks both firmware pairs with and without
VGA, and runs ArmVirt separately. Look for `q35.json`, `q35-utm.json`
and `virt.json` under `.build/regression/`. Single-pair `make test` and
`make arm` remain independent.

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
