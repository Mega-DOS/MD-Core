# Hardware abstraction layer

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

The [microkernel](../microkernel/README.md) calls the HAL to take control of the machine after firmware exit. On the reference PC these include protected mappings, exception entry, interrupt routing and device containment.

[Follow the CPU, device and interrupt changes](docs/README.md) or return to the [context map](../CONTEXT-MAP.md).

Stage 0 brings up polled COM1 first. While the [monitor](../monitor/README.md) is armed, the HAL owns the UART and its interrupt. It saves BREAK even when checking transmitter readiness.

For local text, validate the framebuffer description copied before firmware exit and supply a bounded mapping to the shared renderer. Keep the serial path usable if the display is absent or unusable. The renderer needs no access to firmware or device control registers.
