# First serial run

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

These numbers describe the first native Q35 prompt. For current results,
[run the regression](../../tools/docs/README.md#check-both-uefi-guests).
[Return to the boot walkthrough](README.md).

One measured run used Apple Clang 21.0.0, LLD 19.1.7 from Zig 0.14.1,
Python 3.9.6 and UTM's QEMU 10.0.12 with TCG, one Nehalem CPU,
`pc-q35-10.0`, Intel IOMMU, 128 MiB RAM, NVMe at 00:01.0 and COM1.
The [runner](../../tools/q35.py) prints the firmware, variables, EFI and GPT
hashes. The EFI file was 11,776 bytes with SHA-256
`9b45268c0f7c55494761cc99c7a5de5ffde49afed6284148c1ab7ae9c1e1d4ee`.

| Observation | Result |
| --- | --- |
| Launch through native prompt | 1.106 s host elapsed |
| HELP, TEST FAIL, HELP through next prompt | 0.81, 0.54, 0.24 ms host round trips on one boot |
| 32,768 physical frames | 20,440 conventional, 49 image, 12,279 retained |
| Inside the image | Seven active page tables from eight reserved, four 16 KiB stacks with guards, one 4 KiB scratch page |
| Static cross-build estimates | 184 bytes EFI adapter, 831 bytes bootstrap including IRQ, 151 bytes IRQ alone, 183 bytes emergency entry |
| NVMe takeover | CC 0x460001 to 0, PCI command 7 to 3, CSTS 0 after reset |

`make test` writes the boot paths and physical map to `.build/handoff.txt`.
The [guest checks](../../tools/check_guest.py) walk the actual page tables
through QMP, inspect NVMe and PCI registers, and read back both ends of
the scratch page. They distinguish BREAK from NUL, verify the prompt
survives a short write, and inject an NMI to exercise emergency reset.
Adding an unexpected xHCI controller to the same disk must produce a
specific stop and no prompt.

These measurements describe the [first native run](https://github.com/Mega-DOS/MD-Design/blob/main/docs/first-run-review.md#first-native-round-trip).
Today's [DMA check](../../hal/docs/dma.md) also masks the interrupt pin,
so the final PCI command is now `403` in hex. It exercises the disposable
emulator only. [Isolated execution](../../hal/docs/user.md) now runs on Q35. Storage durability
and physical controller fencing still need separate evidence.
