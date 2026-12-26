"""tools/portable.py  |  Compile the common guest sources on both CPU targets.

Run from a checkout with Clang. No linker, firmware or emulator is needed.
The architecture inventory and scope of this check are in docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import os
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess

from build import CLANG, FLAGS, ROOT

MACHINES = {"x86_64": 0x8664, "aarch64": 0xaa64}


def check_object(source, cpu, obj):
    # A regular COFF file starts with a 20-byte header. Read the machine
    # word from the output independently of the command that produced it.
    with obj.open("rb") as stream:
        header = stream.read(20)
    actual = int.from_bytes(header[:2], "little")
    if len(header) != 20 or actual != MACHINES[cpu]:
        raise ValueError(f"{source} for {cpu}: COFF machine {actual:#06x}, expected {MACHINES[cpu]:#06x}")


def compile_unit(source, cpu, obj):
    command = [CLANG[0], f"--target={cpu}-pc-windows-msvc", *FLAGS, "-Os", "-c"]
    result = subprocess.run([*command, ROOT / source, "-o", obj], text=True, stderr=subprocess.PIPE)
    if result.returncode:
        raise ValueError(f"{source} for {cpu}: compiler failed\n{result.stderr}")
    check_object(source, cpu, obj)


def check_inventory(root, portable, exceptions):
    host = {"tools", "display/tests", "hal/tests", "microkernel/tests", "monitor/tests"}
    units = set()
    for folder, dirs, names in os.walk(root):
        base = Path(folder).relative_to(root)
        dirs[:] = [d for d in dirs if not d.startswith(".") and str(base / d) not in host]
        units.update(str(base / name) for name in names if Path(name).suffix in (".c", ".s", ".S"))
    known = set(portable) | set(exceptions)
    if units != known:
        raise ValueError(f"Unclassified guest sources {sorted(units - known)}, stale entries {sorted(known - units)}")
    if len(known) != len(portable) + len(exceptions):
        raise ValueError("Duplicate or conflicting guest classifications")
    for path, facts in exceptions.items():
        if len(facts) != 3 or not all(value.strip() for value in facts):
            raise ValueError(f"{path} needs an owner, reason and retirement condition")


def main():
    from guest_sources import PORTABLE, EXCEPTIONS

    check_inventory(ROOT, PORTABLE, EXCEPTIONS)
    print(subprocess.check_output([CLANG[0], "--version"], text=True).splitlines()[0])
    # The check has no publish step. Every compiler invocation gets a
    # fresh path, even when source names coincide across components.
    with TemporaryDirectory() as tmp:
        for cpu, machine in MACHINES.items():
            for unit in PORTABLE:
                obj = (Path(tmp) / cpu / unit).with_suffix(".obj")
                obj.parent.mkdir(parents=True, exist_ok=True)
                compile_unit(Path(unit), cpu, obj)
                print(f"{cpu} {machine:#06x}  {unit}")
    for path, (owner, reason, retirement) in sorted(EXCEPTIONS.items()):
        print(f"{path}  {owner}  {reason}  {retirement}")
    print(f"{len(PORTABLE)} common units on both CPUs, {len(EXCEPTIONS)} classified exceptions")


if __name__ == "__main__":
    try:
        main()
    except ValueError as error:
        raise SystemExit(str(error)) from error
