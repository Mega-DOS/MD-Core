# MD-Core

MD-Core is the implementation monorepo for Mega-DOS. The [design repository](https://github.com/Mega-DOS/MD-Design) holds the specifications and architecture decisions.

Stage 0 starts with an interactive serial monitor. Each component has its own top-level directory.

| Component | Responsibility |
| --- | --- |
| [hal/](hal/README.md) | Take control of the hardware and expose the platform operations the microkernel needs. |
| [microkernel/](microkernel/README.md) | Enforce isolation, manage execution and control grants. |
| [monitor/](monitor/README.md) | Give the developer a privileged interface to the machine before DOS exists. See the [serial protocol](monitor/serial-protocol.md). |

Original code is licensed under the [MIT License](LICENSE). Copyright © 2026 Mega-DOS contributors.

Third-party components retain their own licenses and attribution notices.

## Credits

OpenAI Codex co-authored the repository layout, [agent instructions](AGENTS.md) and [GitHub issue workflow](docs/agents/issue-tracker.md).
