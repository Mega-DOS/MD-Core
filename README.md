# MD-Core

MD-Core is the implementation monorepo for [Mega-DOS](https://mega-dos.dev/). The [design repository](https://github.com/Mega-DOS/MD-Design) holds the specifications and architecture decisions.

[Boot the monitor](https://mega-dos.dev/docs/quick-start/) on a disposable
x86-64 Q35 guest. The same EFI image works with the reference OVMF and
UTM 5.0.9 firmware pairs. The [ArmVirt checkpoint](boot/docs/README.md#armvirt-serial-checkpoint)
reports memory after firmware exit and stops there.

**Use QEMU only. Keep this developer image off physical hardware.**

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
make run
```

At the star, enter `HELP` and then `STATUS`. Expect deliberate VT-d
permission errors during the [startup DMA check](hal/docs/dma.md).
Type `:quit` in the host terminal to close QEMU. Every start gets a
private variables copy and disposable disk.

## Choose a session

| Goal | Host command | Read next |
| --- | --- | --- |
| Operate the serial console | `make run` | [Commands and examples](monitor/docs/operator.md#at-the-prompt) |
| See the screen without a window | `make display` | [Follow a pixel in `.build/live.png`](display/docs/README.md) |
| Type in a guest window | `make keyboard` | [Keyboard and COM1](monitor/docs/operator.md#use-the-keyboard) |
| Pass one program’s result to another | `make programs`, then `make run` | [Copy and count in RAM](programs/docs/README.md) |
| Inspect the image that booted the guest | `make artifacts Q35_ARGS=--serial` | [Read the DOS stub](https://mega-dos.dev/docs/inspect-the-boot-image/) |
| Interrupt an upload | `make recovery` | [Recover COM1](monitor/docs/operator.md#try-break-during-an-upload) |
| Hand the CPU to 18 bytes of code | `make billy` | [Billy Gets the Computer](monitor/docs/billy.md) |

## Check the build

| Scope | Host command |
| --- | --- |
| [Build Q35](tools/docs/README.md#select-the-cpu-and-board) in `.build/x86_64-q35/` | `make build` |
| [Portability](tools/docs/README.md#check-guest-portability) or [Process decisions](microkernel/docs/README.md#follow-a-process-result) alone | `make portable` or `make test-process` |
| Host checks without a guest | `make test-host` |
| [Protected programs and storage](tools/docs/README.md#how-to-check-native-reads) or [DMA](tools/docs/README.md#how-to-check-dma-isolation) | `make native` or `make dma` |
| Host checks and Q35 with one firmware pair | `make test` |
| [ArmVirt alone](tools/docs/README.md#boot-the-arm-checkpoint) | `make arm` |
| [Both OVMF pairs and ArmVirt](tools/docs/README.md#check-both-uefi-guests) | `make regression` |

For debugging, start with the [context map](CONTEXT-MAP.md) or compare
the [first boot measurements](boot/docs/first-boot.md) with today’s
[regression reports](tools/docs/README.md#read-the-results).

## License

Original code is licensed under the [MIT License](LICENSE). Copyright © 2026 Mega-DOS contributors.

Third-party components retain their own licenses and attribution notices.

## Credits

OpenAI Codex co-authored the repository layout, [agent instructions](AGENTS.md) and [GitHub issue workflow](docs/agents/issue-tracker.md).
Mega-DOS contributors and OpenAI Codex co-authored the Stage 0 monitor, temporary loader, HAL, microkernel entry, bitmap renderer and host tools.
