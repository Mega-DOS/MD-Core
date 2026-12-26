"""tools/engine.py  |  Select host QEMU and prepare private UEFI flash.

Each boot supplies its own temporary directory. See docs/README.md.

Copyright (c) 2026 Mega-DOS contributors. Co-authored with OpenAI Codex.
MIT, see LICENSE.
"""

from dataclasses import dataclass
from hashlib import sha256
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
from typing import NamedTuple, Optional

from ports import BUILD, ROOT

UTM = Path("/Applications/UTM.app/Contents")


@dataclass(frozen=True)
class Machine:
    machine: str
    cpu: str
    ram_mib: int = 128
    cpus: int = 1
    accelerator: str = "tcg"

    def arguments(self):
        return ["-machine", self.machine, "-accel", self.accelerator, "-cpu", self.cpu,
                "-m", str(self.ram_mib), "-smp", str(self.cpus), "-nodefaults",
                "-no-reboot", "-display", "none", "-nic", "none", "-monitor", "none"]


# The reports and actual launch commands must describe the same fixtures.
MACHINES = {
    "q35": Machine("pc-q35-10.0", "Nehalem"),
    "virt": Machine("virt-10.0,gic-version=3,secure=off,iommu=smmuv3,"
                    "default-bus-bypass-iommu=off,acpi=off", "cortex-a53"),
}


def identify(path):
    print(f"SHA-256 {sha256(path.read_bytes()).hexdigest()}  {path}")


def adapter(arch, output, key):
    frameworks = UTM / "Frameworks"
    engine = f"qemu-{arch}-softmmu"
    library = frameworks / (engine + ".framework") / engine
    if not library.is_file():
        raise ValueError(f"Set {key} to qemu-system-{arch}")
    identify(library)
    wrapper = output / "utm-qemu"
    subprocess.run(["clang", ROOT / "tools/utm.c", "-F", frameworks,
                    "-framework", engine, "-Wl,-rpath," + str(frameworks),
                    "-o", wrapper], check=True, timeout=30)
    return wrapper


class Engine(NamedTuple):
    qemu: Path
    resources: Optional[Path]
    code: Path
    variables: Path


def resolve(arch, output, qemu=None, resources=None, code=None, variables=None):
    if arch not in ("x86_64", "aarch64"):
        raise ValueError(f"Unsupported QEMU architecture: {arch}")
    bundled = UTM / "Resources/qemu"
    local = BUILD / "firmware"
    store = "i386" if arch == "x86_64" else "aarch64"
    rom = local / f"edk2-{arch}-code.fd"
    template = local / f"edk2-{store}-vars.fd"
    # Never silently complete a partial local kit with a different bundle.
    if arch == "aarch64" and not rom.exists() and not template.exists() and bundled.is_dir():
        rom = bundled / rom.name
        template = bundled / "edk2-arm-vars.fd"
    code = rom if code is None else Path(code)
    variables = template if variables is None else Path(variables)
    for path in (code, variables):
        if not path.is_file():
            raise ValueError(f"Expected a regular firmware file: {path}")
    key = "QEMU" if arch == "x86_64" else "QEMU_AARCH64"
    requested = os.getenv(key) if qemu is None else str(qemu)
    name = "qemu-system-" + arch if requested is None else requested
    executable = shutil.which(name)
    use_adapter = executable is None and requested is None
    if use_adapter:
        executable = adapter(arch, output, key)
    if use_adapter and resources is None:
        resources = bundled
    if resources is not None:
        resources = Path(resources).resolve()
        if not resources.is_dir():
            raise ValueError(f"Expected a QEMU resources directory: {resources}")
    if not executable or not Path(executable).is_file():
        raise ValueError(f"Cannot find QEMU executable {name!r}")
    if use_adapter or bundled in (code.parent, variables.parent):
        with (UTM / "Info.plist").open("rb") as stream:
            print("UTM bundle", plistlib.load(stream)["CFBundleShortVersionString"])
    return Engine(Path(executable).resolve(), resources, code.resolve(), variables.resolve())


def flash(work, code, variables):
    shutil.copyfile(code, work / "code.fd")
    shutil.copyfile(variables, work / "vars.fd")
    return variable_format(work / "vars.fd")


def variable_format(template):
    # UTM ships a qcow2 template with the same .fd suffix as raw
    # flash. Name the format explicitly on the private writable copy.
    with template.open("rb") as stream:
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
    return fmt


def describe(engine, image, disk):
    """Identify the actual boot inputs before starting a disposable guest."""
    version = subprocess.check_output([engine.qemu, "--version"], text=True, timeout=10).splitlines()[0]
    print(version)
    result = dict(qemu=str(engine.qemu), version=version,
                  code_format="raw", vars_format=variable_format(engine.variables),
                  resources=str(engine.resources) if engine.resources else None,
                  code=str(engine.code), variables=str(engine.variables),
                  qemu_sha256=sha256(engine.qemu.read_bytes()).hexdigest())
    for label, data in (("EFI", image), ("disk", disk), ("code", engine.code.read_bytes()),
                        ("vars", engine.variables.read_bytes())):
        digest = sha256(data).hexdigest()
        result[label.lower() + "_sha256"] = digest
        print(f"{label:4s}  {len(data):8d} bytes  SHA-256 {digest}")
    return result


def evidence(path, inputs, markers):
    # Only the guest runner can supply these checked COM1 or PL011 bytes.
    # The combined command never looks for success strings in host logs.
    if path:
        path.write_text(json.dumps(dict(inputs, markers=markers)))
