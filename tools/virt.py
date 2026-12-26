"""tools/virt.py  |  Check two clean AArch64 boots through ArmVirt.

The guest stops at a native PL011 checkpoint. The host must end QEMU.
Adapted from MD-Design scripts/probe-uefi/run.py. See docs/README.md.

Copyright (c) 2026 Mega-DOS contributors. Co-authored with OpenAI Codex.
MIT, see LICENSE.
"""

import argparse
from hashlib import sha256
import json
import math
from pathlib import Path
import re
import shlex
import socket
import subprocess
import tempfile
import time

from disk import disk_image
from engine import MACHINES, describe, evidence, flash, resolve
from ports import CPUS, check_efi, selected

SUCCESS = b"MD-CORE ARM POST-UEFI OK\r\n"
REFUSAL = b"MD-CORE ARM HANDOFF REFUSED\r\n"
PAGE_BYTES = 4096
RAM_PAGES = MACHINES["virt"].ram_mib * 1024 * 1024 // PAGE_BYTES
HEX_ADDRESS = rb"(0|[1-9A-F][0-9A-F]{0,15})"
CHECKPOINT = re.compile(
    rb"UEFI revision [0-9]{1,10} firmware [0-9]{1,10}\r\n"
    rb"Native EL[12]  stack used ([0-9]{1,5})\r\n"
    rb"MD-CORE AArch64 virt-10\.0 DT PL011 base " + HEX_ADDRESS + rb" bytes ([1-9][0-9]{0,19})\r\n"
    rb"Boot NVMe GPT EFI/BOOT/BOOTAA64\.EFI\r\n"
    rb"RAM base " + HEX_ADDRESS + rb" pages ([0-9]{1,5}) conventional ([0-9]{1,5}) "
    rb"image ([0-9]{1,5}) retained ([0-9]{1,5})\r\n" + SUCCESS)


def machine_ranges(mtree):
    if not isinstance(mtree, str) or not mtree:
        raise ValueError("Missing QEMU memory map for Arm checkpoint")
    # A FlatView shows the effective physical addresses after alias and
    # priority resolution. Only the CPU's system view can prove the ranges
    # seen by native code. QEMU prints inclusive ends.
    views = [part.splitlines() for part in re.split(r"^FlatView #[0-9]+\r?$", mtree, flags=re.M)[1:]]
    cpu = ' AS "cpu-memory-0", root: system'
    system = ' AS "memory", root: system'
    visible = [view for view in views if cpu in view]
    if len(visible) != 1 or visible[0].count(cpu) != 1 or visible[0].count(system) != 1:
        raise ValueError("Missing or ambiguous QEMU CPU memory view")
    ram, uart = [], []
    for line in visible[0]:
        region = re.fullmatch(r"  ([0-9a-f]{16})-([0-9a-f]{16}) \(prio -?[0-9]+, ([^)]*)\): (.*)", line)
        if region is None:
            continue
        start, end, kind, name = region.groups()
        extent = int(start, 16), int(end, 16)
        if kind == "ram":
            ram.append((name, extent))
        if name.split(" @", 1)[0] == "pl011":
            uart.append((kind, name, extent))
    if len(ram) != 1 or ram[0][0] != "mach-virt.ram":
        raise ValueError("Missing or ambiguous QEMU RAM range")
    if len(uart) != 1 or uart[0][:2] != ("i/o", "pl011"):
        raise ValueError("Missing or ambiguous QEMU PL011 range")
    ram_start, ram_end = ram[0][1]
    uart_start, uart_end = uart[0][2]
    if (ram_end - ram_start + 1 != RAM_PAGES * PAGE_BYTES or ram_start % PAGE_BYTES
            or uart_end < uart_start or max(ram_start, uart_start) <= min(ram_end, uart_end)):
        raise ValueError("Invalid QEMU RAM or PL011 range")
    return (ram_start, ram_end - ram_start + 1), (uart_start, uart_end - uart_start + 1)


def report(serial, negative=False, *, mtree=None):
    # Firmware shares the UART. Require one complete report starting on
    # its own line. Never skip a failed attempt to find a later success.
    first = re.search(rb"UEFI revision |Native EL|MD-CORE", serial)
    if first and (not first.start() or serial[first.start() - 1] == 10):
        native = serial[first.start():]
        if negative and native == REFUSAL:
            return native
        if not negative and (match := CHECKPOINT.fullmatch(native)):
            used, uart_base, uart_size, ram_base, pages, *counts = match.groups()
            used, pages = int(used), int(pages)
            counts = tuple(map(int, counts))
            if (0 < used <= CPUS["aarch64"].stack and used % 16 == 0
                    and min(counts) > 0 and sum(counts) == pages == RAM_PAGES):
                ram, uart = machine_ranges(mtree)
                if (int(ram_base, 16), pages * PAGE_BYTES) != ram:
                    raise ValueError("Arm checkpoint RAM does not match QEMU memory map")
                if (int(uart_base, 16), int(uart_size)) != uart:
                    raise ValueError("Arm checkpoint PL011 does not match QEMU memory map")
                return native
    raise ValueError(f"Invalid Arm checkpoint on PL011: {serial[-512:]!r}")


def qemu_memory_map(control, deadline):
    # This socket belongs to the QEMU process running the serial check.
    # It has no guest or firmware producer. Ignore asynchronous events
    # while waiting for each reply to a host-only command.
    with control.makefile("rb") as stream:
        def receive():
            while True:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError("Timed out waiting for QEMU memory map")
                control.settimeout(remaining)
                line = stream.readline(131073)
                if not line.endswith(b"\n") or len(line) > 131072:
                    raise ValueError("Missing or oversized QMP message for Arm checkpoint")
                message = json.loads(line)
                if not isinstance(message, dict):
                    raise ValueError("Invalid QMP message for Arm checkpoint")
                if "event" not in message:
                    return message

        def execute(command, **arguments):
            control.sendall(json.dumps(dict(execute=command, arguments=arguments)).encode() + b"\n")
            reply = receive()
            if "error" in reply or "return" not in reply:
                raise ValueError(f"QMP {command} failed for Arm checkpoint")
            return reply["return"]

        try:
            if "QMP" not in receive():
                raise ValueError("Missing QMP greeting for Arm checkpoint")
            execute("qmp_capabilities")
            return execute("human-monitor-command", **{"command-line": "info mtree -f"})
        except (socket.timeout, TimeoutError) as error:
            raise TimeoutError("Timed out waiting for QEMU memory map") from error


def observe(command, work, timeout, negative=False):
    # Capture only PL011. A message from QEMU on stdout or stderr is
    # never guest evidence. Each invocation has a fresh working directory.
    log = work / "serial.log"
    log.touch(exist_ok=False)

    def read():
        with log.open("rb") as stream:
            serial = stream.read(65537)
        if len(serial) > 65536:
            raise ValueError("Excessive PL011 output")
        return serial

    mtree = None
    host, child = socket.socketpair()
    with host, child:
        command = [*command, "-chardev", f"socket,id=qmp,fd={child.fileno()}",
                   "-mon", "chardev=qmp,mode=control"]
        print(shlex.join(map(str, command)), flush=True)
        with subprocess.Popen(command, cwd=work, stdin=subprocess.DEVNULL, pass_fds=(child.fileno(),)) as proc:
            child.close()
            try:
                deadline = time.monotonic() + timeout
                while True:
                    serial = read()
                    if proc.poll() is not None:
                        raise RuntimeError(f"QEMU exited ({proc.returncode}), PL011: {serial[-512:]!r}")
                    if SUCCESS in serial or REFUSAL in serial:
                        # The checkpoint halts in place. Give a reset right
                        # after the last byte time to reach -no-reboot.
                        try:
                            proc.wait(timeout=0.15)
                        except subprocess.TimeoutExpired:
                            break
                        raise RuntimeError(f"QEMU exited ({proc.returncode}) after PL011 checkpoint")
                    if time.monotonic() >= deadline:
                        raise TimeoutError(f"Timed out waiting for PL011 checkpoint: {serial[-512:]!r}")
                    time.sleep(0.05)
                if not negative and SUCCESS in serial:
                    mtree = qemu_memory_map(host, min(deadline, time.monotonic() + 5))
                    if proc.poll() is not None:
                        raise RuntimeError(f"QEMU exited ({proc.returncode}) after PL011 checkpoint")
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(timeout=2)
                    except subprocess.TimeoutExpired:
                        proc.kill()
    # Include anything emitted between spotting the marker and stopping.
    return report(read(), negative, mtree=mtree), mtree


def boot(qemu, resources, code, variables, disk, timeout, negative=False):
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)
        (work / "disk.raw").write_bytes(disk)
        fmt = flash(work, code, variables)
        command = [str(qemu), *MACHINES["virt"].arguments(),
                   "-serial", "file:serial.log",
                   "-drive", "if=pflash,format=raw,readonly=on,unit=0,file=code.fd",
                   "-drive", f"if=pflash,format={fmt},unit=1,file=vars.fd",
                   "-drive", "if=none,id=d,file=disk.raw,format=raw,snapshot=on",
                   "-device", "nvme,serial=MD0001,bus=pcie.0,addr=0x1,drive=d,bootindex=1"]
        if resources:
            command.extend(["-L", str(resources.resolve())])
        return observe(command, work, timeout, negative)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--record", type=Path, help="write checked PL011 and QEMU memory map evidence")
    parser.add_argument("--qemu")
    parser.add_argument("--code", type=Path)
    parser.add_argument("--vars", type=Path)
    parser.add_argument("--resources", type=Path)
    parser.add_argument("--timeout", type=float, default=30, help="seconds per boot")
    parser.add_argument("--negative", action="store_true", help="also require invalid.efi to refuse")
    args = parser.parse_args()
    if not math.isfinite(args.timeout) or args.timeout <= 0:
        parser.error("--timeout requires a finite positive number of seconds")
    port = selected()
    if (port.cpu.arch, port.platform) != ("aarch64", "virt"):
        parser.error("Arm checkpoint requires ARCH=aarch64 PLATFORM=virt")

    images = [port.output / "checkpoint.efi"]
    if args.negative:
        images.append(port.output / "invalid.efi")
    images_to_boot = []
    for path in images:
        data = path.read_bytes()
        check_efi(data, port.cpu, path.name)
        images_to_boot.append((path, data))

    engine = resolve(port.cpu.arch, port.output, args.qemu,
                     args.resources, args.code, args.vars)
    boots = []
    for path, data in images_to_boot:
        negative = path.name == "invalid.efi"
        disk = disk_image(data, port.cpu.arch)
        if negative:
            inputs.update(invalid_efi_sha256=sha256(data).hexdigest(),
                          invalid_disk_sha256=sha256(disk).hexdigest())
            print("Invalid handoff EFI", inputs["invalid_efi_sha256"], "disk", inputs["invalid_disk_sha256"])
        else:
            inputs = describe(engine, data, disk)
        evidence(args.record, inputs, [])
        for attempt in range(1 if negative else 2):
            print(f"Boot {attempt + 1} of {path.name}")
            serial, mtree = boot(*engine, disk, args.timeout, negative)
            boots.append((serial.decode("ascii"), mtree))
    # Keep evidence paired until serialization. All runner reports expose
    # ordered markers, but only successful Arm boots have a matching map.
    markers = [serial for serial, _ in boots]
    machine_maps = [mtree for _, mtree in boots if mtree is not None]
    evidence(args.record, dict(inputs, machine_maps=machine_maps), markers)
    for marker in markers:
        print(marker, end="")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, RuntimeError, subprocess.SubprocessError) as error:
        raise SystemExit(str(error))
