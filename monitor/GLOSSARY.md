# Machine monitor

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

**Machine monitor**

The microkernel’s privileged developer interface for examining and changing the running machine.

**Developer console**

The console whose possession authorizes control of the **machine monitor** while armed.

**Monitor buffer**

A named, bounded region of volatile memory owned by the **machine monitor**. It can outlive a [process](../microkernel/GLOSSARY.md) that uses it.

**Monitor-entry grant**

A [grant](../microkernel/GLOSSARY.md) that lets a caller request entry to an armed **machine monitor**. It confers no right to operate the **developer console**.

**SAVE**

Export a complete artifact from a **monitor buffer**.

**DUMP**

Extract an explicitly incomplete result from a **monitor buffer** for diagnosis. Successful transfer leaves that result incomplete.

**RUN**

Launch a supervised program in an isolated process. A serial [BREAK](../hal/GLOSSARY.md) can suspend the test.

**CONT**

Resume suspended work when its saved execution context can be restored safely.

**ABORT**

Terminate a suspended **RUN** test while retaining the **monitor buffers**.

**PLACE**

Copy the produced bytes of a complete monitor buffer to a contiguous
scratch range for inspection. Control stays with the monitor.

**GO**

Hand privileged control directly to code at an operator-selected address. The operator assumes responsibility for what happens next.
