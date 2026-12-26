# Machine monitor

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

The monitor is the [microkernel’s](../microkernel/docs/README.md) privileged developer interface.
The consumer design omits the monitor and its entry paths.

- **At the keyboard** · [Operator guide](docs/operator.md) · [Billy Gets the Computer](docs/billy.md)
- **In the source** · [Follow a command](docs/README.md) · [Program format and streams](docs/program.md)
- **On the wire** · [Serial protocol](serial-protocol.md) · [Glossary](GLOSSARY.md) · [Context map](../CONTEXT-MAP.md)

## Operator shortcuts

- <a name="at-the-prompt"></a>[Command list and argument formats](docs/operator.md#at-the-prompt)
- <a name="run-an-uploaded-program"></a>[Launch, suspend and resume a program](docs/operator.md#run-an-uploaded-program)
- <a name="see-the-framebuffer"></a>[Capture the guest display](docs/operator.md#see-the-framebuffer)
- <a name="try-a-named-buffer"></a>[Reserve, fill and release RAM](docs/operator.md#try-a-named-buffer)
- <a name="enter-bytes-by-hand"></a>[Enter hex pairs](docs/operator.md#enter-bytes-by-hand)
- <a name="place-bytes-in-scratch"></a>[Copy a buffer into physical scratch](docs/operator.md#place-bytes-in-scratch)
- <a name="patch-a-copy"></a>[Change one byte of the copy](docs/operator.md#patch-a-copy)
- <a name="give-up-the-machine"></a>[Read the one-way handoff warning before using GO](docs/operator.md#give-up-the-machine)
- <a name="examine-memory"></a>[Read a hex and ASCII dump](docs/operator.md#examine-memory)
- <a name="transfer-host-files"></a>[Upload or export a file over COM1](docs/operator.md#transfer-host-files)
- <a name="try-break-during-an-upload"></a>[Recover from a partial upload](docs/operator.md#try-break-during-an-upload)
- <a name="use-the-keyboard"></a>[Edit independent keyboard and serial lines](docs/operator.md#use-the-keyboard)
- <a name="who-can-enter"></a>[Developer console authority](docs/operator.md#who-can-enter)
