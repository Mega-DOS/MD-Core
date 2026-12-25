"""tools/check_artifacts.py  |  Round-trip files through a booted Q35.

Exercise the operator's file commands and the raw protocol on the same
guest. Inspect files, buffer states and pixels. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from hashlib import sha256
from pathlib import Path
import shlex
from tempfile import TemporaryDirectory
from unittest.mock import patch

from artifacts import ACK, NAK, CHUNK, Refused, begin, export, packets, upload
from check_buffers import examination, inventory
from check_guest import banner, require
from check_screen import compare
from keyboard import type_keys


def check_artifacts(port, directory):
    transcript = banner(port)

    def screen(command, result):
        nonlocal transcript
        transcript += command + "\r\n" + result + "\r\n*"

    def command(line, expected="OK"):
        reply = port.line(line.encode()).decode()
        require(reply == expected + "\r\n*", f"{line} returned {reply!r}")
        screen(line, expected)

    def file(verb, name, path, expected):
        line = f":{verb} {name} {shlex.quote(str(path))}"
        reply = port.operator(line).decode()
        require(reply.startswith(expected), f"{verb} returned {reply!r}")
        return reply

    def reject(name, accepted, bad):
        begin(port, b"LOAD", name, True)
        for packet in accepted:
            port.write(packet)
            port.expect(ACK)
        if bad is None:
            port.execute("chardev-send-break", id="com1")
        else:
            port.write(bad)
        port.expect(NAK)
        port.write(b"\x05\r\nDROP BOOT\r\n")
        port.recover()
        screen(f"LOAD {name} FRAMES", "INCOMPLETE")

    # Keep the output private to this test. All commands use the same
    # interface as the terminal, including paths containing spaces.
    with TemporaryDirectory() as tmp:
        folder = Path(tmp)
        compiled = directory / "monitor.efi"
        image = compiled.read_bytes()
        require(CHUNK < len(image) <= 131072, "Unexpected size for the boot file fixture")
        command("CREATE BOOT 128K")
        file("load", "boot", compiled, f"Loaded {len(image)} bytes")
        screen("LOAD BOOT FRAMES", "COMPLETE")
        target = folder / "boot copy.efi"
        file("save", "boot", target, f"Saved {len(image)} bytes")
        screen("SAVE BOOT FRAMES", "SAVED")
        require(target.read_bytes() == image, "Boot file changed during transfer")
        print(f"BOOT   {len(image)} bytes, {(len(image)+CHUNK-1)//CHUNK} records both ways,"
              f" SHA-256 {sha256(image).hexdigest()}")
        file("save", "boot", target, "File transfer failed. Destination already exists")
        require(target.read_bytes() == image, "Overwrote an existing file")

        command("CREATE ALL 1K")
        data = bytes(range(256)) + b"\r\n*DROP BOOT\r\n\x1c\x1d\x1e\x1f"
        upload(port, "ALL", data)
        screen("LOAD ALL", "COMPLETE")
        path, size = export(port, "ALL", folder / "bytes", frames=False)
        screen("SAVE ALL", "SAVED")
        require(size == len(data) and path.read_bytes() == data, "Single frame mismatch")
        command("DUMP ALL", "DUMP requires incomplete output")
        command("CREATE ZERO 1")
        command("SAVE ZERO", "Buffer is empty")
        command("DUMP ZERO", "Buffer is empty")
        upload(port, "ZERO", b"", frames=True)
        screen("LOAD ZERO FRAMES", "COMPLETE")
        path, size = export(port, "ZERO", folder / "zero")
        screen("SAVE ZERO FRAMES", "SAVED")
        require(size == 0 and path.read_bytes() == b"", "Empty file gained bytes")
        compare(port, directory / "round-trip.png", transcript)

        # Stop between records after the peer has acknowledged real bytes.
        # Neither the header nor an earlier ACK is a completion certificate.
        group = bytes(range(256)) * 16 + b"B"*CHUNK + b"end"
        header, first, second, last, trailer = packets(group)
        command("CREATE CUT 12K")
        reject("CUT", [header, first], None)
        refused = folder / "partial"
        file("save", "cut", refused, "File transfer failed. Incomplete output")
        screen("SAVE CUT FRAMES", "Incomplete output. Use DUMP")
        require(not refused.exists(), "SAVE published an incomplete result")
        file("dump", "cut", refused, "Dumped INCOMPLETE 4096 bytes")
        screen("DUMP CUT FRAMES", "DUMPED INCOMPLETE")
        diagnostic = folder / "partial.incomplete"
        require(diagnostic.read_bytes() == group[:CHUNK] and not refused.exists(),
                "Lost the diagnostic label or exported unused capacity")
        file("load", "cut", diagnostic, "File transfer failed. Diagnostic dumps are incomplete")
        command("SAVE CUT", "Incomplete output. Use DUMP")
        print("CUT    BREAK after 4096 bytes, SAVE refused, DUMP preserved .incomplete")

        command("CREATE SMALL 8")
        file("load", "small", compiled, "File transfer failed. Upload rejected")
        screen("LOAD SMALL FRAMES", "INCOMPLETE")
        command("CREATE ORDER 12K")
        reject("ORDER", [header], second)
        command("CREATE SWAP 12K")
        # Preserve the sequence labels and both valid per-frame checksums
        # while swapping the first two data blocks. Only the file CRC fails.
        reject("SWAP", [header, first[:3] + second[3:], second[:3] + first[3:], last], trailer)
        print("LOAD   rejected excess total, wrong index and reordered valid frames")

        # Damage one byte after the UART delivered it to the host. The
        # client must reject the file and recover without harming BOOT.
        original = port.take

        def damaged(count):
            chunk = original(count)
            return bytes([chunk[0] ^ 1]) + chunk[1:] if count == CHUNK else chunk

        broken = folder / "corrupt"
        with patch.object(port, "take", damaged):
            try:
                export(port, "BOOT", broken)
            except Refused as error:
                require("checksum" in str(error), str(error))
            else:
                raise RuntimeError("Accepted corrupt download")
        screen("SAVE BOOT FRAMES", "EXPORT FAILED")
        require(not broken.exists(), "Published corrupt file")
        begin(port, b"SAVE", "BOOT", True)
        port.expect(next(packets(image)))
        port.write(ACK)
        require(port.take(1) == b"\x1e", "Expected first record")
        port.execute("chardev-send-break", id="com1")
        # A binary tail can itself contain NAK. Wait for quarantine on
        # the private control channel and discard the old receive queue.
        port.recover()
        screen("SAVE BOOT FRAMES", "EXPORT FAILED")
        retry, size = export(port, "BOOT", folder / "retry")
        screen("SAVE BOOT FRAMES", "SAVED")
        require(size == len(image) and retry.read_bytes() == image, "Source lost on export failure")
        print("SAVE   bad download discarded, BREAK recovered, original file exported again")

    type_keys(port, "save boot\r")
    require(port.until(b"*") == b"SAVE requires binary COM1\r\n*", "Local binary export")
    screen("SAVE BOOT", "SAVE requires binary COM1")
    rows = [("BOOT", len(image), 131072, "COMPLETE"), ("ALL", len(data), 1024, "COMPLETE"),
            ("ZERO", 0, 1, "COMPLETE"), ("CUT", CHUNK, 12288, "INCOMPLETE"),
            ("SMALL", 0, 8, "INCOMPLETE"), ("ORDER", 0, 12288, "INCOMPLETE"),
            ("SWAP", len(group), 12288, "INCOMPLETE")]
    listing = inventory(2097152 - 44 * 4096, *rows)
    command("BUFFERS", listing[:-3])
    print(listing[:-1], end="")
    compare(port, directory / "artifacts.png", transcript)

    # Only an explicit EXAM renders artifact data. Read across a logical
    # page, start on a literal star, and stop at the interrupted prefix.
    command("EXAM BOOT FF9", examination(0xff9, image[0xff9:]))
    command("EXAM CUT 1000", "Outside buffer length")
    command("EXAM CUT FF0", examination(0xff0, group[0xff0:CHUNK]))
    command("EXAM ALL 2A", examination(0x2a, data[0x2a:]))
    command("EXAM BOOT 40", examination(0x40, image[0x40:]))
    compare(port, directory / "exam.png", transcript)
