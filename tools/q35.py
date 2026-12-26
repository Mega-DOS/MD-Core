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
import re
import select
import socket
import subprocess
import sys
import tempfile
import threading
import time

from artifacts import file_command
from disk import disk_image
from engine import MACHINES, describe, evidence, flash, resolve
from ports import BUILD, check_efi, selected
from screen import capture, save_screen

BANNER = b"\r\nMEGA-DOS MACHINE MONITOR "
READY = b"READY LOAD\r\n"
RUNNING = b"Running\r\n"
NAK, ENQ, ACK_PROMPT = b"\x15", b"\x05", b"\x06*"
COM1, COM1_BASE = "com1", 0x3f8


class Console:
    def __init__(self, proc, control, started, *, serial_present=True):
        self.proc, self.control = proc, control
        self.started = started
        self.cancel = threading.Event()
        self.reader = proc.stdout
        self.link = None
        self.buffer = bytearray()
        if "QMP" not in json.loads(control.readline()):
            raise RuntimeError("Missing QMP greeting")
        self.execute("qmp_capabilities")
        # The launch command binds the COM1 chardev to the sole ISA UART.
        # Confirm its byte ports before the adapter touches any register.
        serial = self.io_regions().get("serial")
        if not serial_present:
            if serial:
                raise RuntimeError(f"Unexpected serial device in the no-COM1 fixture: {serial!r}")
            self.uart_base = None
            return
        if serial != [(COM1_BASE, COM1_BASE + 7)]:
            raise RuntimeError(f"Expected designated COM1 I/O range 3F8–3FF, got {serial!r}")
        self.uart_base = serial[0][0]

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

    def io_regions(self):
        report = self.hmp("info mtree")
        match = re.search(r"^address-space: I/O\r?\n(.*?)(?=^address-space:|\Z)", report, re.M | re.S)
        if not match:
            raise RuntimeError("Missing QEMU I/O address space")
        regions = {}
        for start, end, name in re.findall(
                r"^ +([0-9a-f]+)-([0-9a-f]+) \(prio -?\d+, i/o\): ([^\r\n]+)", match[1], re.M):
            regions.setdefault(name, []).append((int(start, 16), int(end, 16)))
        if regions.get("io") != [(0, 0xffff)]:
            raise RuntimeError("Invalid QEMU I/O address space")
        return regions

    def _uart_port(self, offset):
        if not 0 <= offset < 8:
            raise ValueError("UART register lies outside COM1")
        return self.uart_base + offset

    def uart_in(self, offset):
        address = self._uart_port(offset)
        reply = self.hmp(f"i /b {address:#x}")
        match = re.search(r"= 0x([0-9a-f]{2})$", reply.strip())
        if not match:
            raise RuntimeError(f"Invalid COM1 read at {address:#x}: {reply!r}")
        return int(match[1], 16)

    def uart_out(self, offset, value):
        self.hmp(f"o /b {self._uart_port(offset):#x} {value:#04x}")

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
            if self.uart_in(7) == ord(value):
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
                self.execute("chardev-change", id=COM1, backend={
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
        self.uart_out(7, ord("C"))  # C = changed
        self.execute("chardev-send-break", id=COM1)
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
        self.execute("chardev-send-break", id=COM1)
        return self.until(b"*")


@contextmanager
def guest(qemu, resources, code, variables, disk, extra=(), *, iommu="intel-iommu",
          nvme_serial="MD0001", nvme_slot=1, nvme_nsid=None, nvme_eui64=0, serial_present=True):
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        (work / "disk.raw").write_bytes(disk)
        fmt = flash(work, code, variables)
        # Standard input and output carry raw serial bytes. Pass the other
        # end of this private socket to QEMU for control. No TCP listener.
        host, child = socket.socketpair()
        with host, child:
            host.settimeout(5)
            # Attach a GPT disk behind NVMe and let OVMF load the application.
            # The snapshot and private variable store keep each boot disposable.
            # A guest reset ends QEMU so a reboot cannot look like recovery.
            controller = f"nvme,serial={nvme_serial},bus=pcie.0,addr={nvme_slot:#x}"
            if nvme_nsid is None:
                storage = ["-device", controller + ",drive=d,bootindex=1"]
            else:
                # Attach the disk as an explicit namespace so firmware sees
                # its configured NSID and EUI-64 in the loaded device path.
                storage = ["-device", controller + ",id=loader",
                           "-device", f"nvme-ns,bus=loader,drive=d,nsid={nvme_nsid},"
                                      f"eui64={nvme_eui64:#x},bootindex=1"]
            serial = (["-chardev", f"stdio,id={COM1},mux=off,signal=off", "-serial", f"chardev:{COM1}"]
                      if serial_present else ["-serial", "none"])
            args = [qemu, *MACHINES["q35"].arguments(),
                    *(("-device", iommu) if iommu else ()),
                    "-drive", "if=pflash,format=raw,readonly=on,unit=0,file=code.fd",
                    "-drive", f"if=pflash,format={fmt},unit=1,file=vars.fd",
                    "-drive", "if=none,id=d,file=disk.raw,format=raw,snapshot=on",
                    *storage,
                    *serial,
                    "-chardev", f"socket,id=qmp,fd={child.fileno()}", "-mon", "chardev=qmp,mode=control",
                    *extra]
            if resources:
                args.extend(["-L", resources.resolve()])
            # Flush before launch so the supervisor can name even a timed-out boot.
            mode = "vga" if any(arg.startswith("VGA,") for arg in extra) else "serial"
            print(f"Q35 mode={mode}", json.dumps(list(map(str, args))), flush=True)
            started = time.monotonic()
            with subprocess.Popen(args, cwd=work, pass_fds=(child.fileno(),), bufsize=0,
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
                child.close()
                try:
                    with host.makefile("rwb", buffering=0) as control:
                        port = Console(proc, control, started, serial_present=serial_present)
                        try:
                            yield port
                            # Reset checks explicitly reap QEMU and verify
                            # its last bytes. Every other guest stays live.
                            if proc.returncode is None and proc.poll() is not None:
                                raise RuntimeError(f"QEMU exited unexpectedly ({proc.returncode})")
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


def checked_refusal(port, reason):
    transcript, _ = port.proc.communicate(timeout=30)
    stop = f"\r\nSTOP  {reason}\r\n".encode()
    if (port.proc.returncode or BANNER in transcript or b"\r\n*" in transcript
            or not transcript.endswith(stop)):
        raise RuntimeError(f"Expected safe refusal, got {transcript[-256:]!r}")
    print(f"STOP   {reason}, guest reset")


def check_serial_firmware(base):
    # QEMU supplies the SDT header and checksum. The SPCR payload describes
    # a byte-spaced 16550 and the monitor's 115200 8N1 format.
    body = bytearray(44)
    body[4:8] = bytes((1, 8, 0, 1))  # System I/O, 8 bits, bit offset zero, byte access
    body[16] = 1  # legacy PIC interrupt
    body[22] = 7  # 115200 bps
    body[24] = 1  # one stop bit
    body[28:32] = b"\xff" * 4  # no PCI device or vendor ID
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "spcr"
        extra = ("-acpitable", f"sig=SPCR,rev=2,data={path}")
        for address, irq in ((COM1_BASE, 4), (0x2f8, 3)):
            body[8:16] = address.to_bytes(8, "little")
            body[17] = irq
            path.write_bytes(body)
            with guest(*base, extra=extra) as port:
                if address == COM1_BASE:
                    if not port.ready().endswith(b"COM1  BREAK armed\r\n*"):
                        raise RuntimeError("Matching SPCR did not arm COM1")
                    print("ACPI   matching SPCR, COM1 armed")
                else:
                    checked_refusal(port, "Q35 console resources")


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
    parser.add_argument("--record", type=Path, help="write checked --test evidence")
    parser.add_argument("--qemu")
    parser.add_argument("--resources", type=Path)
    parser.add_argument("--code", type=Path)
    parser.add_argument("--vars", type=Path)
    args = parser.parse_args()
    demonstration = args.recovery or args.artifacts
    if demonstration and (args.billy or args.test or args.display or args.dma or args.native):
        parser.error("A demonstration can run alone or with --serial or --keyboard")
    port_config = selected(q35_only=True)
    image = (port_config.output / "monitor.efi").read_bytes()
    check_efi(image, port_config.cpu, "monitor.efi")
    engine = resolve(port_config.cpu.arch, port_config.output, args.qemu,
                     args.resources, args.code, args.vars)
    disk = disk_image(image)
    inputs = describe(engine, image, disk)
    if args.test:
        evidence(args.record, inputs, [])
    base = (*engine, disk)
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
        serial = check(port, BUILD / "handoff.txt")
    print("\nExtra PCI device, same disk")
    with guest(*base, extra=("-device", "qemu-xhci,addr=0x3")) as port:
        checked_refusal(port, "unsupported PCI device")
    print("\nSPCR advertises COM1 and COM2 in separate boots, same disk")
    check_serial_firmware(base)
    check_missing_console(base, image, vga)
    from check_screen import check_screen
    print("\nStandard VGA, same disk")
    with guest(*base, extra=vga) as port:
        display = check_screen(port, BUILD, supported=True)
    print("\nUnsupported VGA window, same disk")
    with guest(*base, extra=("-device", "VGA,bus=pcie.0,addr=0x2,vgamem_mb=8")) as port:
        check_screen(port, BUILD, supported=False)
    from check_keyboard import check_absent, check_keyboard
    print("\nPS/2 and COM1 together")
    with guest(*base, extra=vga) as port:
        display["keyboard_help"] = check_keyboard(port, BUILD)
    from check_buffers import check_buffers, inventory
    print("\nNamed monitor buffers")
    with guest(*base, extra=vga) as port:
        check_buffers(port, BUILD)
    print("\nNo keyboard controller")
    with guest(*base, extra=(*vga, "-machine", "i8042=off")) as port:
        check_absent(port, BUILD)
        from check_apic import check_routes
        check_routes(port, keyboard=False, keyboard_present=False)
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
    check_moved(base)
    inputs["alternate_disk_sha256"] = check_alternate_storage(engine, image)
    inputs["boots"] = {"serial": serial, "vga": display}
    evidence(args.record, inputs, [serial["prompt"], display["prompt"]])
    print("Stage 0 console, buffers, transfers, DMA, process and storage checks passed")


def check_missing_console(base, image, vga):
    from check_screen import check_no_serial
    for options in (vga, ()):
        with guest(*base, extra=options, serial_present=False) as port:
            check_no_serial(port, image, BUILD / "no-serial.png" if options else None)


def check_alternate_storage(engine, image):
    """Boot a distinct controller identity, namespace and GPT layout."""
    from check_dma import EVENTS, check_memory, check_trace
    from check_guest import banner, nvme_requester, require
    from check_storage import check_driver, check_read

    serial, nsid, eui64 = "MD0001-ALT-123456789", 7, 0x0123456789abcdef
    disk = disk_image(image, alternate=True)
    digest = sha256(disk).hexdigest()
    trace = BUILD / "alternate-storage.trace"
    extra = ("-D", str(trace), *(arg for event in EVENTS for arg in ("-trace", event)))
    print(f"\nAlternate GPT disk  {len(disk)} bytes  SHA-256 {digest}")
    with guest(*engine, disk, extra=extra, nvme_serial=serial, nvme_nsid=nsid,
               nvme_eui64=eui64) as port:
        banner(port)
        status = port.line(b"STATUS").decode()
        answer, unit = check_memory(port, status, serial=serial)
        check_trace(trace.read_text(), answer, nvme_requester(port), unit)
        path = re.search(rb"^Device path ([0-9A-F]+)\r$", port.line(b"MAP"), re.M)
        # The NVMe node stores a little-endian NSID followed by the exact
        # eight EUI bytes returned by Identify Namespace.
        node = bytes.fromhex("03 17 10 00") + nsid.to_bytes(4, "little") + eui64.to_bytes(8, "big")
        require(path and node in bytes.fromhex(path[1].decode()), "Wrong firmware namespace path")
        check_driver(port, serial=serial, nsid=nsid, blocks=len(disk) // 512)
        check_read(port, disk)
    return digest


def check_moved(base):
    """Vary one endpoint at a time, then exercise a moved pair through GO."""
    from check_guest import banner, check_status, pci_function, nvme_requester, require
    from check_dma import EVENTS, check_memory, check_trace
    from check_billy import check_go
    from check_screen import compare, video_bytes
    from check_storage import check_driver, check_read

    # These devices share the same root as the loader. Neither a second
    # matching controller nor a path through a bridge is a supported boot.
    for extra in ("nvme,serial=MD0002,addr=0x4", "pcie-root-port,addr=0x4,chassis=1"):
        with guest(*base, nvme_slot=3, extra=("-device", extra)) as port:
            output, _ = port.proc.communicate(timeout=30)
            require(port.proc.returncode == 0 and BANNER not in output and b"\r\n*" not in output
                    and output.endswith(b"\r\nSTOP  unsupported PCI device\r\n"),
                    f"Expected refusal of {extra}, got {output[-160:]!r}")
            print(f"STOP   unsupported PCI device with {extra}")

    # The same PCI identity can expose a controller memory buffer.
    # Its controls share the driver register page. Refuse it before DMA.
    with guest(*base, extra=("-global", "nvme.cmb_size_mb=1")) as port:
        output, _ = port.proc.communicate(timeout=30)
        require(port.proc.returncode == 0 and BANNER not in output and b"\r\n*" not in output
                and output.endswith(b"\r\nSTOP  NVMe BAR type\r\n"),
                f"Expected refusal of the additional NVMe decoder, got {output[-160:]!r}")
        print("STOP   NVMe BAR type with controller memory buffer")

    # On the last launch OVMF receives a different 64-bit allocation
    # budget and QEMU needs enough private MSI-X state for 513 vectors.
    # Confirm both changes independently before counting the launch.
    from check_guest import region_range
    from check_driver_dma import msix_pages
    for slot, screen in ((3, 2), (1, 4), (3, 4), (1, 2)):
        name = f"moved-{slot}-{screen}"
        trace = BUILD / f"{name}.trace"
        options = ["-device", f"VGA,bus=pcie.0,addr={screen:#x},vgamem_mb=16", "-D", str(trace)]
        alternate = (slot, screen) == (1, 2)
        if alternate:
            options.extend(["-fw_cfg", "name=opt/ovmf/X-PciMmio64Mb,string=16384",
                            "-global", "nvme.msix_qsize=513"])
        for event in EVENTS:
            options.extend(["-trace", event])
        with guest(*base, nvme_slot=slot, extra=options) as port:
            ready = banner(port)
            status = port.line(b"STATUS").decode()
            video = video_bytes(port)
            sid = nvme_requester(port)
            require(sid == slot << 3 and pci_function(port, "VGA").requester == screen << 3,
                    "QEMU did not place the expected PCI endpoints")
            check_status(port, ready, status, video)
            aperture = region_range(port, "nvme-bar0")
            if not alternate:
                ordinary = aperture
            else:
                _, _, private = msix_pages(port, pci_function(port, "NVMe").configuration, *aperture)
                require(aperture[0] != ordinary[0] and aperture[1] > ordinary[1] and len(private) > 2,
                        "Expected an alternate NVMe BAR and larger MSI-X allocation")
                print(f"BAR    alternate {aperture[0]:X} size {aperture[1]:X} private {len(private)}")
            compare(port, BUILD / f"{name}.png", ready + "STATUS\r\n" + status)
            answer, unit = check_memory(port, status)
            # Capture just the native probe before any driver commands.
            check_trace(trace.read_text(), answer, sid, unit)
            memory_map = port.line(b"MAP").decode()
            from check_apic import check_routes
            check_routes(port, keyboard=True, memory_map=memory_map)
            require("UEFI type" in memory_map and "Device path " in memory_map, "Missing boot map")
            print(name, status, memory_map)
            check_driver(port)
            check_read(port, base[-1])
            check_go(port, status=status, video=video)
            print(f"PCI    NVMe 00:{slot:02x}.0 VGA 00:{screen:02x}.0 through BREAK, READ and GO")


def check_native(base, vga):
    from check_process import check_process, check_timer
    from check_program_image import (check_program_image, check_exit, check_control,
                                     check_unsafe, check_output, check_diagnostics)
    from check_storage import check_driver, check_read, check_mismatch
    from check_streams import check_streams
    with guest(*base, extra=vga) as port:
        check_streams(port, BUILD)
    check_cpus(base, vga)
    with guest(*base, extra=vga) as port:
        check_process(port)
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
        check_mismatch(port, base[-1], "disk-guid")
    # QEMU unlinks its temporary snapshot after the first backing change.
    # Give each replacement a fresh overlay and a live boot identity.
    with guest(*base, extra=vga) as port:
        port.ready()
        check_mismatch(port, base[-1], "entry-crc")


def check_cpus(base, vga):
    """Check CPU refusals before VT-d use and run the same monitor on Westmere."""
    from check_process import check_refusal, check_process, check_timer
    from check_dma import EVENTS, TAKEOVER_EVENTS
    from check_guest import require

    def refused(cpu, reason):
        trace = BUILD / f"cpu-{cpu.replace(',', '-')}.trace"
        extra = ["-cpu", cpu, "-D", str(trace)]
        for event in EVENTS:
            extra.extend(("-trace", event))
        with guest(*base, extra=tuple(extra)) as port:
            check_refusal(port, reason)
        events = trace.read_text()
        require("pci_nvme_identify_ctrl" in events, "Missing firmware trace before CPU refusal")
        require(not any(event in events for event in TAKEOVER_EVENTS),
                f"{cpu} refusal reached native NVMe stop or VT-d translation")
        print(f"Trace  {cpu} refusal precedes native VT-d root and requester grants")

    refused("Nehalem,-nx", "NX unavailable")
    refused("Nehalem,-clflush", "CLFLUSH unavailable")
    for feature in ("sep", "syscall", "sse2"):
        refused(f"Nehalem,-{feature}", "CPU features unavailable")

    with guest(*base, extra=("-cpu", "Westmere", *vga)) as port:
        check_process(port)
        check_timer(port)
    print("CPU    Westmere passed ring 3 exits and timer preemption with VGA")


if __name__ == "__main__":
    main()
