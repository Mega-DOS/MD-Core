# From the monitor into ring 3 and back

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

[Startup order](../../microkernel/docs/README.md) · [Context map](../../CONTEXT-MAP.md)

Type `TEST USER`. The guest prints `User CS 33  exit 51`. Both numbers
describe the same selector. The processor saves it in hex on entry to
the kernel. The five bytes in [the x64 fixture](../x86_64/execution.c)
copy CS into AX and ask to exit with that value in decimal. The bottom
two bits of `0x33` are both set. That means ring 3.

## What the CPU can reach

[protection.c](../protection.c) selects a second page-table root through
CR3. It shares the kernel's supervisor-only branches and adds a user branch
at 1 GiB. The following pages belong to the test. All are 4 KiB.

| Virtual address | User access | Purpose |
| --- | --- | --- |
| `40001000` | Read and execute | Copy of the program, with its kernel alias write-protected |
| `40003000` | Read | [MDLP record](https://github.com/Mega-DOS/MD-Design/blob/main/docs/specs/04-execution-abi.md#launch-record), 48 to 96 bytes with only explicitly granted streams |
| `40004000` | None | Unmapped guard |
| `40005000` | Read and write | Stack growing down from `40006000` |

The kernel also reserves four translation pages. The CPU's privilege
transition stack lives in the image with its own guard. The TSS holds
its top at byte offset 4. The kernel refuses to proceed without NX, write
protection and the earlier [DMA check](dma.md). It disables fast system
calls and floating-point use. This is an integer-only prototype.

## Read the stack from the bottom up

In [switch.S](../switch.S), `user_enter` parks the kernel caller's stack.
It restores integer registers from a supervisor-only frame. On first
entry RCX points to MDLP, RDX holds its byte length and the other
general registers start clear. `iretq` consumes RIP, CS, flags, RSP and SS,
enabling interrupts as the processor changes privilege. The user stack holds no kernel return
address. For the built-in C driver, `cpu_prepare` lowers the initial
stack pointer by 40 bytes for the x64 argument slots and return slot.
The driver exits through the gate. See the [Intel system programming manual, volume 3](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html).

Ring 3 can call two interrupt gates. `int 80h` exits, while
[`int 81h`](../../monitor/docs/program.md#counted-raw-transfers) requests a stream operation.
For both, the processor changes stacks and saves the five words.
The stub adds the error and vector words and saves 15 registers. This
gives 22 eight-byte words, or 176 bytes on the entry stack. The common
path checks the saved CS before returning to the parked kernel caller.
The processor leaves DS, ES, FS and GS out of its interrupt frame. The
stub saves their four 16-bit selectors in eight more bytes of the private
record. The kernel checks them against the flat user segments or the null
slot before restoring them. On the pinned Nehalem CPU a user cannot set
a separate FS or GS base. [The uploaded loop test](../../tools/check_program_image.py)
marks all four selectors once, then reads them through QMP across ticks
and a BREAK followed by CONT.
[The build](../../tools/build.py) checks the pushes and pops in both directions.

On return, [the x64 port](../x86_64/execution.c) translates the saved
vector into a [CPU event](../execution.h). An exit carries the full RAX.
A stream call carries the operation, handle, packed bytes and count.
Process checks the request. The port writes the answer into RAX, the
count into R8 for counted calls and read bytes into RDX for reads. The
original byte write preserves R8. The next entry starts after `int 81h`.

Now type `TEST FAULT`. It asks the CPU to write a byte in the monitor's
scratch page. Fault 14 is a page fault. Error 7 combines protection,
write and user bits. The port reads CR2 only for this
vector. It marks the address as present even if CR2 is zero. The monitor keeps its
scratch byte and its reservations. A kernel fault still stops the machine.
[The guest test](../../tools/check_process.py) repeats both commands,
checks the actual RAM and walks the original page tables after return.

## Take the CPU back

Run `TEST TIMER`. The loop increments RAX, compares a byte on its stack
and branches back. It makes no service call. [user_slice](../protection.c)
asks the [Q35 timer](../q35/timer.c) to arm the local APIC for one countdown before each entry. When it
expires, vector 0x50 saves the exact interrupted context on the privilege
stack. The kernel masks the timer and acknowledges the interrupt.

On each tick the x64 port checks RIP against the three instruction
boundaries in the loop, checks RSP and both copies of the marker and
requires RAX to advance. Resuming with saved flags also works between
the compare and the branch. After four good ticks [Process](../../microkernel/process.c)
asks the port to change just the compared byte. The program reaches UD2,
which deliberately raises fault 6. This fault carries no address.

The next launch gets a clean stack. Only the HAL can restore the live
frame. The Monitor [decodes a copy](../x86_64/diagnostics.h) for `REGS`.
Try the [unsafe stack check](../../tools/check_program_image.py) in
`make native`. It checks that a refused `CONT` leaves the same registers
visible before `ABORT`.
