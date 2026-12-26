"""tools/check_streams.py  |  Exercise real Stage 0 programs over COM1.

Upload each PE image like any other file. Check replies and compare exports
on the host independently of the program. See ../programs/docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from pathlib import Path
from tempfile import TemporaryDirectory
import re
import time

from artifacts import ACK, begin, export, packets, upload
from check_buffers import examination, ram
from check_guest import banner, require
from check_screen import compare
from keyboard import type_keys


def command(port, line, expected="OK"):
    reply = port.line(line.encode()).decode()
    require(reply == expected + "\r\n*", f"{line} returned {reply!r}, expected {expected!r}")
    return reply


def install(port, directory, name):
    image = (directory / (name.lower() + ".exe")).read_bytes()
    command(port, f"CREATE {name} {len(image)}")
    upload(port, name, image)


def check_bytes(port, name, expected, incomplete=False):
    with TemporaryDirectory() as tmp:
        path, size = export(port, name, Path(tmp) / name, diagnostic=incomplete)
        require(size == len(expected) and path.read_bytes() == expected,
                f"Wrong bytes in {name} ({size} bytes, expected {len(expected)})")


def check_result(port, name, data, complete, interrupt=False):
    before = port.line(b"BUFFERS")
    preview = examination(0, data) if data else "Outside buffer length"
    command(port, f"EXAM {name} 0", preview)
    if interrupt:
        # Stop DUMP after the prefix has arrived but before its ACK.
        begin(port, b"DUMP", name, True)
        header, first, _ = packets(data)
        port.expect(header)
        port.write(ACK)
        port.expect(first)
        port.execute("chardev-send-break", id="com1")
        port.recover()
    check_bytes(port, name, data, not complete)
    require(port.line(b"BUFFERS") == before, "Export or inspection changed eligibility")
    command(port, "CREATE LENGTH 8")
    if complete:
        command(port, f"RUN COUNT {name} LENGTH", "Running\r\nUser CS 33  exit 0")
        check_bytes(port, "LENGTH", str(len(data)).encode())
    else:
        command(port, f"SAVE {name}", "Incomplete output. Use DUMP")
        command(port, f"RUN {name}", "RUN refused Incomplete output. Use DUMP")
        command(port, f"RUN COUNT {name} LENGTH", "RUN refused Input requires a complete buffer")
        command(port, "PUT LENGTH -")  # refusal did not consume the reservation
    command(port, "DROP LENGTH")


def check_producer(port, directory):
    # The plan supplies the exit choice and the two counts the producer
    # must observe. Compare against the independent results in spec 12.
    # Capacity zero means absent. E requests zero bytes on both writers.
    cases = (
        # mode, capacity o/e, complete o/e (None means no such result)
        ("0", 3, 3, True, True), ("0", 3, 2, True, False),
        ("0", 2, 3, False, True), ("0", 2, 2, False, False),
        ("7", 3, 3, False, True), ("7", 3, 2, False, False),
        ("7", 2, 3, False, True), ("7", 2, 2, False, False),
        ("F", 3, 3, False, False), ("F", 2, 3, False, False),
        ("0", 0, 3, None, True), ("0", 3, 0, True, None),
        ("0", 0, 0, None, None), ("0", 0, 2, None, False),
        ("7", 0, 3, None, True), ("E", 3, 3, True, True),
    )
    with (directory / "completion.log").open("w") as record:
        for mode, output, log, good_output, good_log in cases:
            destinations = (("BIN", output, b"\x00\x80\xff", good_output),
                            ("LOG", log, b"Run", good_log))
            command(port, "CREATE PLAN 3")
            upload(port, "PLAN", bytes((ord(mode), output, log)))
            for name, size, _, _ in destinations:
                if size:
                    command(port, f"CREATE {name} {size}")
            run = f"RUN PRODUCER PLAN {'BIN' if output else '-'} {'LOG' if log else '-'}"
            loss = "Output incomplete\r\n" if good_output is False else ""
            if good_log is False:
                loss += "Diagnostics incomplete\r\n"
            end = {"0": "exit 0", "7": "exit 7", "F": "fault 6  error 0", "E": "exit 0"}[mode]
            reply = command(port, run, f"Running\r\n{loss}User CS 33  {end}")
            print(f"Plan {mode}, capacities {output}/{log}\n*{run}\n{reply}", file=record)
            for name, size, data, complete in destinations:
                if size:
                    expected = b"" if mode == "E" else data[:size]
                    check_result(port, name, expected, complete,
                                 interrupt=(mode == "0" and name == "LOG" and output == 3 and log == 2))
                    print(name, "SAVE" if complete else "DUMP", expected.hex(" "), file=record)
                    command(port, f"DROP {name}")
            command(port, "DROP PLAN")
    command(port, "CREATE LOG 3")
    command(port, "RUN PRODUCER - - LOG", "Running\r\nUser CS 33  exit 0")
    check_bytes(port, "LOG", b"Run")
    command(port, "DROP LOG")
    print(f"Results  {len(cases)} producer cases, interrupted DUMP, reader and export checks passed")


def check_input(port):
    # Make a one-page hole before a live reservation. A multi-page source
    # must skip the obstacle, while the unused tail stays outside EOF.
    command(port, "CREATE HOLE 4K")
    command(port, "CREATE GAP 4K")
    command(port, "PUT GAP DEADBEEF")
    command(port, "DROP HOLE")
    command(port, "CREATE SRC 12K")
    command(port, "CREATE DEST 32")
    before = port.line(b"BUFFERS")
    for args in ("GONE DEST", "SRC DEST", "COUNT DEST", "GAP GAP", "GAP DEST GAP",
                 "GAP DEST DEST", "GAP DEST MISSING", "DEST DEST"):
        reply = port.line(f"RUN COUNT {args}".encode())
        require(reply.startswith(b"RUN refused "), f"Accepted {args!r}: {reply!r}")
        require(port.line(b"BUFFERS") == before, "Input refusal changed inventory")

    command(port, "RUN COUNT GAP DEST - GAP", "Too many arguments")
    require(port.line(b"BUFFERS") == before, "Extra role consumed a reservation")
    payload = bytes(range(256)) * 32 + b"\x00\r\n\x1a\xff"
    upload(port, "SRC", payload)
    check_bytes(port, "SRC", payload)
    for _ in range(2):
        command(port, "RUN COUNT SRC DEST", "Running\r\nUser CS 33  exit 0")
        check_bytes(port, "DEST", b"8197")
        command(port, "DROP DEST")
        command(port, "CREATE DEST 32")
    command(port, "RUN COUNT SRC", "Running\r\nUser CS 33  exit 0")
    check_bytes(port, "SRC", payload)
    check_bytes(port, "GAP", bytes.fromhex("deadbeef"))
    command(port, "DROP SRC")
    command(port, "CREATE SRC 1")
    upload(port, "SRC", b"")
    command(port, "RUN COUNT", "Running\r\nUser CS 33  exit 1")
    command(port, "RUN COUNT SRC DEST", "Running\r\nUser CS 33  exit 0")
    check_bytes(port, "DEST", b"0")
    for name in ("GAP", "SRC", "DEST"):
        command(port, "DROP " + name)
    print("COUNT  absent vs empty, 8197 bytes twice across disjoint pages, source intact")


def check_rights(port):
    for data in (None, b"", bytes(range(256))):
        if data is not None:
            command(port, "CREATE SRC 4K")
            upload(port, "SRC", data)
        command(port, "CREATE BIN 1")
        command(port, "CREATE LOG 1")
        count = len(data or b"")
        source = "SRC" if data is not None else "-"
        command(port, f"RUN PROBE {source} BIN LOG",
                "Running\r\n" + ("Output incomplete\r\n" if count else "") +
                f"User CS 33  exit {count}")
        if data is not None:
            check_bytes(port, "SRC", data)
            command(port, "DROP SRC")
        for name in ("BIN", "LOG"):
            check_bytes(port, name, b"", name == "BIN" and count != 0)
            command(port, "DROP " + name)
    print("PROBE  zero requests, wrong directions, 256 octets, partial read and stable EOF")


def interrupt_after(port, line, prefix, memory, copies=1):
    port.write(line.encode() + b"\r\n")
    port.expect(b"Running\r\n")
    # Wait for real bytes at the start of an image page, not a fixed
    # sleep after launch. Inspect only the disposable guest via QMP.
    deadline = time.monotonic() + 3
    while True:
        snapshot = ram(port, *memory)
        if sum(snapshot.startswith(prefix, i) for i in range(0, len(snapshot), 4096)) >= copies:
            break
        require(time.monotonic() < deadline, f"{line} never produced {prefix!r}")
    stopped = port.send_break()
    require(stopped == b"BREAK  suspended\r\n*", f"{line} failed to stop: {stopped!r}")


def image_memory(port):
    status = port.line(b"STATUS").decode()
    base = int(re.search(r"image ([0-9A-F]+)  map entries", status)[1], 16)
    pages = int(re.search(r"image (\d+)  retained", status)[1])
    return base, pages * 4096


def check_parked(port, program, output, log):
    saved = port.line(b"REGS")
    require(saved.startswith(b"User CS 33  RIP "), f"Missing user frame: {saved!r}")
    inventory = port.line(b"BUFFERS")
    for name in (program, "SRC", "BIN", "LOG"):
        require(re.search(fr"^{name} +\d+ +\d+  IN USE\r$".encode(), inventory, re.M),
                f"{name} was not pinned: {inventory!r}")
        for verb, message in (("DROP", "Buffer in use"), ("SAVE", "Buffer in use"),
                              ("DUMP", "Buffer in use"), ("LOAD", "Buffer is not empty")):
            command(port, f"{verb} {name}", message)
        command(port, f"put {name} 00 ff", "Buffer is not empty")
    command(port, "RUN COUNT SRC FRESH", "RUN refused Process suspended")
    require(port.line(b"REGS") == saved and port.line(b"BUFFERS") == inventory,
            "Refusal changed the parked frame or buffer inventory")
    for name, prefix in (("BIN", output), ("LOG", log)):
        command(port, f"EXAM {name} 0", examination(0, prefix) if prefix else "Outside buffer length")


def check_lifetime(port, directory):
    from program import executable
    memory = image_memory(port)
    data = b"ABCDEFGHIJKLMNOPQRSTUVWX"
    command(port, "CREATE SRC 64")
    upload(port, "SRC", data)
    command(port, "CREATE FRESH 8")
    for capacity, abort in ((2, False), (6, True), (6, False)):
        command(port, "CREATE BIN 24")
        command(port, f"CREATE LOG {capacity}")
        log = b"A1\nA2\n"[:capacity]
        for line, step in (("RUN PAUSE SRC BIN LOG", 1), ("CONT", 2)):
            prefix = data[:8*step].lower()
            interrupt_after(port, line, prefix, memory)
            check_parked(port, "PAUSE", prefix, log[:3*step])
        if abort:
            command(port, "ABORT", "Output incomplete\r\nDiagnostics incomplete\r\nAborted")
            check_bytes(port, "BIN", data[:16].lower(), True)
            check_bytes(port, "LOG", log, True)
        else:
            # Submit CONT on the emulated keyboard. Its entire reply
            # arrives on COM1 too. Compare the last screenful of both.
            transcript = ""
            for _ in range(3):
                transcript += "BUFFERS\r\n" + port.line(b"BUFFERS").decode()
            type_keys(port, "cont\r")
            reply = port.until(b"*").decode()
            loss = "Diagnostics incomplete\r\n" if capacity == 2 else ""
            require(reply == f"Running\r\n{loss}User CS 33  exit 0\r\n*", repr(reply))
            compare(port, directory / f"streams-{capacity}.png", transcript + "CONT\r\n" + reply)
            check_bytes(port, "BIN", data.lower())
            check_bytes(port, "LOG", log, capacity == 2)
        check_bytes(port, "SRC", data)
        check_bytes(port, "PAUSE", (directory / "pause.exe").read_bytes())
        command(port, "CONT", "No suspended process")
        for name in ("BIN", "LOG"):
            command(port, "DROP " + name)
    # A bad user stack blocks CONT, but preserves every pin until ABORT.
    command(port, "CREATE UNSAFE 4K")
    upload(port, "UNSAFE", executable(bytes.fromhex("31e4 ebfe")))
    command(port, "CREATE BIN 24")
    command(port, "CREATE LOG 9")
    command(port, "RUN UNSAFE SRC BIN LOG", "Running\r\nUnsafe context  suspended")
    command(port, "CONT", "CONT refused Unsafe context")
    check_parked(port, "UNSAFE", b"", b"")
    command(port, "ABORT", "Output incomplete\r\nDiagnostics incomplete\r\nAborted")
    command(port, "RUN COUNT SRC FRESH", "Running\r\nUser CS 33  exit 0")
    check_bytes(port, "FRESH", b"24")
    for name in ("UNSAFE", "SRC", "BIN", "LOG", "FRESH"):
        command(port, "DROP " + name)
    # Reuse the old names and slots. The new Process gets no grants.
    # Trying all three previous local numbers must have no effect.
    for name in ("SRC", "BIN", "LOG"):
        command(port, "CREATE " + name + " 8")
    command(port, "PUT SRC 0102")
    before = port.line(b"BUFFERS")
    command(port, "RUN PROBE", "Running\r\nUser CS 33  exit 0")
    require(port.line(b"BUFFERS") == before, "Retired handles reached replacement buffers")
    check_bytes(port, "SRC", b"\x01\x02")
    for name in ("SRC", "BIN", "LOG"):
        command(port, "DROP " + name)
    print("BREAK  stopped at 8 and 16 bytes, retained all four pins, resumed or aborted safely")


def check_copy(port):
    ok = "Running\r\nUser CS 33  exit 0"
    # Leave a live page between the first and second source pages.
    # A different pattern in each catches a repeated page or skipped byte.
    page = bytes(range(256))*16
    multi = page + page[::-1] + bytes(range(256)) + b"\x00\r\n\x1a\xff"
    for data in (b"", bytes(range(256)), multi):
        size = max(1, len(data))
        command(port, "CREATE HOLE 4K")
        command(port, "CREATE GAP 4K")
        command(port, "DROP HOLE")
        command(port, f"CREATE SRC {size}")
        upload(port, "SRC", data)
        command(port, f"CREATE DEST {size}")
        command(port, f"CREATE NEXT {size}")
        command(port, "CREATE LOG 32")
        command(port, "run copy src dest log", ok)
        # The second copy consumes the first result before any export.
        command(port, "run copy dest next", ok)
        for name in ("SRC", "DEST", "NEXT", "LOG"):
            check_bytes(port, name, b"" if name == "LOG" else data)
            command(port, "DROP " + name)
        command(port, "DROP GAP")
        print(f"COPY   {len(data)} bytes, two launches in RAM, all exports match")

    data = b"copy test\x00\xff\x1a"
    command(port, "CREATE SRC 24")
    upload(port, "SRC", data)
    for args, error, code in (("- DEST", b"copy needs input\r\n", 1),
                              ("SRC -", b"copy needs output\r\n", 1),
                              ("SRC DEST", b"copy output full\r\n", 2)):
        command(port, "CREATE DEST 11")
        command(port, "CREATE LOG 32")
        loss = "Output incomplete\r\n" if "DEST" in args else ""
        command(port, f"RUN COPY {args} LOG", f"Running\r\n{loss}User CS 33  exit {code}")
        check_bytes(port, "LOG", error)
        check_bytes(port, "SRC", data)
        if "DEST" in args:
            check_result(port, "DEST", data[:11] if code == 2 else b"", False)
        command(port, "DROP DEST")
        command(port, "DROP LOG")
    command(port, "DROP SRC")
    print("COPY   missing input/output and short destination left separate, useful logs")


def check_copy_break(port):
    # Only SRC begins with this marker at launch. Wait for a second
    # matching page before interrupting the ordinary, unmodified copy.
    data = b"COPY in flight\r\n" + b"".join(bytes([i])*4096 for i in range(16))
    memory = image_memory(port)
    command(port, f"CREATE SRC {len(data)}")
    upload(port, "SRC", data)
    for verb in ("ABORT", "CONT"):
        command(port, f"CREATE BIN {len(data)}")
        command(port, "CREATE LOG 32")
        interrupt_after(port, "RUN COPY SRC BIN LOG", data[:16], memory, copies=2)
        row = re.search(rb"^BIN +(\d+) +\d+  IN USE\r$", port.line(b"BUFFERS"), re.M)
        require(row and 0 < int(row[1]) < len(data), "Copy did not stop part way")
        count = int(row[1])
        command(port, "EXAM BIN 0", examination(0, data[:count]))
        if verb == "ABORT":
            command(port, verb, "Output incomplete\r\nDiagnostics incomplete\r\nAborted")
            check_result(port, "BIN", data[:count], False)
            check_bytes(port, "LOG", b"", True)
        else:
            command(port, verb, "Running\r\nUser CS 33  exit 0")
            check_bytes(port, "BIN", data)
            check_bytes(port, "LOG", b"")
        check_bytes(port, "SRC", data)
        print(f"COPY   BREAK at {count}/{len(data)}, {verb}, byte comparison passed")
        command(port, "DROP BIN")
        command(port, "DROP LOG")
    command(port, "DROP SRC")


def check_streams(port, directory):
    banner(port)
    install(port, directory, "PRODUCER")
    install(port, directory, "COUNT")
    check_input(port)
    check_producer(port, directory)
    install(port, directory, "PROBE")
    check_rights(port)
    install(port, directory, "COPY")
    check_copy(port)
    check_copy_break(port)
    install(port, directory, "PAUSE")
    check_lifetime(port, directory)
