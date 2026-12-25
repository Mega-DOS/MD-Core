# Hardware abstraction layer

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

The HAL takes control from the boot program and implements the machine operations used by the [microkernel](../microkernel/README.md). On the reference PC these include protected mappings, exception entry, interrupt routing and device containment.

For Stage 0, bring up polled COM1 first. While the [monitor](../monitor/README.md) is armed, keep the UART and its interrupt under HAL control. Preserve BREAK even when checking transmitter readiness.

For local text, validate the framebuffer description copied before firmware exit and supply a bounded mapping to the shared renderer. Keep the serial path usable if the display is absent or unusable. The renderer needs no access to firmware or device control registers.
