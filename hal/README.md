# Hardware abstraction layer

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

The [microkernel](../microkernel/README.md) calls the HAL to take control of the machine after firmware exit. On the reference PC these include protected mappings, exception entry, interrupt routing and device containment.

[Follow the CPU, device and interrupt changes](docs/README.md) or return to the [context map](../CONTEXT-MAP.md).

Stage 0 brings up polled COM1 first. Before the prompt, the HAL [checks DMA isolation](docs/dma.md) with the boot controller and leaves it offline. While the [monitor](../monitor/README.md) is armed, the HAL owns the UART and its interrupt. It saves BREAK even when checking transmitter readiness. With a mapped screen, the HAL also checks for the Q35 [PS/2 keyboard](docs/README.md#how-the-keyboard-wakes-the-cpu). Each input event carries its source to the monitor.

The HAL [checks the framebuffer](docs/README.md#which-video-pages-are-safe) against the optional QEMU VGA device and supplies a bounded pixel surface to the [shared renderer](../display/docs/README.md). The serial path stays usable when the display is absent or unsuitable.
