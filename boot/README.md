# Boot adapter

<a name="temporary-q35-entry"></a>

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

Use only disposable QEMU guests. The [loader](loader.c) packages the
boot evidence and gives up UEFI services. Follow [one firmware call](docs/README.md)
or the [ArmVirt checkpoint](docs/README.md#armvirt-serial-checkpoint).
The [context map](../CONTEXT-MAP.md) continues into the kernel.

## Private boundary for the first prompt

[Read the Q35 handoff and stack contract](docs/README.md#private-boundary-for-the-first-prompt).

## What earns the prompt

[Follow the startup checks in order](../microkernel/docs/README.md#who-is-in-charge-now)
or [diagnose a stop](../microkernel/docs/README.md#where-startup-can-stop).

## First serial run

[Historical measurements](docs/first-boot.md) · [Reproduce the current boots](../tools/docs/README.md#check-both-uefi-guests)
