# MD-Core glossary map

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

For execution order and source locations, start with the [context map](CONTEXT-MAP.md).

| Context | Read this for |
| --- | --- |
| [Storage driver](driver/GLOSSARY.md) | NVMe namespaces, block and partition identity |
| [HAL](hal/GLOSSARY.md) | Hardware takeover, DMA isolation, serial line conditions and display memory |
| [Microkernel](microkernel/GLOSSARY.md) | Execution, grants and private object kinds |
| [Monitor](monitor/GLOSSARY.md) | Developer control, test commands and monitor buffers |

For example, a serial BREAK spans the HAL, Microkernel and Monitor. The HAL reports the line condition, the microkernel preserves execution state and the monitor lets the operator resume or terminate the test.

See the [domain guide](docs/agents/domain.md) for decision records and the [Mega-DOS glossary](https://github.com/Mega-DOS/MD-Design/blob/main/GLOSSARY.md) for system-wide terms.
