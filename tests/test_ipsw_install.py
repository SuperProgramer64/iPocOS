import hashlib
import importlib.util
import plistlib
import tempfile
from unittest.mock import patch
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class IpswInstallTests(unittest.TestCase):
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
