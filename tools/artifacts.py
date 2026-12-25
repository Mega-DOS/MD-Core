"""tools/artifacts.py  |  Move files between a POSIX host and monitor RAM.

Only the host sees paths. Wait for the exact admission reply, then use
counted reads until the last acknowledgement. See docs/README.md and
../monitor/serial-protocol.md for framing, checksums and recovery.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from contextlib import contextmanager
import os
from pathlib import Path
import re
import shlex
import tempfile
import zlib

CHUNK = 4096
LIMIT = 2 * 1024 * 1024
ACK, NAK = b"\x06", b"\x15"
FS, GS, RS, US = b"\x1c", b"\x1d", b"\x1e", b"\x1f"


class Refused(Exception):
    """A local check or a monitor refusal left the prompt usable."""


class BadWire(Exception):
    """The transaction must end before anyone can submit another command."""


@contextmanager
def transaction():
    # File errors can return to the operator. A broken control or serial
    # socket cannot safely be treated like a missing input path.
    try:
        yield
    except OSError as error:
        raise RuntimeError("Lost COM1 during file transfer") from error


def check_cancel(port):
    # The Tk thread requests a stop. Only the transfer worker touches
    # QMP, at a boundary where the guest still expects data or an ACK.
    if port.cancel.is_set():
        port.execute("chardev-send-break", id="com1")
        port.recover()
        raise Refused("Transfer interrupted. Inspect BUFFERS")


def decimal(value):
    return str(value).encode("ascii")


def checksum(data):
    return b"%08X" % zlib.crc32(data)


def frame(payload):
    covered = decimal(len(payload)) + b"\x02" + payload
    return b"\x01" + covered + b"\x03" + checksum(covered) + b"\x04"


def packets(payload):
    # The last record can be short. An exact multiple needs no extra
    # record, and an empty file needs just the header and trailer.
    yield FS + decimal(len(payload)) + GS
    for offset in range(0, len(payload), CHUNK):
        yield RS + decimal(offset // CHUNK) + US + frame(payload[offset:offset+CHUNK])
    yield GS + checksum(payload) + FS


def begin(port, verb, name, frames):
    if not re.fullmatch(r"[A-Za-z][A-Za-z0-9_.-]{0,15}", name):
        raise Refused("Invalid buffer name")
    suffix = b" FRAMES\r\n" if frames else b"\r\n"
    port.write(verb + b" " + name.encode("ascii") + suffix)
    reply = port.until(b"\r\n")
    expected = (b"INCOMPLETE " if verb == b"DUMP" else b"READY ") + verb + suffix
    if reply != expected:
        # A refusal is one text line and a prompt. Never scan a mismatched
        # binary transaction for a star that could be part of a payload.
        if reply.startswith((b"READY ", b"INCOMPLETE ")):
            raise RuntimeError(f"Unexpected transfer reply {reply!r}")
        port.expect(b"*")
        raise Refused(reply[:-2].decode("ascii"))


@transaction()
def upload(port, name, payload, frames=None):
    if len(payload) > LIMIT:
        raise Refused("File exceeds the 2 MiB monitor pool")
    if frames is None:
        frames = len(payload) > CHUNK
    begin(port, b"LOAD", name, frames)
    for packet in packets(payload) if frames else (frame(payload),):
        check_cancel(port)
        port.write(packet)
        response = port.take(1)
        if response == NAK:
            port.recover()
            raise Refused("Upload rejected. Inspect BUFFERS for incomplete data")
        if response != ACK:
            raise RuntimeError("Lost upload acknowledgement. Stopping COM1")
    port.expect(b"*")


def match(port, expected):
    if port.take(len(expected)) != expected:
        raise BadWire("Unexpected framing, sequence or checksum")


def count(port, end):
    # A first count is untrusted. Bound both the memory needed to read
    # its digits and the amount of data it can ask us to consume.
    digits = bytearray()
    while True:
        byte = port.take(1)
        if byte == end and digits:
            break
        if not b"0" <= byte <= b"9" or len(digits) >= 10:
            raise BadWire("Malformed count")
        digits.extend(byte)
    if int(digits) > LIMIT:
        raise BadWire("Count exceeds monitor RAM")
    return bytes(digits)


def read_frame(port, expected=None):
    match(port, b"\x01")
    digits = count(port, b"\x02")
    size = int(digits)
    if expected is not None and size != expected:
        raise BadWire("Wrong record length")
    # Keep each serial read bounded even for a large single-frame export.
    data = bytearray()
    while len(data) < size:
        count_left = min(CHUNK, size - len(data))
        part = port.take(count_left)
        if len(part) != count_left:
            raise BadWire("Truncated payload")
        data.extend(part)
    match(port, b"\x03" + checksum(digits + b"\x02" + data) + b"\x04")
    return data


def read_frames(port):
    match(port, FS)
    total = int(count(port, GS))
    data = bytearray()
    for offset in range(0, total, CHUNK):
        check_cancel(port)
        port.write(ACK)
        match(port, RS + decimal(offset // CHUNK) + US)
        data.extend(read_frame(port, min(CHUNK, total - offset)))
    check_cancel(port)
    port.write(ACK)
    match(port, GS + checksum(data) + FS)
    return data


def export(port, name, path, diagnostic=False, frames=True):
    # Keep the designation attached to the bytes after the session ends.
    path = Path(path)
    if not path.name:
        raise Refused("Missing output filename")
    if diagnostic and not path.name.lower().endswith(".incomplete"):
        path = path.with_name(path.name + ".incomplete")
    if os.path.lexists(path):
        raise Refused(f"Destination already exists: {path}")

    # Write to a private sibling first. An interrupted transfer must not
    # expose a plausible output at the requested path. Linking at the end
    # also refuses a file another process created after our first check.
    with tempfile.TemporaryDirectory(dir=path.parent) as folder:
        staged = Path(folder) / "data"
        with transaction():
            begin(port, b"DUMP" if diagnostic else b"SAVE", name, frames)
            try:
                data = read_frames(port) if frames else read_frame(port)
                check_cancel(port)
                if staged.write_bytes(data) != len(data):
                    raise OSError("Short host file write")
            except (BadWire, OSError) as error:
                # The sender is waiting for this record's acknowledgement.
                # A NAK closes the editors until we replace the entire link.
                port.write(NAK)
                port.recover()
                raise Refused(f"Export rejected. {error}") from error
            port.write(ACK)
            port.expect(b"*")
        os.link(staged, path)
    return path, len(data)


def file_command(port, line):
    """Return a host summary, or None for an ordinary monitor command."""
    words = line.split()
    if not words:
        return None
    op = words[0].lower()
    if op in ("save", "dump") or (op == "load" and len(words) > 2):
        return f"Use :{op} NAME PATH for a binary transfer"
    if op not in (":load", ":save", ":dump"):
        return None
    try:
        try:
            _, name, filename = shlex.split(line)
        except ValueError:
            raise Refused(f"Use {op} NAME PATH") from None
        if not filename:
            raise Refused("Missing path")
        try:
            path = Path(filename).expanduser()
        except RuntimeError as error:
            raise Refused(str(error)) from error
        if op == ":load":
            if path.name.lower().endswith(".incomplete"):
                raise Refused("Diagnostic dumps are incomplete")
            if not path.is_file():
                raise Refused("Choose a regular input file")
            with path.open("rb") as source:
                data = source.read(LIMIT + 1)
            upload(port, name, data)
            return f"Loaded {len(data)} bytes into {name}"
        path, size = export(port, name, path, diagnostic=op == ":dump")
        label = "Dumped INCOMPLETE" if op == ":dump" else "Saved"
        return f"{label} {size} bytes to {path}"
    except (Refused, OSError) as error:
        return f"File transfer failed. {error}"
