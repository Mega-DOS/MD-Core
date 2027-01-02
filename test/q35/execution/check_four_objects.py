"""test/q35/execution/check_four_objects.py | Collect four objects inside Q35.

Drive a single COM1 session. No tool input is assembled or framed as an
object by the observer. See monitor/docs/operator.md.
Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from contextlib import contextmanager
from hashlib import sha256
import re
from unittest.mock import patch

from test.guest.probes.four_objects import LIMIT, SOURCES
from test.q35.execution.check_compiler import ERROR, OK, get, put
from test.q35.execution.check_objects import refused
from test.q35.execution.check_streams import command
from test.q35.execution.check_toolchain import Boot, incomplete, inventory
from test.q35.execution.compiler_output import proof_reply
from test.q35.execution.four_object_output import check_member, check_wire, image_bytes
from test.q35.execution.object_output import check_collection
from test.q35.execution.toolchain import balanced, drop, identity
from test.q35.startup.check_guest import require


def assemble(boot, key):
    port = boot.port
    put(port, key+".S", SOURCES[key])
    capacity = "128K" if key in "FO" else "4K"
    command(port, f"create {key} {capacity}")
    command(port, f"create {key}LOG 512")
    boot.run(f"run AS {key}.S {key} {key}LOG")
    drop(port, key+".S")


def member(boot, key):
    port, folder = boot.port, boot.folder
    data = get(port, key, folder/(key+".obj"))
    check_member(key, data)
    boot.record["members"][key] = identity(data)
    require(get(port, key+"LOG", folder/(key+".log")) == b"assembled\r\n", "AS diagnostic")
    drop(port, key+"LOG")
    return data


def collect(port, name, order, size):
    command(port, f"create {name} {size}")
    command(port, f"objects {name} " + " ".join(order))


def inspect(boot, objects, label, order, name, image, log, error=None):
    port, folder = boot.port, boot.folder
    for key in order:
        if key not in objects:
            objects[key] = member(boot, key)
    stream = get(port, name, folder/(label+".mdl"))
    check_collection(stream, [objects[k] for k in order])
    diagnostic = get(port, log, folder/(label+".log"))
    require(diagnostic == (error or b"linked")+b"\r\n", f"{label} LD returned {diagnostic!r}")
    path = folder/(label+".exe")
    row = boot.record["builds"][label] = dict(order=order, collection=identity(stream),
                                              diagnostic=diagnostic.decode())
    if error:
        prefix = incomplete(port, image, path, "LD")
        expected = image_bytes(order)[:-1] if error == b"output full" else b""
        require(prefix == expected, f"{label} unexpected incomplete result")
        row["incomplete"] = identity(prefix)
    else:
        actual = get(port, image, path)
        require(actual == image_bytes(order), f"{label} wrong image or call targets")
        row.update(image=identity(actual), result=43 if order == "AHDE" else 42)


def first_links(boot):
    # Keep all four logs until both exits. The second LD uses all 16 names.
    port = boot.port
    for key in "AHDG":
        assemble(boot, key)
    links = (("AHDG", "PACK", "GOOD", "LDLOG"), ("GDHA", "REV", "BACK", "REVLOG"))
    for order, name, image, log in links:
        collect(port, name, order, 1018)
        command(port, f"create {image} 2560")
        command(port, f"create {log} 512")
        boot.run(f"run LD {name} {image} {log}")
        boot.run(f"run {image}", proof_reply(42))
    objects = {}
    for order, name, image, log in links:
        inspect(boot, objects, image, order, name, image, log)
        drop(port, name, log)
    require((boot.folder/"GOOD.exe").read_bytes() == (boot.folder/"BACK.exe").read_bytes(),
            "Order changed the executable")
    drop(port, "BACK")
    return objects


def trial(boot, objects, label, order, error=None):
    port = boot.port
    collect(port, "PACK", order, LIMIT if order == "FHDG" else 1018)
    size = 132608 if order == "FHDG" else 2560
    command(port, f"create OUT {size - int(error == b'output full')}")
    command(port, "create LOG 512")
    boot.run("run LD PACK OUT LOG", ERROR if error else OK)
    if not error:
        boot.run("run OUT", proof_reply(43 if order == "AHDE" else 42))
    inspect(boot, objects, label, order, "PACK", "OUT", "LOG", error)
    drop(port, "PACK", "LOG")
    if error:
        # Even a nearly complete PE is unusable. Check both completeness
        # and the old executable before releasing the failed destination.
        boot.run("run GOOD", proof_reply(42))
        command(port, "create PACK 4K")
        refused(boot, "objects PACK A H D OUT",
                "OBJECTS refused input 4 Expected complete nonempty buffer")
        drop(port, "PACK")
    drop(port, "OUT")


def collection_limits(boot):
    port = boot.port
    command(port, "create PACK 1017")
    for line, reason in (
            ("objects PACK", "Unknown command or arguments. Try help"),
            ("objects PACK A", "Unknown command or arguments. Try help"),
            ("objects PACK A H D G EXTRA", "Too many arguments"),
            ("run GOOD - - - EXTRA", "Too many arguments"),
            ("objects NONE A H D G", "OBJECTS refused No such destination"),
            ("objects PACK A H D NONE", "OBJECTS refused input 4 No such buffer"),
            ("objects PACK A H D A", "OBJECTS refused input 4 Repeated input"),
            ("objects PACK A H D PACK", "OBJECTS refused input 4 Aliases destination"),
            ("objects GOOD A H D G", "OBJECTS refused Buffer is not empty"),
            ("objects PACK A H D G", "OBJECTS refused Exceeds buffer capacity")):
        refused(boot, line, reason)
    drop(port, "PACK")
    command(port, "create PACK 1018")
    free = int(re.search(rb"Buffer RAM (\d+) /", port.line(b"buffers"))[1])
    command(port, f"create FILL {free}")
    require(b"Buffer RAM 0 /" in inventory(port, boot.record), "Pool still has room")
    refused(boot, "create EXTRA 1", "Not enough buffer RAM")
    command(port, "objects PACK A H D G")
    require(get(port, "PACK", boot.folder/"pressure.mdl") == (boot.folder/"GOOD.mdl").read_bytes(),
            "Collection needs spare pages")
    drop(port, "PACK", "FILL")


def exercise(boot, tools):
    port = boot.port
    for name in ("AS", "LD"):
        put(port, name, tools[name])
    objects = first_links(boot)
    kept = port.line(b"buffers")
    collection_limits(boot)
    for key in "EMLFO":
        assemble(boot, key)
        if key == "E":
            trial(boot, objects, "edit", "AHDE")
            trial(boot, objects, "duplicate", "AHGE", b"duplicate definition input 4 and input 3 glyph")
        elif key == "M":
            trial(boot, objects, "missing", "AHDM", b"unresolved symbol input 3 OBJECT .text+5 glyph")
        elif key == "L":
            trial(boot, objects, "legacy", "AHDL", b"program ABI input 4")
        elif key == "F":
            trial(boot, objects, "exact", "FHDG")
        elif key == "O":
            command(port, "create PACK 128K")
            refused(boot, "objects PACK O H D G",
                    "OBJECTS refused Exceeds buffer capacity")
            objects[key] = member(boot, key)
            require(24 + sum(len(objects[k]) for k in "OHDG") == LIMIT + 1, "Wrong overflow")
            drop(port, "PACK")
        require(get(port, key, boot.folder/(key+".retained")) == objects[key],
                f"Lost trial input {key}")
        drop(port, key)
    trial(boot, objects, "short", "AHDG", b"output full")
    trial(boot, objects, "retry", "AHDG")
    boot.run("run GOOD", proof_reply(42))
    require(port.line(b"buffers") == kept, "Changed retained reservations")
    for key in ("A", "H", "D", "G", "GOOD"):
        original = boot.folder / (key + (".exe" if key == "GOOD" else ".obj"))
        require(get(port, key, boot.folder/(key+".retained")) == original.read_bytes(),
                f"Altered original {key}")
    drop(port, "AS", "LD", "A", "H", "D", "G", "GOOD")
    boot.record["final"] = balanced(port, boot.initial, "four guest objects")
    require(port.line(b"buffers") == boot.empty, "Buffer leak")
    boot.record["empty"] = boot.empty.decode()


@contextmanager
def capture(port, path, tools, record):
    """Measure successful COM1 writes before copying them to the trace."""
    send = port.write
    count = 0
    digest = sha256()
    with path.open("xb") as output:
        def forward(data):
            nonlocal count
            # The Q35 console writes all bytes or raises. Also check a
            # transport that returns the number it actually accepted.
            sent = send(data)
            require(sent is None or sent == len(data), "Short COM1 write")
            count += len(data)
            digest.update(data)
            require(output.write(data) == len(data), "Short trace write")

        with patch.object(port, "write", forward):
            yield
    record["sent"] = {"bytes": count, "sha256": digest.hexdigest()}
    data = path.read_bytes()
    closed = identity(data)
    require(closed == record["sent"], "Closed trace differs from COM1 writes")
    record.update(wire=closed, operations=check_wire(data, tools))


def observe(port, folder, tools, record):
    record.update(members={}, refusals=[])
    with capture(port, folder/"inputs.tx", tools, record):
        exercise(Boot(port, folder, record), tools)
    # Every run samples reservations while exactly these buffers are live.
    # The buffer pool itself is preallocated. Never add independent maxima.
    for row in record["commands"]:
        row["simultaneous_bytes"] = row["buffer_bytes"] + 4096 * row["reservation_peak"]
    record["peak_simultaneous_bytes"] = max(r["simultaneous_bytes"] for r in record["commands"])
