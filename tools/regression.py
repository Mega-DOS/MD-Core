"""tools/regression.py  |  Exercise both Stage 0 UEFI paths headlessly.

Run the same builders and guest checks used for single-target work. Keep
each command, transcript and observed milestone. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import argparse
from dataclasses import asdict
import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile

from engine import MACHINES
from ports import BUILD, CPUS, ROOT, Port
from virt import report

REPORTS = BUILD / "regression"
TARGETS = (Port(CPUS["x86_64"], "q35"), Port(CPUS["aarch64"], "virt"))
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


def run_guest(port, args, record, log):
    arch, board = port.cpu.arch, port.platform
    env = dict(os.environ, ARCH=arch, PLATFORM=board)
    arm = board == "virt"
    commands = record["commands"] = []

    def run(command, *private):
        commands.append(command)
        execute([*command, *private], env, log, args.timeout)

    run(PYTHON + ["tools/build.py"] + (["--negative"] if arm else []))
    if not arm:
        run(PYTHON + ["tools/build_programs.py"])
    command = PYTHON + [f"tools/{board}.py", "--negative" if arm else "--test"]
    for key in INPUTS:
        value = getattr(args, f"{board}_{key}")
        if value is not None:
            command.extend(["--" + key, value])
    if arm:
        command.extend(["--timeout", args.virt_timeout])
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
    markers = record.get("markers", [])
    if arm:
        if len(markers) != 3:
            raise ValueError("Expected two Arm checkpoints and a refusal")
        for index, marker in enumerate(markers):
            report(marker.encode("ascii"), negative=index == 2)
    elif len(markers) != 1 or not markers[0].startswith("\r\nMEGA-DOS MACHINE MONITOR "):
        raise ValueError("Missing x86-64 monitor banner")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--virt-timeout", default="30", help="seconds per Arm boot")
    parser.add_argument("--arm-first", action="store_true")
    parser.add_argument("--timeout", type=int, default=600, help="seconds per command")
    for port in TARGETS:
        for key in INPUTS:
            parser.add_argument(f"--{port.platform}-{key}")
    args = parser.parse_args()
    if args.timeout <= 0:
        parser.error("expected a positive timeout")

    # Turn an external stop into the same cleanup path as a timeout.
    def interrupted(signum, frame):
        raise InterruptedError(f"received signal {signum}")

    signal.signal(signal.SIGTERM, interrupted)
    os.chdir(ROOT)
    REPORTS.mkdir(parents=True, exist_ok=True)
    for port in TARGETS:
        save(port.platform, {}, "pending")
        (REPORTS / f"{port.platform}.log").write_text("")
    board = "host"
    record = {}
    try:
        with (REPORTS / "host.log").open("w") as log:
            execute(["make", "test-host"], os.environ, log, args.timeout)
        print("host passed")
        for port in reversed(TARGETS) if args.arm_first else TARGETS:
            board = port.platform
            record = dict(arch=port.cpu.arch, board=board, **asdict(MACHINES[board]))
            print(f"{board} building and booting")
            with (REPORTS / f"{board}.log").open("w") as log:
                run_guest(port, args, record, log)
            save(board, record, "passed")
            print(f"{board} passed", record["markers"][0].strip().splitlines()[0 if board == "q35" else -1],
                  f"(.build/regression/{board}.json)")
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError, KeyboardInterrupt) as error:
        tail = (REPORTS / f"{board}.log").read_text(errors="replace")[-1200:]
        if board != "host":
            save(board, dict(record, error=f"{error}\n{tail}".rstrip()), "failed")
        raise SystemExit(f"{tail}\n{board} failed: {error} (see .build/regression/{board}.log)")


if __name__ == "__main__":
    main()
