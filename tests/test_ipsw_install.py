import hashlib
import importlib.util
import plistlib
import struct
import tempfile
from unittest.mock import patch
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class IpswInstallTests(unittest.TestCase):
    def test_linux_opens_the_filesystem_inside_the_restore_wrapper(self):
        from tools import linux_firmware
        with tempfile.TemporaryDirectory() as folder:
            mount = Path(folder)
            (mount / "root/System/Library").mkdir(parents=True)
            (mount / "private-dir").mkdir()
            self.assertEqual(linux_firmware.volume_root(mount), mount / "root")
            (mount / "System/Library").mkdir(parents=True)
            self.assertEqual(linux_firmware.volume_root(mount), mount)

    def test_linux_formats_a_regular_image_and_leaves_space_for_the_marker(self):
        from tools import ipsw_build
        size = 32 << 20
        with tempfile.TemporaryDirectory() as folder:
            image = Path(folder) / "data.hfs"

            def formatter(*args):
                self.assertEqual(args, ("mkfs.hfsplus", "-J", "-s", "-b", "4096", "-v", "Data", image))
                self.assertEqual(image.stat().st_size, size - 4096)
                header = bytearray(512)
                struct.pack_into(">2sHII", header, 0, b"HX", 5, 1 << 13, 0)
                struct.pack_into(">II", header, 40, 4096, (size - 4096) // 4096)
                with image.open("r+b") as stream:
                    stream.seek(1024)
                    stream.write(header)
                return b""

            with patch.object(ipsw_build.sys, "platform", "linux"), patch.object(ipsw_build, "run", side_effect=formatter):
                ipsw_build.make_data(image, size)
            self.assertEqual(image.stat().st_size, size)
            with image.open("rb") as stream:
                stream.seek(-4096, 2)
                self.assertEqual(stream.read(), bytes(4096))

    def test_download_resumes_and_only_promotes_a_verified_file(self):
        from tools import ipsw_build
        expected = b"apple firmware"
        profile = {"url": "https://updates.cdn-apple.com/test.ipsw", "size": len(expected),
                   "sha256": hashlib.sha256(expected).hexdigest()}
        with tempfile.TemporaryDirectory() as folder:
            directory = Path(folder)
            partial = directory / "test.ipsw.part"
            partial.write_bytes(expected[:5])

            def transfer(args, *, check):
                self.assertTrue(check)
                self.assertEqual(args[args.index("--continue-at") + 1], "-")
                self.assertEqual(args[-1], profile["url"])
                with partial.open("ab") as stream:
                    stream.write(expected[5:])

            with patch.object(ipsw_build.subprocess, "run", side_effect=transfer):
                ready = ipsw_build.download_ipsw(profile, directory)
            self.assertEqual(ready.read_bytes(), expected)
            self.assertFalse(partial.exists())
            ready.unlink()
            partial.write_bytes(bytes(len(expected)))
            with self.assertRaisesRegex(ValueError, "checksum"):
                ipsw_build.download_ipsw(profile, directory)
            self.assertFalse(ready.exists())

    def test_original_firmware_selects_only_matching_restore_components(self):
        spec = importlib.util.spec_from_file_location('ipsw_build', ROOT / 'tools/ipsw_build.py')
        self.assertTrue(Path(spec.origin).exists(), 'The IPSW build entry point is missing')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        names = {'OS': 'system.dmg', 'Cryptex1,SystemOS': 'os.dmg', 'Cryptex1,AppOS': 'app.dmg'}
        manifest = {'ProductVersion': '16.7.16', 'ProductBuildVersion': '20H392', 'SupportedProductTypes': ['iPhone10,6'],
                    'BuildIdentities': [{'Info': {'DeviceClass': 'd22ap', 'RestoreBehavior': 'Erase'},
                                         'Manifest': {k: {'Info': {'Path': v}} for k, v in names.items()}}]}
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'Drag me.ipsw'
            with zipfile.ZipFile(path, 'w') as archive:
                archive.writestr('BuildManifest.plist', plistlib.dumps(manifest))
                for name in names.values():
                    archive.writestr(name, b'example')
            with zipfile.ZipFile(path) as archive:
                self.assertEqual(module.components(archive), list(names.values()))
            manifest['ProductBuildVersion'] = '22G100'
            with zipfile.ZipFile(path, 'w') as archive:
                archive.writestr('BuildManifest.plist', plistlib.dumps(manifest))
            with zipfile.ZipFile(path) as archive, self.assertRaises(ValueError):
                module.components(archive)
