import hashlib
import struct
import sys
import unittest
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "selector"))
import portable_boot


class PortableBootTests(unittest.TestCase):
    def setUp(self):
        self.loader = bytearray(4096)
        self.loader[56:60] = b"ARMd"
        self.template = portable_boot.make_template(bytes(self.loader), b"sprite", b"font")
        self.kernel = bytearray(self.loader)
        struct.pack_into("<QQ", self.kernel, 16, 6 << 20, 0x0a)
        self.payload = bytes(self.loader)
        self.stage = {
            "partition": "hakios16", "partition_first_lba": 300, "partition_last_lba": 999,
            "extents": 1, "size": len(self.payload), "boot_offset_bytes": 4096,
            "crc32": zlib.crc32(self.payload), "sha256": hashlib.sha256(self.payload).hexdigest(),
        }
        self.table = struct.pack("<4sIQQQQII", b"XTBL", 1, 4096, 0, 4096, 4096,
                                 self.stage["crc32"], 0)

    def test_binds_local_gpt_and_keeps_android_kernel(self):
        blob = portable_boot.bind(self.template, self.kernel, self.stage, self.table, self.payload)
        self.assertEqual(struct.unpack_from("<8sQQII", blob, 0x63000),
                         (b"IPOCOS01", 300, 999, 4096, self.stage["crc32"]))
        self.assertEqual(blob[0x64000:0x64000 + len(self.table)], self.table)
        self.assertEqual(struct.unpack_from("<QQII", blob, 16), (6 << 20, 0x0a, 2 << 20, 4096))
        self.assertEqual(blob[2 << 20:], self.kernel)
        self.assertEqual(self.template[0x63008:0x63020], bytes(24))
        self.assertNotIn(self.table, self.template)

    def test_refuses_rebinding_a_populated_template(self):
        blob = portable_boot.bind(self.template, self.kernel, self.stage, self.table, self.payload)
        with self.assertRaisesRegex(ValueError, "template"):
            portable_boot.bind(blob[:2 << 20], self.kernel, self.stage, self.table, self.payload)

    def test_rejects_payload_and_partition_mismatches(self):
        with self.assertRaisesRegex(ValueError, "payload"):
            portable_boot.bind(self.template, self.kernel, self.stage, self.table, bytes(4096))
        stage = dict(self.stage, partition_last_lba=300)
        with self.assertRaisesRegex(ValueError, "extent"):
            portable_boot.bind(self.template, self.kernel, stage, self.table, self.payload)

    def test_rejects_an_already_wrapped_kernel(self):
        struct.pack_into("<Q", self.kernel, 32, 123)
        with self.assertRaisesRegex(ValueError, "kernel"):
            portable_boot.bind(self.template, self.kernel, self.stage, self.table, self.payload)
