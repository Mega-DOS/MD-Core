"""tools/regression.py  |  Exercise both Stage 0 UEFI paths headlessly.

Run the same builders and guest checks used for single-target work. Keep
each command, transcript and observed milestone. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import argparse
from dataclasses import asdict
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
import tempfile

from check_guest import HELP
from engine import MACHINES, UTM
from ports import BUILD, CPUS, ROOT, Port
from virt import report

REPORTS = BUILD / "regression"
PC = Port(CPUS["x86_64"], "q35")
ARM = Port(CPUS["aarch64"], "virt")
PAIRS = {"q35": ("q35", BUILD / "firmware"), "q35-utm": ("utm", UTM / "Resources/qemu")}
PYTHON = [sys.executable, "-Bu"]
INPUTS = ("qemu", "resources", "code", "vars")


def save(board, record, outcome):
    path = REPORTS / f"{board}.json"
    path.write_text(json.dumps(dict(record, outcome=outcome), indent=2) + "\n")


def execute(command, env, log, timeout):
    # QEMU is a child of the runner. Keep both in one group so even
    # a stuck runner cannot leave a guest alive after the deadline.
    print("+", command, file=log, flush=True)
    with subprocess.Popen(command, env=env, cwd=ROOT, start_new_session=True,
                          stdin=subprocess.DEVNULL, stdout=log, stderr=log) as proc:
        try:
            status = proc.wait(timeout=timeout)
            # Death by signal returns a negative status. The runner
            # may have had no opportunity to stop its own child.
            if status:
                raise RuntimeError(f"command exited with status {status}")
        except BaseException:
            try:
                os.killpg(proc.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            raise


def verify_pair(paths, expected):
    # Exact test fixtures only. The guest never sees this manifest.
    for path, key in zip(paths, ("code_sha256", "vars_sha256")):
        if not path.is_file() or sha256(path.read_bytes()).hexdigest() != expected[key]:
            raise ValueError(f"Missing or mismatched OVMF input {path} (expected {expected[key]})")


def firmware(args, name):
    prefix, default = PAIRS[name]
    code, variables = getattr(args, prefix + "_code"), getattr(args, prefix + "_vars")
    if (code is None) != (variables is None):
        raise ValueError(f"supply both --{prefix}-code and --{prefix}-vars")
    if code is None:
        return default / "edk2-x86_64-code.fd", default / "edk2-i386-vars.fd"
    return Path(code).resolve(), Path(variables).resolve()


def pc_evidence(record, expected):
    markers, boots = record.get("markers", []), record.get("boots", {})
    modes = ("serial", "vga")
    missing = [f"missing mode={mode}" for mode in modes if mode not in boots]
    if missing:
        raise ValueError("Expected serial and VGA command evidence, " + ", ".join(missing))
    if len(markers) != len(modes) or set(boots) != set(modes):
        raise ValueError("Expected one prompt for mode=serial and one for mode=vga")
    for mode, prompt in zip(modes, markers):
        boot = boots[mode]
        status = boot.get("status", "")
        ledger = re.search(r"RAM pages 32768  conventional (\d+)  image (\d+)  retained (\d+)", status)
        if (not isinstance(prompt, str) or not prompt.startswith("\r\nMEGA-DOS MACHINE MONITOR ") or not prompt.endswith("\r\n*")
                or prompt != boot.get("prompt") or boot.get("help") != HELP
                or "UEFI type" not in boot.get("map", "") or not ledger
                or sum(map(int, ledger.groups())) != 32768):
            raise ValueError(f"mode={mode} missing monitor replies or balanced RAM ledger")
        base, size = boot["ecam"]
        if (size != 256 * 1024 * 1024 or f"PCIe ECAM {base:X}  bytes {size:X}\r\n" not in status
                or f"NVMe BAR {boot['nvme'][0]:X}  " not in status):
            raise ValueError(f"mode={mode} missing PCI evidence")
        boot["pages"] = dict(zip(("conventional", "image", "retained"), map(int, ledger.groups())))
    if boots["serial"].get("break") != "BREAK\r\n*" or "GOP " in boots["serial"]["status"]:
        raise ValueError("mode=serial expected BREAK and no display")
    vga = boots["vga"]
    gop = vga.get("gop", {})
    if (vga.get("keyboard_help") != HELP or gop.get("width") != expected["width"]
            or gop.get("height") != expected["height"]
            or vga.get("framebuffer") != [gop.get("base"), 16 * 1024 * 1024]):
        raise ValueError("mode=vga missing keyboard input or wrong framebuffer")
    if (record.get("code_format") != "raw" or any(record.get(key) != expected[key]
            for key in ("code_sha256", "vars_sha256", "vars_format"))):
        raise ValueError("Incorrect firmware pair or pflash format")
    image = (PC.output / "monitor.efi").read_bytes()
    if (record.get("efi_sha256") != sha256(image).hexdigest()
            or not re.fullmatch("[0-9a-f]{64}", record.get("disk_sha256", ""))):
        raise ValueError("Missing or incorrect Q35 image and disk evidence")
    return record["efi_sha256"], record["disk_sha256"]


def run_guest(port, args, record, log, name, pair):
    arch, board = port.cpu.arch, port.platform
    env = dict(os.environ, ARCH=arch, PLATFORM=board)
    arm = board == "virt"
    commands = record["commands"] = []

    def run(command, *private):
        commands.append(command)
        execute([*command, *private], env, log, args.timeout)

    # Both Q35 runs consume the same build directory, without rebuilding.
    if name != "q35-utm":
        run(PYTHON + ["tools/build.py"] + (["--negative"] if arm else []))
        if not arm:
            run(PYTHON + ["tools/build_programs.py"])
    command = PYTHON + [f"tools/{board}.py", "--negative" if arm else "--test"]
    for key in (INPUTS if arm else ('qemu', 'resources')):
        value = getattr(args, f"{board}_{key}")
        if value is not None:
            command.extend(["--" + key, value])
    if arm:
        command.extend(["--timeout", args.virt_timeout])
    else:
        command.extend(["--code", str(pair[0]), "--vars", str(pair[1])])
    record.update(compiler=port.cpu.compiler(), flags=port.cpu.flags(),
                  compiler_version=subprocess.check_output(
                      [port.cpu.compiler()[0], "--version"], text=True, timeout=10).splitlines()[0])
    # Preserve input identities on failure. Each runner adds its checked
    # serial bytes only after the last guest has finished successfully.
    with tempfile.TemporaryDirectory(dir=REPORTS) as folder:
        proof = Path(folder) / "boot.json"
        env["TMPDIR"] = folder
        try:
            run(command, "--record", str(proof))
        finally:
            if proof.is_file():
                record.update(json.loads(proof.read_text()))
    if arm:
        markers = record.get("markers", [])
        maps = record.get("machine_maps", [])
        if not isinstance(markers, list) or len(markers) != 3 or not all(isinstance(m, str) for m in markers):
            raise ValueError("Expected two Arm checkpoints and a refusal")
        if not isinstance(maps, list) or len(maps) != 2:
            raise ValueError("Expected two QEMU memory maps for the Arm checkpoints")
        for marker, mtree in zip(markers, maps):
            report(marker.encode("ascii"), mtree=mtree)
        report(markers[2].encode("ascii"), negative=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--virt-timeout", default="30", help="seconds per Arm boot")
    parser.add_argument("--arm-first", action="store_true")
    parser.add_argument("--timeout", type=int, default=600, help="seconds per command")
    for port in (PC, ARM):
        for key in INPUTS:
            parser.add_argument(f"--{port.platform}-{key}")
    parser.add_argument("--utm-code")
    parser.add_argument("--utm-vars")
    args = parser.parse_args()
    if args.timeout <= 0:
        parser.error("expected a positive timeout")

    # Turn an external stop into the same cleanup path as a timeout.
    def interrupted(signum, frame):
        raise InterruptedError(f"received signal {signum}")

    signal.signal(signal.SIGTERM, interrupted)
    os.chdir(ROOT)
    REPORTS.mkdir(parents=True, exist_ok=True)
    targets = ("virt", *PAIRS) if args.arm_first else (*PAIRS, "virt")
    for name in targets:
        save(name, {}, "pending")
        (REPORTS / f"{name}.log").write_text("")
    report_name = "host"
    record = {}
    try:
        with (REPORTS / "host.log").open("w") as log:
            execute(["make", "test-host"], os.environ, log, args.timeout)
        print("host passed")
        manifest = json.loads((ROOT / "tools/ovmf.json").read_text())
        pairs = {}
        baseline = None
        for target in targets:
            if target == "q35":
                # Fail a missing second pair before launching the first PC.
                for pair_name in PAIRS:
                    report_name = pair_name
                    record = {}
                    pairs[pair_name] = firmware(args, pair_name)
                    verify_pair(pairs[pair_name], manifest[pair_name])
            report_name = target
            port = ARM if report_name == "virt" else PC
            record = dict(arch=port.cpu.arch, board=port.platform, target=report_name,
                          **asdict(MACHINES[port.platform]))
            print(f"{report_name} booting")
            with (REPORTS / f"{report_name}.log").open("w") as log:
                try:
                    run_guest(port, args, record, log, report_name, pairs.get(report_name))
                finally:
                    if report_name in PAIRS:
                        verify_pair(pairs[report_name], manifest[report_name])
                        record["templates_unchanged"] = True
            if report_name in PAIRS:
                identity = pc_evidence(record, manifest[report_name])
                if baseline is not None and identity != baseline:
                    raise ValueError("Q35 EFI or disk changed between firmware pairs")
                baseline = identity
            save(report_name, record, "passed")
            lines = record["markers"][0].strip().splitlines()
            print(f"{report_name} passed", lines[0 if report_name in PAIRS else -1],
                  f"(.build/regression/{report_name}.json)")
    except (OSError, ValueError, TypeError, KeyError, IndexError, RuntimeError,
            subprocess.SubprocessError, KeyboardInterrupt) as error:
        output = (REPORTS / f"{report_name}.log").read_text(errors="replace")
        tail = output[-1200:]
        # This identifies the last attempted launch even if its process
        # group was killed. A log line can never establish success.
        launches = [line for line in output.splitlines() if line.startswith("Q35 mode=")]
        if launches:
            record["last_launch"] = launches[-1]
            tail = "Last launch " + launches[-1] + "\n" + tail
        if report_name != "host":
            save(report_name, dict(record, error=f"{error}\n{tail}".rstrip()), "failed")
        raise SystemExit(f"{tail}\n{report_name} failed: {error} (see .build/regression/{report_name}.log)")


if __name__ == "__main__":
    main()
