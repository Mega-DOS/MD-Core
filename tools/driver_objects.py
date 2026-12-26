"""tools/driver_objects.py  |  Verify both halves of a native driver build.

Inspect ordinary Clang COFF objects before linking or reporting success.
See ../driver/docs/README.md for the three user operations.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from pathlib import Path
from struct import unpack_from

from ports import check_object


def support(arch):
    return Path("driver") / arch / "support.c"


# Instruction prefixes at the exported symbols, excluding any padding.
# x64 uses MFENCE, PAUSE and MOV RAX,RCX / INT 80h. Arm uses DMB SY,
# YIELD and MOV X8,XZR / SVC 0 with the status already in X0.
OPERATIONS = {
    "x86_64": {"driver_order": "0faef0c3", "driver_relax": "f390c3", "driver_exit": "4889c8cd80"},
    "aarch64": {"driver_order": "bf3f03d5c0035fd6", "driver_relax": "3f2003d5c0035fd6",
                "driver_exit": "e8031faa010000d4"},
}


def inspect(path, arch, *, is_support_object):
    data = path.read_bytes()
    # Clang emits one .text section. The 20-byte file header points at
    # 18-byte symbols followed immediately by their long-name strings.
    sections, _, table, count, optional = unpack_from("<HIIIH", data, 2)
    strings = table + count * 18
    symbols = {}
    i = 0
    while i < count:
        pos = table + i * 18
        zero, offset, value, section, _, storage, aux = unpack_from("<IIIhHBB", data, pos)
        if zero == 0 and storage == 2:
            name = data[strings+offset:].split(b"\0", 1)[0].decode("ascii")
            symbols[i] = (name, value, section)
        i += 1 + aux
    expected = OPERATIONS[arch]
    found = set()
    for index in range(sections):
        header = 20 + optional + index * 40
        if data[header:header+8] != b".text\0\0\0":
            continue
        size, raw, rel, _, entries = unpack_from("<IIIIH", data, header + 16)
        code = data[raw:raw+size]
        if is_support_object:
            for name, start, section in symbols.values():
                if section == index + 1 and name in expected and code.startswith(bytes.fromhex(expected[name]), start):
                    found.add(name)
        else:
            # Require a real CALL or BL relocation to each external
            # operation. A name left in a string table proves no call.
            for j in range(entries):
                at, symbol, kind = unpack_from("<IIH", data, rel + 10 * j)
                if symbol not in symbols:
                    continue
                name, _, section = symbols[symbol]
                # AMD64 REL32 (4) names the displacement just after E8.
                # ARM64 BRANCH26 (3) names the instruction itself. In its
                # high byte the upper six bits distinguish BL from B.
                call = (kind == 4 and 0 < at < len(code) and code[at-1] == 0xe8
                        if arch == "x86_64" else
                        kind == 3 and at + 4 <= len(code) and code[at+3] >> 2 == 0x25)
                if section == 0 and name in expected and call:
                    found.add(name)
    if found != expected.keys():
        raise ValueError(f"{path.name} for {arch}: missing driver instructions {sorted(expected.keys() - found)}")


def check_driver(cpu, protocol, native):
    check_object("driver/nvme.c", cpu, protocol)
    check_object(support(cpu.arch), cpu, native)
    inspect(protocol, cpu.arch, is_support_object=False)
    inspect(native, cpu.arch, is_support_object=True)
