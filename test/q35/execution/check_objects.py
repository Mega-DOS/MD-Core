"""test/q35/execution/check_objects.py | Observe assembly, collection and LD on Q35.

Record actual COM1 writes through execution, then inspect guest products.
See monitor/docs/operator.md. Mega-DOS contributors and OpenAI Codex. MIT.
"""

from contextlib import contextmanager
from itertools import permutations
import re
from unittest.mock import patch

from monitor.tools.artifacts import CHUNK, frame, packets
from test.guest.probes.objects import CALLER, EDIT, HELPER, LARGE, LARGE_OVER, LEGACY, THIRD
from test.q35.execution.check_compiler import ERROR, OK, get, put
from test.q35.execution.check_streams import command
from test.q35.execution.check_toolchain import Boot, incomplete, inventory
from test.q35.execution.compiler_output import proof_reply
from test.q35.execution.object_output import check_collection, image_bytes, object_bytes
from test.q35.execution.toolchain import balanced, drop, identity
from test.q35.startup.check_guest import require


def check_transcript(data, uploads, actions):
    """Verify every host byte, including the exact allowed upload envelopes."""
    sources = {"A.S": CALLER, "B.S": HELPER, "C.S": THIRD, "D.S": EDIT, "S.S": LEGACY}
    cursor = 0
    for name, source in uploads.items():
        # qualify() has already checked both executable hashes.
        require(name in ("AS", "LD") or sources.get(name) == source, f"Unexpected upload {name}")
        large = len(source) > CHUNK
        mode = " frames" if large else ""
        header = f"create {name} {len(source)}\r\nload {name}{mode}\r\n".encode()
        expected = header + (b"".join(packets(source)) if large else frame(source))
        require(data.startswith(expected, cursor), f"Unexpected input for {name}")
        cursor += len(expected)
    # Boot.run reads the frame ledger and buffer inventory around each run.
    # No binary transaction, object inspection or extra write may intervene.
    for line in actions:
        require(re.fullmatch(r"(create [A-Z]+ [0-9]+K?|drop [A-Z]\.S|objects [A-Z]+ [A-Z] [A-Z]( [A-Z])?"
                             r"|run (AS|LD) [A-Z.]+ [A-Z]+ [A-Z]+|run (GOOD|THREE|EDIT|RAW))", line),
                f"Unexpected operation before link inspection {line!r}")
    commands = [line for line in data[cursor:].split(b"\r\n") if line not in (b"buffers", b"status")]
    require(commands == [line.encode() for line in actions] + [b""], "Unexpected handoff transcript")


@contextmanager
def trace(boot, label, uploads, actions):
    port = boot.port
    path = boot.folder / (label + ".tx")
    send = port.write
    with path.open("xb") as output:
        def forward(data):
            send(data)
            output.write(data)
        with patch.object(port, "write", forward):
            for name, data in uploads.items():
                put(port, name, data)
            yield
    data = path.read_bytes()
    check_transcript(data, uploads, actions)
    boot.record[label] = dict(transcript=identity(data), commands=actions,
                              uploads={k: identity(v) for k, v in uploads.items()})


def build(boot, tools, label, sources, links):
    """No export before both the linked programs and their exit traps."""
    port, folder = boot.port, boot.folder
    uploads = dict(tools)
    actions = []
    for name, source in sources.items():
        uploads[name+".S"] = source
        actions.extend([f"create {name} 4K", f"create {name}LOG 512",
                        f"run AS {name}.S {name} {name}LOG", f"drop {name}.S"])
    for image, order, result in links:
        if len(order) > 1:
            actions.extend([f"create {image}IN 1K", f"objects {image}IN " + " ".join(order)])
        operand = order if len(order) == 1 else image+"IN"
        actions.extend([f"create {image} 2K", f"create {image}LOG 512",
                        f"run LD {operand} {image} {image}LOG", f"run {image}"])
    exits = {"run "+name: proof_reply(result) for name, _, result in links}
    with trace(boot, label, uploads, actions):
        for line in actions:
            if line.startswith("run "):
                boot.run(line, exits.get(line, OK))
            else:
                command(port, line)

    for name in sources:
        obj = get(port, name, folder / (name+".obj"))
        require(obj == object_bytes(name), f"Invalid guest object {name}")
        require(get(port, name+"LOG", folder/(name+".log")) == b"assembled\r\n", "AS log")
        drop(port, name+"LOG")
    for image, order, result in links:
        if len(order) > 1:
            data = get(port, image+"IN", folder / (image+".mdl"))
            check_collection(data, [object_bytes(x) for x in order])
            drop(port, image+"IN")
        data = get(port, image, folder / (image+".exe"))
        require(data == image_bytes(order), f"Wrong PE or relocations for {image}")
        require(get(port, image+"LOG", folder/(image+".log")) == b"linked\r\n", "LD log")
        boot.record[image] = dict(image=identity(data), result=result)
        drop(port, image+"LOG")
        if image != "GOOD":
            drop(port, image)


def refused(boot, line, reason):
    port = boot.port
    before = port.line(b"buffers")
    reply = command(port, line, reason)
    require(port.line(b"buffers") == before, f"Refusal changed reservations for {line}")
    boot.record["refusals"].append(dict(command=line, reply=reply))
    boot.run("run GOOD", proof_reply(42))


def exercise(boot):
    port, folder = boot.port, boot.folder
    boot.record["refusals"] = []
    command(port, "create PACK 442")
    command(port, "create NIL 1")
    command(port, "put NIL -")
    command(port, "create BAD 2")
    command(port, "put BAD 6486")
    for line, reason in (
            ("objects PACK A", "Unknown command or arguments. Try help"),
            ("objects PACK A B C D E", "Too many arguments"),
            ("objects PACK A MISSING", "OBJECTS refused input 2 No such buffer"),
            ("objects PACK A A", "OBJECTS refused input 2 Repeated input"),
            ("objects PACK A B A", "OBJECTS refused input 3 Repeated input"),
            ("objects PACK PACK A", "OBJECTS refused input 1 Aliases destination"),
            ("objects PACK A NIL", "OBJECTS refused input 2 Expected complete nonempty buffer"),
            ("objects GOOD A B", "OBJECTS refused Buffer is not empty"),
            ("objects PACK A B C", "OBJECTS refused Exceeds buffer capacity")):
        refused(boot, line, reason)
    drop(port, "NIL")
    # Generate the 256 KiB boundary entirely in the guest from small data
    # directives. The exact collection must publish; one extra member byte
    # must leave every reservation unchanged.
    for name, source, length in (("BIG1", LARGE, 130847), ("BIG2", LARGE, 130847),
                                 ("OVER", LARGE_OVER, 130848)):
        put(port, name+"S", source)
        command(port, f"create {name} 128K")
        command(port, "create LOG 512")
        boot.run(f"run AS {name}S {name} LOG")
        require(re.search(fr"^{name} +{length} +131072 +COMPLETE".encode(),
                          port.line(b"buffers"), re.M), f"Wrong {name} object size")
        drop(port, name+"S", "LOG")
    command(port, "create LIMIT 256K")
    command(port, "objects LIMIT A B BIG1 BIG2")
    require(re.search(rb"^LIMIT +262144 +262144 +COMPLETE", port.line(b"buffers"), re.M),
            "Exact 256 KiB collection did not publish")
    big1 = get(port, "BIG1", folder/"BIG1.obj")
    big2 = get(port, "BIG2", folder/"BIG2.obj")
    exact = get(port, "LIMIT", folder/"limit-256k.mdl")
    check_collection(exact, [object_bytes("A"), object_bytes("B"), big1, big2], limit=256*1024)
    drop(port, "LIMIT")
    command(port, "create LIMIT 256K")
    refused(boot, "objects LIMIT A B BIG1 OVER",
            "OBJECTS refused input 4 Exceeds 256 KiB including framing")
    drop(port, "LIMIT", "BIG1", "BIG2", "OVER")

    # The Monitor owns completeness, while LD owns malformed object rejection.
    # Keep LD's failed destination around to exercise the next preflight.
    drop(port, "PACK")
    command(port, "create PACK 1K")
    for i, order in enumerate((("BAD", "A", "B"), ("A", "BAD", "B"), ("A", "B", "BAD")), 1):
        command(port, "objects PACK " + " ".join(order))
        command(port, "create FAIL 2K")
        command(port, "create LOG 512")
        boot.run("run LD PACK FAIL LOG", ERROR)
        why = get(port, "LOG", folder / f"failure-{i}.log")
        require(why == f"AMD64 COFF header input {i}\r\n".encode(), f"Wrong ordinal {why!r}")
        boot.record["refusals"].append(dict(order=order, diagnostic=why.decode()))
        require(not incomplete(port, "FAIL", folder / f"failure-{i}.exe", "LD"), "Published a prefix")
        data = get(port, "PACK", folder / f"failure-{i}.mdl")
        check_collection(data, [b"\x64\x86" if x == "BAD" else object_bytes(x) for x in order])
        drop(port, "PACK", "LOG")
        command(port, "create PACK 1K")
        refused(boot, "objects PACK A FAIL", "OBJECTS refused input 2 Expected complete nonempty buffer")
        drop(port, "FAIL")
    require(get(port, "BAD", folder/"BAD.obj") == b"\x64\x86", "Changed malformed input")
    drop(port, "BAD", "PACK")

    # One byte short, then exactly enough with no unreserved page available.
    command(port, "create PACK 441")
    refused(boot, "objects PACK A B", "OBJECTS refused Exceeds buffer capacity")
    drop(port, "PACK")
    command(port, "create PACK 442")
    free = int(re.search(rb"Buffer RAM (\d+) /", port.line(b"buffers"))[1])
    command(port, f"create FILL {free}")
    require(b"Buffer RAM 0 /" in inventory(port, boot.record), "Pool not exhausted")
    refused(boot, "create OVER 1", "Not enough buffer RAM")
    command(port, "objects PACK A B")
    drop(port, "FILL")
    for order in ("AB", "BA", *map("".join, permutations("ABC"))):
        if order != "AB":
            command(port, "create PACK 1K")
            command(port, "objects PACK " + " ".join(order))
        command(port, "create FRESH 2K")
        command(port, "create LOG 512")
        boot.run("run LD PACK FRESH LOG")
        boot.run("run FRESH", proof_reply(42))
        check_collection(get(port, "PACK", folder/(order+".mdl")), [object_bytes(x) for x in order])
        actual = get(port, "FRESH", folder/(order+".exe"))
        original = "GOOD.exe" if len(order) == 2 else "THREE.exe"
        require(actual == (folder/original).read_bytes(), f"Changed result for {order}")
        require(get(port, "LOG", folder/(order+".log")) == b"linked\r\n", "Retry log")
        drop(port, "PACK", "FRESH", "LOG")


def observe(port, folder, images, record):
    boot = Boot(port, folder, record)
    build(boot, images, "first", {"A": CALLER, "B": HELPER, "C": THIRD},
          [("GOOD", "AB", 42), ("THREE", "CAB", 42)])
    kept = port.line(b"buffers")
    exercise(boot)
    require(port.line(b"buffers") == kept, "Refusal or retry leaked a reservation")
    build(boot, {}, "change", {"D": EDIT, "S": LEGACY}, [("EDIT", "AD", 43), ("RAW", "S", 42)])
    boot.run("run GOOD", proof_reply(42))
    for name in ("A", "B", "C", "GOOD"):
        original = folder / (name + (".exe" if name == "GOOD" else ".obj"))
        require(get(port, name, folder/(name+".retained")) == original.read_bytes(),
                f"Lost original {name}")
    drop(port, "AS", "LD", "A", "B", "C", "D", "S", "GOOD")
    record["final"] = balanced(port, boot.initial, "guest object handoff")
    require(port.line(b"buffers") == boot.empty, "Buffer leak")
    record["empty"] = boot.empty.decode()
