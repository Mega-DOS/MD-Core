"""tools/virt.py  |  Check two clean AArch64 boots through ArmVirt.

The guest stops at a native PL011 checkpoint. The host must end QEMU.
Adapted from MD-Design scripts/probe-uefi/run.py. See docs/README.md.

Copyright (c) 2026 Mega-DOS contributors. Co-authored with OpenAI Codex.
MIT, see LICENSE.
"""

import argparse
from hashlib import sha256
import math
from pathlib import Path
import re
import shlex
import subprocess
import tempfile
import time

from disk import disk_image
from engine import MACHINES, describe, evidence, flash, resolve
from ports import CPUS, check_efi, selected

SUCCESS = b"MD-CORE ARM POST-UEFI OK\r\n"
REFUSAL = b"MD-CORE ARM HANDOFF REFUSED\r\n"
CHECKPOINT = re.compile(
    rb"UEFI revision [0-9]{1,10} firmware [0-9]{1,10}\r\n"
    rb"Native EL[12]  stack used ([0-9]{1,5})\r\n"
    rb"MD-CORE AArch64 virt-10\.0 DT PL011\r\n"
    rb"Boot NVMe GPT EFI/BOOT/BOOTAA64\.EFI\r\n"
    rb"RAM base 40000000 pages 32768 conventional ([0-9]{1,5}) "
    rb"image ([0-9]{1,5}) retained ([0-9]{1,5})\r\n" + SUCCESS)


def report(serial, negative=False):
    # Firmware shares the UART. Require one complete report starting on
    # its own line. Never skip a failed attempt to find a later success.
    first = re.search(rb"UEFI revision |Native EL|MD-CORE", serial)
    if first and (not first.start() or serial[first.start() - 1] == 10):
        native = serial[first.start():]
        if negative and native == REFUSAL:
            return native
        if not negative and (match := CHECKPOINT.fullmatch(native)):
            used, *counts = map(int, match.groups())
            if (0 < used <= CPUS["aarch64"].stack and used % 16 == 0
                    and min(counts) > 0 and sum(counts) == 32768):
                return native
    raise ValueError(f"Invalid Arm checkpoint on PL011: {serial[-512:]!r}")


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

    with subprocess.Popen(command, cwd=work, stdin=subprocess.DEVNULL) as proc:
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
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    proc.kill()
    # Include anything emitted between spotting the marker and stopping.
    return report(read(), negative)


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
        print(shlex.join(command), flush=True)
        return observe(command, work, timeout, negative)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--record", type=Path, help="write checked PL011 evidence")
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
    markers = []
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
            serial = boot(*engine, disk, args.timeout, negative)
            markers.append(serial.decode("ascii"))
            print(markers[-1], end="")
    evidence(args.record, inputs, markers)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, RuntimeError, subprocess.SubprocessError) as error:
        raise SystemExit(str(error))
