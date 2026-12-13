# SPDX-License-Identifier: GPL-2.0-or-later
"""Synthetic test suite for the awardpack CLI.

Everything here is generated on the fly - no vendor firmware. One test
per risk the CLI contract names. The engine self-verifies every build
internally; these tests prove the CLI: exit codes, the stdout/stderr
split, identity preservation, both output paths.

The binary under test is build/awardpack unless AWARDPACK_BIN says
otherwise.
"""

import os
import subprocess
import tempfile
import unittest

BIN = os.environ.get(
    "AWARDPACK_BIN",
    os.path.join(os.path.dirname(__file__), os.pardir, "build", "awardpack"),
)

SIZE = 131072  # original.tmp's size - the realistic case
NAME = b"SYNTH.TMP"  # 9 bytes -> hsize 34, 36-byte header


def synth_member() -> bytes:
    """A level-1 header parse() accepts, with a filler stream.

    rebuild reads OLD_MEMBER's header only (identity and exact length),
    never its stream, so the packed area can be anything.
    """
    header = bytearray()
    header.append(34)  # hsize = 25 + nameLen
    header.append(0)  # headerSum, patched below
    header += b"-lh5-"  # method
    header += SIZE.to_bytes(4, "little")  # packedSize
    header += SIZE.to_bytes(4, "little")  # originalSize
    header += (0x000E0000).to_bytes(4, "little")  # identity dword
    header.append(0x20)
    header.append(0x01)
    header.append(len(NAME))  # nameLen
    header += NAME
    header += b"\x00\x00"  # CRC field (parse does not check it)
    header.append(0x20)
    header += b"\x00\x00"  # 16-bit extended-header size
    header[1] = sum(header[2:2 + 34]) & 0xFF  # sum8 over [2, 2+hsize)
    return bytes(header) + b"\x00" * SIZE


def synth_payload() -> bytes:
    """A deterministic, highly compressible payload of exactly SIZE bytes."""
    line = b"awardpack synthetic round-trip payload 0123456789\n"
    return (line * (SIZE // len(line) + 1))[:SIZE]


class TestSynthetic(unittest.TestCase):

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.member = os.path.join(tmp.name, "old.member")
        with open(self.member, "wb") as f:
            f.write(synth_member())
        self.payload_path = os.path.join(tmp.name, "payload.bin")
        with open(self.payload_path, "wb") as f:
            f.write(synth_payload())
        with open(self.payload_path, "rb") as f:
            self.payload = f.read()

    def run_pack(self, *args):
        return subprocess.run([BIN, *args], capture_output=True)

    def test_round_trip(self):
        """rebuild then expand reproduces the payload through both paths."""
        out = os.path.join(os.path.dirname(self.member), "rebuilt.member")
        r = self.run_pack("rebuild", self.member, self.payload_path, "-o", out)
        self.assertEqual(r.returncode, 0, r.stderr.decode())
        self.assertTrue(r.stderr.strip(), "summary line expected on stderr")

        with open(out, "rb") as f:
            blob = f.read()
        self.assertLess(len(blob), 36 + SIZE, "member did not compress")
        # identity preservation: dword@15 and the name come through
        self.assertEqual(blob[15:19], (0x000E0000).to_bytes(4, "little"))
        self.assertEqual(blob[22:22 + len(NAME)], NAME)

        # the stdout path emits exactly the member blob, nothing else
        r = self.run_pack("rebuild", self.member, self.payload_path)
        self.assertEqual(r.returncode, 0, r.stderr.decode())
        self.assertEqual(r.stdout, blob)

        # expand reproduces the payload through both paths, and verify passes
        expanded = os.path.join(os.path.dirname(self.member), "expanded.bin")
        r = self.run_pack("expand", out, "-o", expanded)
        self.assertEqual(r.returncode, 0, r.stderr.decode())
        with open(expanded, "rb") as f:
            self.assertEqual(f.read(), self.payload)
        r = self.run_pack("expand", out)
        self.assertEqual(r.returncode, 0, r.stderr.decode())
        self.assertEqual(r.stdout, self.payload)
        r = self.run_pack("verify", out)
        self.assertEqual(r.returncode, 0, r.stderr.decode())

    def test_determinism(self):
        """two rebuilds of one input are byte-identical."""
        first = self.run_pack("rebuild", self.member, self.payload_path)
        second = self.run_pack("rebuild", self.member, self.payload_path)
        self.assertEqual(first.returncode, 0, first.stderr.decode())
        self.assertEqual(second.returncode, 0, second.stderr.decode())
        self.assertEqual(first.stdout, second.stdout)

    def test_refusal(self):
        """an incompressible payload exits 3 and leaves no output behind."""
        rnd = os.path.join(os.path.dirname(self.member), "random.bin")
        with open(rnd, "wb") as f:
            f.write(os.urandom(SIZE))
        out = os.path.join(os.path.dirname(self.member), "refused.member")
        r = self.run_pack("rebuild", self.member, rnd, "-o", out)
        self.assertEqual(r.returncode, 3, r.stderr.decode())
        self.assertFalse(os.path.exists(out), "no partial member expected")


if __name__ == "__main__":
    unittest.main()
