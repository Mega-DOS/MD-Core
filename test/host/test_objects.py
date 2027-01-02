"""test/host/test_objects.py | Refuse false evidence of guest object collection.

See monitor/docs/operator.md. Mega-DOS contributors and OpenAI Codex. MIT.
"""

from pathlib import Path
from struct import pack, unpack_from
import unittest

from monitor.tools.artifacts import frame
from test.guest.probes.objects import CALLER
from test.q35.execution.check_objects import check_transcript
from test.q35.execution.object_output import check_collection, image_bytes, object_bytes
from tools.build.ports import CPUS, check_program


class Objects(unittest.TestCase):
    def test_wire_boundary(self):
        sources = {"A.S": CALLER}
        prefix = f"create A.S {len(CALLER)}\r\nload A.S\r\n".encode() + frame(CALLER)
        steps = ["run AS A.S A ALOG", "objects GOODIN A B", "run LD GOODIN GOOD GOODLOG", "run GOOD"]
        commands = ("\r\n".join(steps) + "\r\n").encode()
        wire = prefix + b"buffers\r\n" + commands + b"status\r\n"
        check_transcript(wire, sources, steps)
        for name in ("GOODIN", "A.S"):
            obj = object_bytes("A")
            fake = f"create {name} {len(obj)}\r\nload {name}\r\n".encode() + frame(obj)
            with self.assertRaises(RuntimeError):
                check_transcript(fake + commands, {name: obj}, steps)
        for extra in (b"save A frames", b"load GOODIN frames", b"put B 00", b"exam A 0", b"drop B"):
            wrong = commands.replace(b"objects ", extra + b"\r\nobjects ")
            with self.assertRaises(RuntimeError):
                check_transcript(prefix + wrong, sources, steps)
            # The command list itself must not authorize a transfer either.
            with self.assertRaises(RuntimeError):
                check_transcript(prefix + wrong, sources, steps[:1] + [extra.decode()] + steps[1:])
        for wrong in (wire[:-1], wire.replace(b".role", b".fake"), wire + b"\x00"):
            with self.assertRaises(RuntimeError):
                check_transcript(wrong, sources, steps)

    def test_counted_spans(self):
        data = bytes.fromhex("4d444c30 02000000 01000000 ff 02000000 0001")
        members = [b"\xff", b"\x00\x01"]
        check_collection(data, members)
        for broken in (data[:7], data[:-1], data+b"x", data[1:], data[:8]+b"\xff"*4+data[12:],
                       data[:4]+b"\x03"+data[5:], data[:12]+b"\0"+data[13:]):
            with self.assertRaises(RuntimeError):
                check_collection(broken, members)
        with self.assertRaises(RuntimeError):
            check_collection(data, members[::-1])

    def test_explicit_collection_limit(self):
        members = (b"a"*131064, b"b"*131064)
        data = b"MDL0" + pack("<I", 2) + b"".join(pack("<I", len(x))+x for x in members)
        self.assertEqual(len(data), 256*1024)
        with self.assertRaises(RuntimeError):
            check_collection(data, members)
        check_collection(data, members, limit=256*1024)
        with self.assertRaises(RuntimeError):
            check_collection(data, members, limit=256*1024-1)

    def test_reference_objects_and_images(self):
        self.assertEqual([len(object_bytes(k)) for k in "ABCDS"], [264, 162, 137, 162, 159])
        for group in ("AB", "ABC", "AD", "S"):
            data = image_bytes(group)
            check_program(data, CPUS["x86_64"], Path(group))
            self.assertEqual(len(data), 1024 if group == "S" else 2048)
            if group != "S":
                start = 1024 + (16 if group == "ABC" else 12)
                self.assertEqual(unpack_from("<i", data, start+13), (-17,))
                self.assertEqual(unpack_from("<Q", data, 1536), (0x40001000 + start-1024+8,))
        self.assertEqual(image_bytes("ABC"), image_bytes("CAB"))
        self.assertNotEqual(image_bytes("AB"), image_bytes("AD"))


if __name__ == "__main__":
    unittest.main()
