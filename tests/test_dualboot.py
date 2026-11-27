from pathlib import Path
import importlib.util
import struct
import tempfile
import unittest

path = Path(__file__).resolve().parents[1] / "ipocos.py"
spec = importlib.util.spec_from_file_location("ipocos", path)
ipocos = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ipocos)


class DualBoot(unittest.TestCase):
    def test_drag_and_drop_accepts_quoted_and_escaped_paths(self):
        for path in ("'/volumes/My Disk/boot.img'", "/volumes/My\\ Disk/boot.img",
                     "/volumes/My Disk/boot.img"):
            self.assertEqual(ipocos.input_path(path), Path("/volumes/My Disk/boot.img"))

    def test_ios_ranges_stay_within_the_partition(self):
        stage = dict(boot_offset_bytes=4096, size=4096, system_offset_bytes=8192,
                     system_size_bytes=4096, data_offset_bytes=12288,
                     data_size_bytes=8192, data_marker_offset_bytes=16384)
        self.assertEqual(ipocos.validate_ranges(stage, 20480), [(4096, 4096), (8192, 4096), (12288, 8192)])
        with self.assertRaises(ValueError):
            ipocos.validate_ranges(stage, 16384)
        with self.assertRaises(ValueError):
            ipocos.validate_ranges(dict(stage, system_offset_bytes=4096), 20480)
        with self.assertRaises(ValueError):
            ipocos.validate_ranges(dict(stage, data_marker_offset_bytes=12288), 20480)

    def test_avb_footer_does_not_decide_if_unlocked_device_requires_signing(self):
        self.assertTrue(ipocos.boot_needs_signature(True, unlocked=False, accepts_unsigned=True))
        self.assertTrue(ipocos.boot_needs_signature(True, unlocked=True, accepts_unsigned=False))
        self.assertFalse(ipocos.boot_needs_signature(True, unlocked=True, accepts_unsigned=True))

    def test_boot_readback_check_rejects_avb_overwriting_kernel(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "boot.img"
            size = 64 << 20
            blob = bytearray(8192)
            blob[:8] = b"ANDROID!"
            struct.pack_into("<II", blob, 8, 4096, 0)
            struct.pack_into("<I", blob, 40, 4)
            with path.open("wb") as image:
                image.write(blob)
                image.truncate(size)
                image.seek(size-64)
                image.write(struct.pack(">4sIIQQQ", b"AVBf", 1, 0, 7000, 7000, 64).ljust(64,b"\0"))
            with self.assertRaisesRegex(ValueError, "AVB"):
                ipocos.boot_content(path)
