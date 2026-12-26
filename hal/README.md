# Hardware abstraction layer

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

The [microkernel](../microkernel/docs/README.md) calls the HAL to take
control of the machine after firmware exit. Start with the
[CPU and board walkthrough](docs/README.md).

| Question | Read |
| --- | --- |
| Where did firmware put PCI configuration space? | [Q35 discovery](docs/README.md#where-the-pcie-window-came-from) |
| Which device can write to RAM? | [Startup DMA proof](docs/dma.md) · [Driver bindings](docs/driver-dma.md) |
| How do programs yield the CPU? | [User execution](docs/user.md) |
| How does a command reach the monitor? | [COM1](docs/README.md#how-a-byte-wakes-the-cpu) · [PS/2](docs/README.md#how-the-keyboard-wakes-the-cpu) |
| Where can the guest draw? | [Framebuffer checks](docs/README.md#which-video-pages-are-safe) |

[Glossary](GLOSSARY.md) · [Context map](../CONTEXT-MAP.md)
