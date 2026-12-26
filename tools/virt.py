"""tools/virt.py  |  Check two clean AArch64 boots through ArmVirt.

The guest stops at a native PL011 checkpoint. The host must end QEMU.
Adapted from MD-Design scripts/probe-uefi/run.py. See docs/README.md.

Copyright (c) 2026 Mega-DOS contributors. Co-authored with OpenAI Codex.
MIT, see LICENSE.
"""

import argparse
from hashlib import sha256
import math
import os
from pathlib import Path
import plistlib
import re
import shlex
import shutil
import subprocess
import tempfile
import time

from disk import disk_image
from ports import BUILD, CPUS, ROOT, check_efi, selected

UTM = Path("/Applications/UTM.app/Contents")
RESOURCES = UTM / "Resources/qemu"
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
                    break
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
        shutil.copyfile(code, work / "code.fd")
        shutil.copyfile(variables, work / "vars.fd")
        # UTM ships a qcow2 template with the same .fd suffix as raw
        # flash. Name the format explicitly on the private writable copy.
        with (work / "vars.fd").open("rb") as stream:
            header = stream.read(80)
        fmt = "raw"
        if header.startswith(b"QFI\xfb"):
            # Copying a container alone cannot isolate a backing chain or
            # external data file. The backing offset starts at 8. For v3,
            # bit 2 of the big-endian incompatible features word is external data.
            version = int.from_bytes(header[4:8], "big")
            if (len(header) < 80 or version not in (2, 3) or any(header[8:16])
                    or (version == 3 and header[79] & 4)):
                raise ValueError("Expected a self-contained qcow2 variables template")
            fmt = "qcow2"
        command = [str(qemu), "-accel", "tcg", "-machine",
                   "virt-10.0,gic-version=3,secure=off,iommu=smmuv3,default-bus-bypass-iommu=off,acpi=off",
                   "-cpu", "cortex-a53", "-m", "128", "-smp", "1", "-nodefaults",
                   "-display", "none", "-no-reboot", "-nic", "none", "-monitor", "none",
                   "-serial", "file:serial.log",
                   "-drive", "if=pflash,format=raw,readonly=on,unit=0,file=code.fd",
                   "-drive", f"if=pflash,format={fmt},unit=1,file=vars.fd",
                   "-drive", "if=none,id=d,file=disk.raw,format=raw,snapshot=on",
                   "-device", "nvme,serial=MD0001,bus=pcie.0,addr=0x1,drive=d,bootindex=1"]
        if resources:
            command.extend(["-L", str(resources.resolve())])
        print(shlex.join(command), flush=True)
        return observe(command, work, timeout, negative)


def identify(path):
    print(f"SHA-256 {sha256(path.read_bytes()).hexdigest()}  {path}")


def emulator(requested, output):
    if requested is not None:
        executable = shutil.which(requested)
        if not executable:
            raise SystemExit(f"Cannot find QEMU executable {requested!r}")
        return Path(executable).resolve()
    executable = shutil.which("qemu-system-aarch64")
    if executable:
        return Path(executable).resolve()
    frameworks = UTM / "Frameworks"
    engine = "qemu-aarch64-softmmu"
    library = frameworks / (engine + ".framework") / engine
    if not library.is_file():
        raise SystemExit("Set QEMU_AARCH64 to qemu-system-aarch64")
    identify(library)
    wrapper = output / "utm-qemu"
    subprocess.run(["clang", ROOT / "tools/utm.c", "-F", frameworks,
                    "-framework", engine, "-Wl,-rpath," + str(frameworks),
                    "-o", wrapper], check=True, timeout=30)
    return wrapper


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default=os.getenv("QEMU_AARCH64"))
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
    inputs = []
    for path in images:
        data = path.read_bytes()
        check_efi(data, port.cpu, path.name)
        inputs.append(data)

    code = BUILD / "firmware/edk2-aarch64-code.fd"
    variables = BUILD / "firmware/edk2-aarch64-vars.fd"
    # Avoid silently pairing half a local firmware kit with UTM's other half.
    if not code.exists() and not variables.exists() and RESOURCES.is_dir():
        code = RESOURCES / "edk2-aarch64-code.fd"
        variables = RESOURCES / "edk2-arm-vars.fd"
    code, variables = args.code or code, args.vars or variables
    if code.parent == RESOURCES or variables.parent == RESOURCES:
        with (UTM / "Info.plist").open("rb") as stream:
            print("UTM firmware bundle", plistlib.load(stream)["CFBundleShortVersionString"])
    identify(code)
    identify(variables)
    qemu = emulator(args.qemu, port.output)
    identify(qemu)
    subprocess.run([qemu, "--version"], check=True, timeout=10)
    resources = args.resources or (RESOURCES if qemu.parent == port.output else None)

    for path, data in zip(images, inputs):
        negative = path.name == "invalid.efi"
        disk = disk_image(data, port.cpu.arch)
        print(f"SHA-256 {sha256(data).hexdigest()}  {path}")
        print(f"SHA-256 {sha256(disk).hexdigest()}  disk.raw")
        for attempt in range(1 if negative else 2):
            print(f"Boot {attempt + 1} of {path.name}")
            serial = boot(qemu, resources, code, variables, disk, args.timeout, negative)
            print(serial.decode("ascii"), end="")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, RuntimeError, subprocess.SubprocessError) as error:
        raise SystemExit(str(error))
