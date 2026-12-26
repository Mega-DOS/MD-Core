"""tools/check_program_image.py | Check bounded program-image refusal at RUN.

The public seam is a completed uploaded monitor buffer named by the RUN command.
QMP independently observes user privileges, mappings and the launch record.
See ../monitor/docs/program.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from artifacts import upload


def check_program_image(port):
    """Upload a malformed PE image and require a loader refusal."""
    port.line(b"CREATE BADIMAGE 4K")
    upload(port, "BADIMAGE", b"not a PE image")
    result = port.line(b"RUN BADIMAGE").decode("ascii")
    if not result.startswith("RUN refused "):
        raise RuntimeError(f"Malformed image was not refused by the loader: {result!r}")
    print(result.rstrip())
    from program import EXIT, executable
    from check_guest import require
    for offset, value in ((0x84, 0), (0x98+80, 1), (0x98+108, 1),
                          (0x98+16, len(EXIT)), (0x188+39, 0xe0)):
        # Wrong CPU, unaligned stack, import directories, padding entry,
        # or writable code. A completed upload alone gives no authority.
        broken = bytearray(executable(EXIT))
        broken[offset] = value
        port.line(b"DROP BADIMAGE")
        port.line(b"CREATE BADIMAGE 4K")
        upload(port, "BADIMAGE", bytes(broken))
        require(port.line(b"RUN BADIMAGE").startswith(b"RUN refused "), "Malformed PE accepted")

    # A well-formed image for another CPU must fail before the monitor
    # acquires a pin or starts either destination.
    foreign = bytearray(executable(EXIT))
    foreign[0x84:0x86] = b"\x64\xaa"
    port.line(b"DROP BADIMAGE")
    port.line(b"CREATE BADIMAGE 4K")
    upload(port, "BADIMAGE", bytes(foreign))
    for name in (b"OUTCPU", b"LOGCPU"):
        require(port.line(b"CREATE " + name + b" 8") == b"OK\r\n*", "Create target")
    before = port.line(b"BUFFERS")
    require(port.line(b"RUN BADIMAGE - OUTCPU LOGCPU") == b"RUN refused Unsupported PE machine\r\n*",
            "Wrong machine reached RUN")
    require(port.line(b"BUFFERS") == before, "Wrong machine changed reservations")
    for name in (b"OUTCPU", b"LOGCPU"):
        require(port.line(b"DROP " + name) == b"OK\r\n*", "Destination remained pinned")
    print("Arm machine rejected with both destinations intact")

    # Keep the file extents consistent while extending the in-memory
    # header into the first page of executable code (RVA 0x1000).
    from struct import pack_into
    overlapping = bytearray(executable(EXIT))
    overlapping[512:512] = bytes(4096)
    for offset in (0x98 + 60, 0x188 + 20):
        pack_into("<I", overlapping, offset, 4608)
    port.line(b"DROP BADIMAGE")
    port.line(b"CREATE BADIMAGE 8K")
    upload(port, "BADIMAGE", bytes(overlapping))
    require(port.line(b"RUN BADIMAGE").startswith(b"RUN refused "), "Headers overlap code")


def check_exit(port):
    from program import EXIT, executable
    from check_guest import require
    port.line(b"CREATE DONE 4K")
    require(port.line(b"RUN DONE").startswith(b"RUN refused "), "Ran empty slot")
    upload(port, "DONE", executable(EXIT))
    for _ in range(2):
        result = port.line(b"RUN DONE")
        require(result == b"Running\r\nUser CS 33  exit 42\r\n*", f"Bad user exit: {result!r}")

    # MOVABS RAX,2^40 / INT 80h. Losing the high word would promote a
    # failed artifact to COMPLETE. The independent log still succeeds.
    for name in (b"WIDE 4K", b"WO 8", b"WE 8"):
        require(port.line(b"CREATE " + name) == b"OK\r\n*", f"Create {name!r}")
    code = b"\x48\xb8" + (1 << 40).to_bytes(8, "little") + b"\xcd\x80"
    upload(port, "WIDE", executable(code))
    result = port.line(b"RUN WIDE - WO WE")
    require(result == b"Running\r\nOutput incomplete\r\nUser CS 33  exit 1099511627776\r\n*",
            f"Bad wide exit: {result!r}")
    inventory = port.line(b"BUFFERS").decode()
    for name, state in (("WO", "INCOMPLETE"), ("WE", "COMPLETE")):
        require(f"{name:16}{0:10}{8:10}  {state}\r\n" in inventory, f"Bad {name} completion")
    for name in (b"WIDE", b"WO", b"WE"):
        require(port.line(b"DROP " + name) == b"OK\r\n*", f"Drop {name!r}")
    print("Exit 2^40 kept the output incomplete and the log complete")


def check_output(port):
    from artifacts import export
    from check_guest import require
    from program import executable, hello
    from tempfile import TemporaryDirectory
    from pathlib import Path

    for name in ("HELLO", "DEST"):
        require(port.line(f"CREATE {name} 4K".encode()) == b"OK\r\n*", "Create " + name)
    upload(port, "HELLO", executable(hello()))
    before = port.line(b"BUFFERS")
    for args in (b"BADIMAGE - DEST", b"HELLO - HELLO", b"HELLO - MISSING"):
        require(port.line(b"RUN " + args).startswith(b"RUN refused "), f"Accepted {args!r}")
        require(port.line(b"BUFFERS") == before, "Refusal changed reservations")
    reply = port.line(b"RUN HELLO - DEST")
    require(reply == b"Running\r\nUser CS 33  exit 0\r\n*", f"Output launch: {reply!r}")
    require(b"|Hello, Mega-DOS!|" in port.line(b"EXAM DEST 0"), "Bad output preview")
    require(port.line(b"RUN HELLO - DEST").startswith(b"RUN refused "), "Overwrote output")
    require(port.line(b"RUN HELLO").endswith(b"exit 1\r\n*"), "Stale output grant")
    with TemporaryDirectory() as folder:
        path, size = export(port, "DEST", Path(folder) / "hello")
        require(size == 16 and path.read_bytes() == b"Hello, Mega-DOS!", "Bad SAVE")
    # Send the role number instead of the granted handle, then report
    # success anyway. No byte may escape and the result cannot be saved.
    port.line(b"CREATE WRONG 4K")
    port.line(b"CREATE DENIED 4K")
    upload(port, "WRONG", executable(bytes.fromhex(
        "b902000000 b801000000 ba41000000 cd81 31c0 cd80")))
    result = port.line(b"RUN WRONG - DENIED")
    require(b"Output incomplete" in result and b"exit 0" in result, f"Bad handle: {result!r}")
    require(b"Outside buffer length" in port.line(b"EXAM DENIED 0"), "Unauthorized byte")
    print("Output HELLO wrote exactly 16 bytes through its grant")


def check_diagnostics(port, directory):
    """Use the same uploaded producer for complete, short and absent streams."""
    from artifacts import export
    from check_buffers import examination
    from check_guest import require
    from check_screen import compare
    from program import executable, mix
    from pathlib import Path
    from tempfile import TemporaryDirectory

    def command(line, expected="OK"):
        reply = port.line(line.encode()).decode()
        require(reply == expected + "\r\n*", f"{line} returned {reply!r}")
        return line + "\r\n" + reply

    def check_file(name, expected, incomplete=False):
        with TemporaryDirectory() as tmp:
            path, size = export(port, name, Path(tmp) / name, diagnostic=incomplete)
            require(size == len(expected) and path.read_bytes() == expected,
                    f"Wrong bytes in {name}")

    # A single grant can now be the log. HELLO requires role 2, so it
    # must never send the greeting to the first handle indiscriminately.
    command("CREATE LOG 32")
    command("RUN HELLO - - LOG", "Running\r\nUser CS 33  exit 1")
    check_file("LOG", b"")
    command("DROP LOG")
    command("CREATE MIX 4K")
    upload(port, "MIX", executable(mix()))
    command("CREATE BIN 3")
    command("CREATE LOG 5")
    before = port.line(b"BUFFERS")
    for args in ("BIN BIN", "BIN MISSING", "BIN MIX", "MIX LOG"):
        reply = port.line(f"RUN MIX - {args}".encode())
        require(reply.startswith(b"RUN refused "), f"Bad pair {args}: {reply!r}")
        require(port.line(b"BUFFERS") == before, "Refusal consumed a reservation")

    binary, log = b"\x00\x80\xff", b"Run\r\n"
    # The last refusal left this inventory on screen. Check the new
    # lengths and compare the pixels, including the entire RUN reply.
    transcript = "*BUFFERS\r\n" + before.decode()
    transcript += command("RUN MIX - BIN LOG", "Running\r\nUser CS 33  exit 0")
    after = port.line(b"BUFFERS").decode()
    for name, size in (("BIN", 3), ("LOG", 5)):
        require(f"{name:16}{size:10}{size:10}  COMPLETE\r\n" in after, f"Wrong {name} size")
    transcript += "BUFFERS\r\n" + after
    transcript += command("EXAM BIN 0", examination(0, binary))
    transcript += command("EXAM LOG 0", examination(0, log))
    compare(port, directory / "diagnostics.png", transcript)
    check_file("BIN", binary)
    check_file("LOG", log)

    # The producer attempts every write. A full destination must not
    # swallow the explanation, nor can a short log spill into the file.
    for capacity, log_capacity in ((3, 1), (1, 5)):
        command("DROP BIN")
        command("DROP LOG")
        command(f"CREATE BIN {capacity}")
        command(f"CREATE LOG {log_capacity}")
        loss = "Diagnostics incomplete\r\n" if log_capacity < len(log) else ""
        command("RUN MIX - BIN LOG", "Running\r\nOutput incomplete\r\n" +
                loss + "User CS 33  exit 1")
        command("SAVE BIN", "Incomplete output. Use DUMP")
        check_file("BIN", binary[:capacity], True)
        check_file("LOG", log[:log_capacity], bool(loss))

    command("DROP BIN")
    command("DROP LOG")
    command("CREATE BIN 3")
    command("RUN MIX - BIN", "Running\r\nOutput incomplete\r\nUser CS 33  exit 1")
    check_file("BIN", b"", True)
    command("DROP BIN")
    command("CREATE BIN 3")
    command("RUN MIX DONE BIN", "Running\r\nOutput incomplete\r\nUser CS 33  exit 1")
    check_file("BIN", b"", True)
    command("DROP BIN")
    command("CREATE BIN 3")
    command("CREATE LOG 5")
    command("RUN MIX DONE BIN LOG", "Running\r\nUser CS 33  exit 0")
    check_file("BIN", binary)
    check_file("LOG", log)
    command("DROP BIN")
    command("DROP LOG")
    command("DROP MIX")

    # A producer may ignore a short write. Load the diagnostics handle
    # from MDLP+68, attempt 'A' and 'B', then XOR EAX,EAX before exit.
    command("CREATE IGNORE 4K")
    upload(port, "IGNORE", executable(bytes.fromhex(
        "8b4944 b801000000 ba41000000 cd81 b801000000 ba42000000 cd81 31c0 cd80")))
    command("CREATE BIN 3")
    command("CREATE LOG 1")
    command("RUN IGNORE - BIN LOG", "Running\r\nDiagnostics incomplete\r\nUser CS 33  exit 0")
    check_file("LOG", b"A", True)
    check_file("BIN", b"")
    for name in ("BIN", "LOG", "IGNORE"):
        command("DROP " + name)
    print("Streams separate binary output and diagnostics, exact fits and both short writes")


def check_control(port):
    import re
    import time
    from program import SPIN, executable
    from check_guest import physical, require

    def interrupt(line, roles=()):
        port.write(line + b"\r\n")
        port.expect(b"Running\r\n")
        # Let several timer slices pass before sampling the selectors.
        time.sleep(0.06)
        # QMP samples the actual processor. Verify real user execution
        # before sending BREAK and inspect the read-only A5 launch page.
        deadline = time.monotonic() + 2
        while True:
            registers = port.hmp("info registers")
            if "CPL=3" in registers:
                break
            require(time.monotonic() < deadline, "Never observed a live ring 3 spin")
        for segment in ("DS", "ES", "FS", "GS"):
            require(f"{segment} =002b " in registers, f"Lost {segment} across {line!r}")
        root = int(re.search(r"CR3=([0-9a-f]+)", registers)[1], 16)
        for index in (0, 1, 0):
            slot, = physical(port, root + 8*index)
            require(slot & 7 == 7, "User branch not accessible")
            root = slot & ~4095
        entries = physical(port, root, count=512)
        require([i for i, v in enumerate(entries) if v] == [1, 3, 5], "Stray user page")
        require([v & ((1 << 63) | 7) for v in (entries[1], entries[3], entries[5])]
                == [5, (1 << 63) | 5, (1 << 63) | 7], "User permissions")
        length = 48 + 16 * len(roles)
        require(int(re.search(r"RDX=([0-9a-f]+)", registers)[1], 16) == length, "Bad MDLP length")
        expected = [0x00300001504c444d, length, 12288, 12288, len(roles), 0]
        for role in roles:
            handle = {1: 10, 2: 11, 3: 12}[role]
            rights, view = (1, 0x00010100) if role == 1 else (2, 0x00080100)
            # Two little-endian pairs of u32 values: role/handle and rights/view.
            expected += [(handle << 32) | role, (view << 32) | rights]
        # Also inspect the unused slots. A new run must not inherit
        # the previous writer's handle in the readable page padding.
        expected.extend([0] * (12 - len(expected)))
        launch = physical(port, entries[3] & 0xffffffffff000, count=len(expected))
        require(launch == expected, f"Bad launch page: {launch!r}")
        port.write(b"\x00")  # ordinary data cannot request a stop
        time.sleep(0.025)
        require(port.send_break() == b"BREAK  suspended\r\n*", "BREAK did not suspend")
        saved = port.line(b"REGS")
        match = re.search(rb"User CS 33  RIP 400010(?:0D|10)  RSP 40006000  RAX ([0-9A-F]+)", saved)
        require(match, f"Missing stopped context: {saved!r}")
        return int(match[1], 16)

    require(port.line(b"CREATE LOOP 4K") == b"OK\r\n*", "Create program")
    # MOV ECX,2Bh then load DS, ES, FS and GS once, before INC/JMP.
    # None of the four selectors is in the five-word IRETQ frame.
    setup = bytes.fromhex("b92b000000 8ed9 8ec1 8ee1 8ee9")
    upload(port, "LOOP", executable(setup + SPIN))
    saved = port.line(b"BUFFERS")
    first = interrupt(b"RUN LOOP")
    require(b"IN USE" in port.line(b"BUFFERS"), "Lost image pin")
    require(port.line(b"DROP LOOP") == b"Buffer in use\r\n*", "Dropped live program")
    saved_frame = port.line(b"REGS")
    require(port.line(b"RUN DONE") == b"RUN refused Process suspended\r\n*",
            "Started a second image over the suspended Process")
    require(port.line(b"REGS") == saved_frame, "Refusal changed the saved Process")
    require(b"IN USE" in port.line(b"BUFFERS"), "Refusal released the image pin")
    require(port.line(b"TEST USER") == b"Launch refused\r\n*", "Reused live slot")
    second = interrupt(b"CONT")
    require(second > first > 0, "CONT failed to advance from the saved counter")
    require(port.line(b"ABORT") == b"Aborted\r\n*", "ABORT")
    for verb in (b"CONT", b"ABORT"):
        require(port.line(verb) == b"No suspended process\r\n*", "Stale process")
    require(port.line(b"BUFFERS") == saved, "Process lifetime changed inventory")
    require(port.line(b"RUN DONE").endswith(b"exit 42\r\n*"), "Relaunch failed")
    require(port.line(b"CREATE PARKED 4K") == b"OK\r\n*", "Create parked destination")
    interrupt(b"RUN LOOP - PARKED", roles=(2,))
    require(port.line(b"DROP PARKED") == b"Buffer in use\r\n*", "Dropped live output")
    require(port.line(b"ABORT") == b"Output incomplete\r\nAborted\r\n*", "Abort output")
    require(port.line(b"DROP PARKED") == b"OK\r\n*", "Output still pinned")
    require(port.line(b"CREATE PAIR 4K") == b"OK\r\n*", "Create output")
    require(port.line(b"CREATE NOTES 4K") == b"OK\r\n*", "Create diagnostics")
    interrupt(b"RUN LOOP - PAIR NOTES", roles=(2, 3))
    require(port.line(b"ABORT") == b"Output incomplete\r\nDiagnostics incomplete\r\nAborted\r\n*",
            "Abort two writers")
    for name in (b"PAIR", b"NOTES"):
        require(port.line(b"DROP " + name) == b"OK\r\n*", "Writer still pinned")
        require(port.line(b"CREATE " + name + b" 4K") == b"OK\r\n*", "Cannot replace writer")
    interrupt(b"RUN LOOP DONE PAIR NOTES", roles=(1, 2, 3))
    require(port.line(b"DROP DONE") == b"Buffer in use\r\n*", "Dropped live input")
    require(port.line(b"DROP NOTES") == b"Buffer in use\r\n*", "Dropped live diagnostics")
    require(port.line(b"ABORT") == b"Output incomplete\r\nDiagnostics incomplete\r\nAborted\r\n*",
            "Abort three streams")
    for name in (b"PAIR", b"NOTES"):
        require(port.line(b"DROP " + name) == b"OK\r\n*", "Writer still pinned")
    require(port.line(b"CREATE SOLO 4K") == b"OK\r\n*", "Create solo log")
    interrupt(b"RUN LOOP - - SOLO", roles=(3,))
    require(port.line(b"ABORT") == b"Diagnostics incomplete\r\nAborted\r\n*", "Abort log alone")
    require(port.line(b"DROP SOLO") == b"OK\r\n*", "Log still pinned")
    interrupt(b"RUN LOOP DONE", roles=(1,))
    require(port.line(b"ABORT") == b"Aborted\r\n*", "Abort input alone")
    print(f"RUN    observed ring 3, BREAK / CONT counter {first} -> {second}, ABORT and relaunch")


def check_unsafe(port):
    from check_guest import require
    from program import executable
    port.line(b"CREATE UNSAFE 4K")
    # Clear ESP, then loop without touching the stack. A saved stack
    # pointer outside the private allocation must prevent CONT.
    upload(port, "UNSAFE", executable(bytes.fromhex("31e4 ebfe")))
    port.write(b"RUN UNSAFE\r\n")
    port.expect(b"Running\r\n")
    require(port.until(b"*") == b"Unsafe context  suspended\r\n*", "No unsafe stop")
    saved = port.line(b"REGS")
    require(b"User CS 33  RIP " in saved and b"  RSP 0  RAX " in saved,
            f"Missing unsafe stack: {saved!r}")
    reply = port.line(b"CONT")
    require(reply == b"CONT refused Unsafe context\r\n*", f"Unsafe CONT: {reply!r}")
    require(port.line(b"REGS") == saved, "Refused CONT changed unsafe registers")
    require(port.line(b"ABORT") == b"Aborted\r\n*", "Cannot clean up unsafe stop")
    print("Unsafe stack remained inspectable across refused CONT until ABORT")
