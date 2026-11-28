from pathlib import Path
import gzip
import hashlib
from io import BytesIO
import os
import subprocess
import sys
import importlib.util
import struct
import tempfile
import unittest
from unittest.mock import Mock, call, patch

path = Path(__file__).resolve().parents[1] / "ipocos.py"
spec = importlib.util.spec_from_file_location("ipocos", path)
ipocos = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ipocos)


class DualBoot(unittest.TestCase):
    def test_data_transfer_compresses_zeroes_and_checks_the_original_bytes(self):
        data = b"volume header" + bytes(6 << 20) + b"volume footer"
        digest = hashlib.sha256(data).hexdigest()
        wire = BytesIO()
        sent = ipocos.stream_image(BytesIO(data), wire, len(data), digest, compressed=True)
        self.assertEqual(gzip.decompress(wire.getvalue()), data)
        self.assertEqual(sent, len(wire.getvalue()))
        self.assertLess(sent, len(data) // 100)
        with self.assertRaisesRegex(ValueError, "changed"):
            ipocos.stream_image(BytesIO(data), BytesIO(), len(data), "0" * 64, compressed=True)

    def test_recovery_gzip_pipe_writes_only_the_requested_range(self):
        with tempfile.TemporaryDirectory() as tmp:
            target = Path(tmp) / "partition"
            before = b"A" * 4096
            data = b"B" * 8192
            after = b"C" * 4096
            target.write_bytes(before + b"X" * len(data) + after)
            env = os.environ.copy()
            if sys.platform == "darwin":
                # BSD dd uses block-based seek/count. Translate the two Android flags for this host test.
                wrapper = Path(tmp) / "dd"
                wrapper.write_text(f"#!{sys.executable}\n" + """
import os
import sys
args = dict(arg.split("=", 1) for arg in sys.argv[1:])
assert args["iflag"] == "count_bytes" and args["oflag"] == "seek_bytes"
with open(args["of"], "r+b") as dst:
    dst.seek(int(args["seek"]))
    dst.write(sys.stdin.buffer.read(int(args["count"])))
""")
                wrapper.chmod(0o700)
                env["PATH"] = tmp + os.pathsep + env["PATH"]
            command = ipocos.recovery_write_command(str(target), len(before), len(data), compressed=True)
            wire = gzip.compress(data[:4096]) + gzip.compress(data[4096:])
            subprocess.run(["bash", "-c", command], input=wire, check=True, capture_output=True, env=env)
            self.assertEqual(target.read_bytes(), before + data + after)
            broken = subprocess.run(["bash", "-c", command], input=wire[:-8], capture_output=True, env=env)
            self.assertNotEqual(broken.returncode, 0)

    def test_userdata_reports_the_remaining_mapping_even_with_no_mounts(self):
        device = ipocos.Recovery("test")
        device.userdata = "/dev/block/sdc89"
        commands = {
            "cat /sys/class/block/sdc89/dev": "8:121",
            "cat /proc/self/mountinfo": "",
            "ls -A /sys/class/block/sdc89/holders": "dm-6",
            "cat /sys/class/block/dm-6/dm/name": "userdata",
        }
        with patch.object(device, "shell", side_effect=commands.__getitem__):
            with self.assertRaisesRegex(ValueError, r"userdata.*dm-6.*userdata"):
                device.check_unmounted(device.userdata, data=True)

    def test_gpt_write_stops_if_recovery_still_uses_userdata(self):
        device = Mock(spec=ipocos.Recovery)
        device.node.return_value = "/dev/block/sdc20"
        device.shell.side_effect = ["twrp", str(ipocos.BOOT_BYTES)]
        device.range_sha.return_value = "original"
        device.unmount_data.side_effect = ipocos.BusyPartition("userdata (sdc89): dm-6")
        with (tempfile.TemporaryDirectory() as tmp,
              patch.object(ipocos, "prepared", return_value=({}, {"stock_b_sha": "original"}, [])),
              patch.object(ipocos, "check_plan"),
              patch.object(ipocos, "select_boot")):
            with self.assertRaisesRegex(ipocos.BusyPartition, "dm-6"):
                ipocos.change_gpt(device, Path(tmp), confirmed=True)
        device.write.assert_not_called()
        device.run.assert_not_called()

    def test_userdata_waits_for_recovery_to_release_a_mapping(self):
        device = ipocos.Recovery("test")
        device.userdata = "/dev/block/sdc89"
        with (patch.object(device, "shell") as shell,
              patch.object(device, "check_unmounted", side_effect=[ipocos.BusyPartition("dm-6"), None]) as check,
              patch.object(ipocos.time, "sleep")):
            device.unmount_data()
        self.assertEqual(check.call_count, 2)
        self.assertTrue(all("dmsetup" not in args[0] for args, _ in shell.call_args_list))

    def test_recovery_reconnect_waits_for_new_partition_boundaries(self):
        device = object()
        work = Path("work")
        layout = {"ios": {"first_lba": 1024}}
        with (patch.object(ipocos, "load_layout", return_value=layout),
              patch.object(ipocos, "target_nodes", side_effect=[ValueError("old boundaries"), {}]) as check,
              patch.object(ipocos.time, "sleep") as sleep):
            ipocos.wait_for_recovery_layout(device, work)
        self.assertEqual(check.call_args_list, [call(device, work, layout)] * 2)
        sleep.assert_called_once()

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

    def test_enabled_vbmeta_requires_the_key_of_the_chained_boot_partition(self):
        key = bytes(range(1, 17))
        def chain(name):
            payload = struct.pack(">III", 3, len(name), len(key)) + bytes(64) + name + key
            payload += bytes(-len(payload) % 8)
            return struct.pack(">QQ", 4, len(payload)) + payload
        descriptors = chain(b"vbmeta_system") + chain(b"boot")
        header = bytearray(256)
        header[:4] = b"AVB0"
        struct.pack_into(">QQ", header, 12, 64, len(descriptors))
        struct.pack_into(">QQ", header, 96, 0, len(descriptors))
        blob = bytes(header) + bytes(64) + descriptors
        self.assertEqual(ipocos.chained_boot_key(blob), key)
        with self.assertRaisesRegex(ValueError, "vbmeta"):
            ipocos.chained_boot_key(blob[:-1])
        patched = ipocos.slot_b_vbmeta_for_selector(blob, key)
        self.assertEqual(patched[:123], blob[:123])
        self.assertEqual(patched[123], 2)
        self.assertEqual(patched[124:], blob[124:])
        self.assertIsNone(ipocos.chained_boot_key(patched))
        self.assertEqual(ipocos.slot_b_vbmeta_for_selector(patched, key), patched)
        with self.assertRaisesRegex(ValueError, "original boot_b"):
            ipocos.slot_b_vbmeta_for_selector(blob, bytes(16))

    def test_unsigned_candidate_cannot_be_reused_for_an_active_boot_chain(self):
        device = Mock(spec=ipocos.Recovery)
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            final = work / "selector.img"
            ipocos.save_json(work / "inputs.json", {"candidate": str(final), "candidate_sha": "saved",
                                                   "accepts_unsigned": True})
            ipocos.save_json(work / "boot-b-final.json", {"path": str(final), "sha256": "saved"})
            with (patch.object(ipocos, "measure", return_value=("saved", ipocos.BOOT_BYTES)),
                  patch.object(ipocos, "boot_content", return_value=(b"header", b"kernel", False)),
                  patch.object(ipocos, "unlocked_bootloader", return_value=True),
                  patch.object(ipocos, "slot_b_boot_key", return_value=b"trusted key")):
                with self.assertRaisesRegex(ValueError, "trusted AVB signature"):
                    ipocos.select_boot(work, device)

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
