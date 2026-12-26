"""tools/build_programs.py  |  Cross-build ordinary, uploadable Stage 0 images.

Keep these programs out of the boot image. Reuse the guest C stack checker
and the monitor examples' PE envelope. See ../programs/docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import os
from pathlib import Path
from struct import unpack_from
import subprocess
from tempfile import TemporaryDirectory

from build import bounds, check_budget, checked_objects, linker
from ports import ROOT, check_object, check_pe, publish, selected
from program import executable


def build(port, work, source):
    objects, graph, frames = checked_objects(port.cpu, work, [source], port.cpu.flags(), "-Oz", {})
    # start.S reserves four argument slots and CALL pushes the return
    # address. INT 81h and INT 80h use the kernel's interrupt stack.
    check_budget(bounds(graph, frames), "program_main", 40, 4096)
    image = work / "linked.exe"
    subprocess.run(linker() + ["/entry:start", "/nodefaultlib", "/fixed", "/base:0x40000000",
                               "/subsystem:native", "/timestamp:0", "/merge:.rdata=.text",
                               "/out:" + str(image), work / "start.obj", *objects], check=True)
    data = image.read_bytes()
    check_pe(data, port.cpu, source)
    pe, = unpack_from("<I", data, 60)
    opt = pe + 24
    section = opt + 240
    entry, = unpack_from("<I", data, opt + 16)
    size, rva, raw, offset = unpack_from("<IIII", data, section + 8)
    flags, = unpack_from("<I", data, section + 36)
    # Repack only the single RX page at its linked address. An extra
    # section or a nonempty data directory would be silently lost here.
    if (unpack_from("<H", data, pe + 6)[0] != 1 or data[section:section+8] != b".text\0\0\0"
            or flags != 0x60000020 or entry != rva or rva != 4096
            or not 0 < size <= min(raw, 4096) or offset + raw > len(data)
            or any(data[opt+112:section])):
        raise ValueError(f"{source} needs more than a single static RX page")
    output = work / (source.stem + ".exe")
    output.write_bytes(executable(data[offset:offset+size]))
    publish(port, output)


if __name__ == "__main__":
    port = selected(q35_only=True)
    os.chdir(ROOT)
    port.output.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=port.output) as directory:
        work = Path(directory)
        subprocess.run(port.cpu.compiler() + ["-c", "programs/start.S", "-o", work / "start.obj"], check=True)
        check_object("programs/start.S", port.cpu, work / "start.obj")
        for source in sorted(Path("programs").rglob("*.c")):
            build(port, work, source)
