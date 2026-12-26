"""tools/q35.py  |  Run the temporary developer disk on one headless Q35.

Validate the selected port and PE machine before starting the emulator.
Both interactive use and the guest tests share COM1. Keep QEMU control
and optional keyboard events on a private socket. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import argparse
import array
from contextlib import contextmanager
from hashlib import sha256
import json
import os
from pathlib import Path
import select
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time

from artifacts import file_command
from disk import disk_image
from ports import BUILD, ROOT, check_efi, selected
from screen import capture, save_screen

UTM = Path("/Applications/UTM.app/Contents")
BANNER = b"\r\nMEGA-DOS MACHINE MONITOR "
READY = b"READY LOAD\r\n"
RUNNING = b"Running\r\n"
NAK, ENQ, ACK_PROMPT = b"\x15", b"\x05", b"\x06*"


def emulator():
    executable = shutil.which(os.getenv("QEMU", "qemu-system-x86_64"))
    if not executable and UTM.is_dir() and "QEMU" not in os.environ:
        executable = BUILD / "utm-qemu"
        frameworks = UTM / "Frameworks"
        subprocess.run(["clang", ROOT / "tools/utm.c", "-F", frameworks,
                        "-framework", "qemu-x86_64-softmmu", "-Wl,-rpath," + str(frameworks),
                        "-o", executable], check=True)
    if not executable:
        raise SystemExit("Set QEMU to qemu-system-x86_64")
    return Path(executable).resolve()


class Console:
    def __init__(self, proc, control, started):
        self.proc, self.control = proc, control
        self.started = started
        self.cancel = threading.Event()
        self.reader = proc.stdout
        self.link = None
        self.buffer = bytearray()
        if "QMP" not in json.loads(control.readline()):
            raise RuntimeError("Missing QMP greeting")
        self.execute("qmp_capabilities")

    # The QEMU Machine Protocol (QMP) may send unsolicited events between
    # a request and its response. Keep one outstanding request at a time.
    def execute(self, command, *, _fd=None, **args):
        packet = {"execute": command, "arguments": args}
        request = json.dumps(packet).encode() + b"\n"
        if _fd is None:
            if self.control.write(request) != len(request):
                raise RuntimeError("Short QMP request")
        else:
            # SCM_RIGHTS passes an open socket alongside the QMP request.
            # A file descriptor number alone is meaningful only to its
            # owner. Close our duplicate of the control socket afterward.
            with socket.fromfd(self.control.fileno(), socket.AF_UNIX, socket.SOCK_STREAM) as qmp:
                qmp.settimeout(5)
                rights = [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array.array("i", [_fd]))]
                if qmp.sendmsg([request], rights) != len(request):
                    raise RuntimeError("Short QMP descriptor handoff")
        while True:
            reply = json.loads(self.control.readline())
            if "event" in reply:
                continue
            if "error" in reply:
                raise RuntimeError(reply["error"])
            return reply["return"]

    def hmp(self, command):
        return self.execute("human-monitor-command", **{"command-line": command})

    def write(self, data):
        if self.link:
            self.link.sendall(data)
        else:
            while data:
                sent = self.proc.stdin.write(data)
                if not sent:
                    raise RuntimeError("Closed COM1 input")
                data = data[sent:]

    def read(self):
        return os.read(self.reader.fileno(), 4096)

    def _read_more(self, deadline):
        left = deadline - time.monotonic()
        if left <= 0 or not select.select([self.reader], [], [], left)[0]:
            raise RuntimeError(f"Timed out reading COM1, got {self.buffer[-512:]!r}")
        chunk = self.read()
        if not chunk or len(self.buffer) > 65536:
            raise RuntimeError(f"Closed or excessive serial output: {self.buffer[-512:]!r}")
        self.buffer.extend(chunk)

    def take(self, count):
        # Binary data includes every text delimiter. Read by count and
        # leave any following trailer in the same buffer as until().
        deadline = time.monotonic() + 5
        while len(self.buffer) < count:
            self._read_more(deadline)
        data = bytes(self.buffer[:count])
        del self.buffer[:count]
        return data

    def expect(self, reply):
        # No scanning for ACK inside possibly stale output. Even one
        # unexpected byte invalidates the exchange. Stop on uncertainty.
        deadline = time.monotonic() + 3
        while len(self.buffer) < len(reply) and reply.startswith(self.buffer):
            self._read_more(deadline)
        if self.buffer != reply:
            raise RuntimeError(f"Expected {reply!r}, got {self.buffer[:80]!r}")
        self.buffer.clear()

    def _wait_uart(self, value):
        deadline = time.monotonic() + 3
        while time.monotonic() < deadline:
            if self.hmp("i /b 0x3ff").strip().endswith(f"= {ord(value):#04x}"):
                return
            time.sleep(0.005)
        raise RuntimeError(f"Guest did not reach COM1 recovery state {value}")

    def _replace_link(self):
        # QEMU can still have bytes queued beyond the guest FIFO. Attach
        # a brand-new socket pair in place of BOTH directions of COM1.
        # Only the private QMP connection survives this change.
        link, peer = socket.socketpair()
        try:
            with peer:
                self.execute("getfd", fdname="fresh", _fd=peer.fileno())
                address = {"type": "fd", "data": {"str": "fresh"}}
                self.execute("chardev-change", id="com1", backend={
                    "type": "socket", "data": {"addr": address, "server": False}})
        except BaseException:
            link.close()
            raise
        if self.link:
            self.link.close()
        else:
            self.proc.stdin.close()
            self.proc.stdout.close()
        self.buffer.clear()
        self.reader = self.link = link
        link.settimeout(5)

    def reset_link(self):
        # UART scratch (COM1 + 7) is a side channel on this Q35 fixture.
        # Tell the guest the link changed only AFTER replacing the queues.
        # BREAK wakes the guest to flush the UART. Wait for its receipt
        # before sending anything, even the synchronization enquiry.
        self._wait_uart("Q")
        self._replace_link()
        self.hmp("o /b 0x3ff 0x43")  # C = changed
        self.execute("chardev-send-break", id="com1")
        self._wait_uart("E")

    def recover(self):
        self.reset_link()
        self.write(ENQ)
        self.expect(ACK_PROMPT)

    # A pipe read can split a line or return multiple lines. Consume just
    # through the marker and leave the rest for the next step. This helper
    # only frames text replies. A binary payload could contain any marker.
    def until(self, marker, timeout=3, alternate=None):
        deadline = time.monotonic() + timeout
        # EXAM can print a literal star in its ASCII column. A prompt
        # starts a line, either by itself after an empty command or
        # immediately after CR LF. The pair can straddle two pipe reads.
        boundary = b"\r\n*" if marker == b"*" else marker
        while True:
            if marker == b"*" and self.buffer.startswith(b"*"):
                end = 1
                break
            if alternate and self.buffer.startswith(alternate):
                end = len(alternate)
                break
            pos = self.buffer.find(boundary)
            if pos >= 0:
                end = pos + len(boundary)
                break
            self._read_more(deadline)
        result = bytes(self.buffer[:end])
        del self.buffer[:end]
        return result

    # Firmware talks over COM1 too. Only the native banner followed by a
    # prompt means the guest has finished the hardware checks.
    def ready(self):
        self.until(BANNER, 30)
        return BANNER + self.until(b"\r\n*")

    def line(self, data):
        self.write(data + b"\r\n")
        # LOAD yields to the frame receiver instead of printing a star.
        return self.until(b"*", alternate=READY)

    def operator(self, line):
        # Only a host file command may start an export. A text terminal
        # cannot safely display arbitrary control bytes or find its prompt
        # by scanning the payload. Validate edits before sending the line.
        summary = file_command(self, line)
        if summary is not None:
            return (summary + "\r\n*").encode()
        if line == ":break":
            return self.send_break()
        if len(line) > 79 or any(not " " <= c <= "~" for c in line):
            return b"Host expects up to 79 printable ASCII characters\r\n*"
        if line.upper().split()[:1] == ["GO"]:
            # A single CR ends monitor input. The next byte on COM1
            # belongs to the destination or to the emergency STOP path.
            self.write(line.encode("ascii") + b"\r")
            return None
        # A running program has no prompt yet. Let both operator UIs
        # accept a physical BREAK while a spin owns the guest CPU.
        if line.upper().split()[:1] in (["RUN"], ["CONT"]):
            self.write(line.encode("ascii") + b"\r\n")
            reply = self.until(b"*", alternate=RUNNING)
            if reply == RUNNING and (self.buffer or select.select([self.reader], [], [], 0.05)[0]):
                reply += self.until(b"*")
            return reply
        return self.line(line.encode("ascii"))

    # QMP acceptance proves only that QEMU received our request. Wait for
    # the guest's reply on COM1 to establish that the UART event arrived.
    def send_break(self):
        self.execute("chardev-send-break", id="com1")
        return self.until(b"*")


@contextmanager
def guest(qemu, resources, code, variables, disk, extra=(), *, iommu="intel-iommu",
          nvme_serial="MD0001"):
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        (work / "disk.raw").write_bytes(disk)
        shutil.copyfile(code, work / "code.fd")
        shutil.copyfile(variables, work / "vars.fd")
        # Standard input and output carry raw serial bytes. Pass the other
        # end of this private socket to QEMU for control. No TCP listener.
        host, child = socket.socketpair()
        with host, child:
            host.settimeout(5)
            # Attach a GPT disk behind NVMe and let OVMF load the application.
            # The snapshot and private variable store keep each boot disposable.
            # A guest reset ends QEMU so a reboot cannot look like recovery.
            args = [qemu, "-machine", "pc-q35-10.0", "-accel", "tcg", "-cpu", "Nehalem",
                    "-m", "128", "-smp", "1", "-nodefaults", "-no-reboot", "-display", "none",
                    "-nic", "none", "-monitor", "none",
                    *(("-device", iommu) if iommu else ()),
                    "-drive", "if=pflash,format=raw,readonly=on,unit=0,file=code.fd",
                    "-drive", "if=pflash,format=raw,unit=1,file=vars.fd",
                    "-drive", "if=none,id=d,file=disk.raw,format=raw,snapshot=on",
                    "-device", f"nvme,serial={nvme_serial},bus=pcie.0,addr=0x1,drive=d,bootindex=1",
                    "-chardev", "stdio,id=com1,mux=off,signal=off", "-serial", "chardev:com1",
                    "-chardev", f"socket,id=qmp,fd={child.fileno()}", "-mon", "chardev=qmp,mode=control",
                    *extra]
            if resources:
                args.extend(["-L", resources.resolve()])
            started = time.monotonic()
            with subprocess.Popen(args, cwd=work, pass_fds=(child.fileno(),), bufsize=0,
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
                child.close()
                try:
                    with host.makefile("rwb", buffering=0) as control:
                        port = Console(proc, control, started)
                        try:
                            yield port
                        finally:
                            if port.link:
                                port.link.close()
                finally:
                    if proc.poll() is None:
                        proc.terminate()
                        try:
                            proc.wait(timeout=3)
                        except subprocess.TimeoutExpired:
                            proc.kill()


def interactive(port, greeting, display=False):
    def show(data):
        if display:
            save_screen(BUILD / "live.png", *capture(port))
        print(data.decode(), end="", flush=True)

    if display:
        print(f"Guest screen at each prompt  {BUILD / 'live.png'}")
    print("Host controls  :break sends serial BREAK, :quit exits QEMU")
    print("Host files  :load NAME PATH   :save NAME PATH   :dump NAME PATH")
    show(greeting)
    try:
        while True:
            line = input()
            if line == ":quit":
                break
            reply = port.operator(line)
            if reply is None:
                print("GO submitted. Type :quit to end QEMU.", file=sys.stderr, flush=True)
                while True:
                    readers = select.select([port.reader, sys.stdin], [], [])[0]
                    if port.reader in readers:
                        data = port.read()
                        if not data:
                            return
                        sys.stdout.buffer.write(data)
                        sys.stdout.buffer.flush()
                    if sys.stdin in readers and input() == ":quit":
                        return
            if reply == RUNNING:
                show(reply)
                print("Type :break to suspend the program")
                while True:
                    readers = select.select([port.reader, sys.stdin], [], [])[0]
                    if port.reader in readers:
                        reply = port.until(b"*")
                        break
                    command = input()
                    if command == ":quit":
                        return
                    if command == ":break":
                        reply = port.send_break()
                        break
                    print("Program running. Type :break or :quit")
            if reply == READY:
                # Bare LOAD has no host file. Preserve the operator's
                # chance to interrupt the real receiver with BREAK.
                print("READY LOAD\nPress Return to send BREAK and recover COM1")
                input()
                port.execute("chardev-send-break", id="com1")
                port.expect(NAK)
                port.recover()
                reply = b"INCOMPLETE  COM1 recovered\r\n*"
            show(reply)
    except (EOFError, KeyboardInterrupt):
        print()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--test", action="store_true")
    mode.add_argument("--billy", action="store_true", help="exercise hand entry on disposable Q35")
    mode.add_argument("--native", action="store_true", help="exercise processes and native reads")
    mode.add_argument("--dma", action="store_true", help="trace Q35 DMA and test failure paths")
    demo = parser.add_mutually_exclusive_group()
    demo.add_argument("--artifacts", action="store_true", help="round-trip files on a live Q35")
    demo.add_argument("--recovery", action="store_true", help="interrupt uploads on a live Q35")
    mode.add_argument("--display", action="store_true", help="attach VGA and capture each prompt")
    mode.add_argument("--serial", action="store_true", help="stay on COM1 after a demonstration")
    mode.add_argument("--keyboard", action="store_true", help="show guest pixels in a PS/2 window")
    parser.add_argument("--resources", type=Path, default=UTM / "Resources/qemu" if UTM.is_dir() else None)
    parser.add_argument("--code", type=Path)
    parser.add_argument("--vars", type=Path)
    args = parser.parse_args()
    demonstration = args.recovery or args.artifacts
    if demonstration and (args.billy or args.test or args.display or args.dma or args.native):
        parser.error("A demonstration can run alone or with --serial or --keyboard")
    port_config = selected(q35_only=True)
    image = (port_config.output / "monitor.efi").read_bytes()
    check_efi(image, port_config.cpu, "monitor.efi")
    qemu = emulator()
    resources = args.resources
    code = args.code or BUILD / "firmware/edk2-x86_64-code.fd"
    variables = args.vars or BUILD / "firmware/edk2-i386-vars.fd"
    if not code.is_file() or not variables.is_file():
        parser.error("Specify OVMF --code and --vars")
    disk = disk_image(image)
    print(subprocess.check_output([qemu, "--version"], text=True).splitlines()[0])
    for label, data in (("EFI", image), ("disk", disk), ("OVMF", code.read_bytes()),
                        ("vars", variables.read_bytes())):
        print(f"{label:4s}  {len(data):8d} bytes  SHA-256 {sha256(data).hexdigest()}")
    base = qemu, resources, code, variables, disk
    vga = ("-device", "VGA,bus=pcie.0,addr=0x2,vgamem_mb=16")
    print("Q35   Expect VT-d permission faults during the NVMe startup check.")
    if args.billy or args.test:
        from check_billy import check_billy
        check_billy(base, vga, guest, BUILD)
        if args.billy:
            return
    if args.native:
        return check_native(base, vga)
    if args.dma or args.test:
        from check_dma import check_dma
        if args.dma:
            return check_dma(guest, base, vga, BUILD, BANNER)
    video = args.display or args.keyboard or demonstration
    with guest(*base, extra=vga if video else ()) as port:
        if demonstration:
            if args.recovery:
                from check_recovery import check_recovery
                check_recovery(port, BUILD)
            else:
                from check_artifacts import check_artifacts
                check_artifacts(port, BUILD)
            if not (args.serial or args.keyboard):
                return
        if not args.test:
            # The demo already consumed the boot banner. Ask that same
            # guest for its inventory so the operator can work with the
            # surviving buffers on COM1 without opening a desktop window.
            greeting = port.line(b"BUFFERS") if demonstration else port.ready()
            if args.keyboard:
                from window import operate
                return operate(port, greeting)
            return interactive(port, greeting, args.display)
        from check_guest import check
        check(port, BUILD / "handoff.txt")
    print("\nExtra PCI device, same disk")
    with guest(*base, extra=("-device", "qemu-xhci,addr=0x3")) as port:
        transcript, _ = port.proc.communicate(timeout=30)
        if (port.proc.returncode or BANNER in transcript or b"\r\n*" in transcript
                or not transcript.endswith(b"\r\nSTOP  unsupported PCI device\r\n")):
            raise RuntimeError(f"Expected safe refusal, got {transcript[-256:]!r}")
        print("STOP  unsupported PCI device, guest reset")
    from check_screen import check_screen
    print("\nStandard VGA, same disk")
    with guest(*base, extra=vga) as port:
        check_screen(port, BUILD, supported=True)
    print("\nUnsupported VGA window, same disk")
    with guest(*base, extra=("-device", "VGA,bus=pcie.0,addr=0x2,vgamem_mb=8")) as port:
        check_screen(port, BUILD, supported=False)
    from check_keyboard import check_absent, check_keyboard
    print("\nPS/2 and COM1 together")
    with guest(*base, extra=vga) as port:
        check_keyboard(port, BUILD)
    from check_buffers import check_buffers, inventory
    print("\nNamed monitor buffers")
    with guest(*base, extra=vga) as port:
        check_buffers(port, BUILD)
    print("\nNo keyboard controller")
    with guest(*base, extra=(*vga, "-machine", "i8042=off")) as port:
        check_absent(port, BUILD)
        if port.line(b"buffers").decode() != inventory(2097152):
            raise RuntimeError("Fresh guest inherited monitor buffers")
    from check_recovery import check_recovery
    print("\nCOM1 transfer recovery")
    with guest(*base, extra=vga) as port:
        check_recovery(port, BUILD)
    from check_artifacts import check_artifacts
    print("\nCOM1 artifact files")
    with guest(*base, extra=vga) as port:
        check_artifacts(port, BUILD)
    check_dma(guest, base, vga, BUILD, BANNER)
    check_native(base, vga)
    print("Stage 0 console, buffers, transfers, DMA, process and storage checks passed")


def check_native(base, vga):
    from check_process import check_process, check_no_nx, check_timer
    from check_program_image import (check_program_image, check_exit, check_control,
                                     check_unsafe, check_output, check_diagnostics)
    from check_storage import check_driver, check_read, check_mismatch
    from check_streams import check_streams
    with guest(*base, extra=vga) as port:
        check_streams(port, BUILD)
    with guest(*base, extra=("-cpu", "Nehalem,-nx")) as port:
        check_no_nx(port)
    with guest(*base, extra=vga) as port:
        check_process(port, 1280 * 800 * 4)
        check_timer(port)
        check_program_image(port)
        check_exit(port)
        check_output(port)
        check_diagnostics(port, BUILD)
        check_control(port)
        check_unsafe(port)
        check_driver(port)
        save_screen(BUILD / "process.png", *capture(port))
        check_read(port, base[-1])
        save_screen(BUILD / "read.png", *capture(port))
        check_mismatch(port, base[-1])


if __name__ == "__main__":
    main()
