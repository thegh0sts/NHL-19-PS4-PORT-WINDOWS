from paths import ROOT
import contextlib
import hashlib
import io
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

import self_update


class VersionTests(unittest.TestCase):
    def test_parse(self):
        self.assertEqual(self_update.parse_version('v0.3.2'), ((0, 3, 2), True))
        self.assertEqual(self_update.parse_version('0.3.10\n'), ((0, 3, 10), True))
        self.assertEqual(self_update.parse_version('v0.3.2-linux'), ((0, 3, 2), True))
        self.assertEqual(self_update.parse_version('v0.3.2-4-gabc1234'), ((0, 3, 2), False))
        self.assertEqual(self_update.parse_version('v0.3.2-dirty'), ((0, 3, 2), False))
        self.assertEqual(self_update.parse_version('unknown version'), (None, False))

    def test_newer(self):
        self.assertTrue(self_update.is_newer('v0.3.3', 'v0.3.2'))
        self.assertTrue(self_update.is_newer('v0.10.0', 'v0.9.9'))
        self.assertFalse(self_update.is_newer('v0.3.2', 'v0.3.2'))
        self.assertFalse(self_update.is_newer('v0.3.1', 'v0.3.2-4-gabc1234'))
        self.assertTrue(self_update.is_newer('v0.3.2', 'unknown version'))
        self.assertFalse(self_update.is_newer('nightly', 'v0.3.2'))


class AssetTests(unittest.TestCase):
    def asset(self, name, **extra):
        return dict(name=name, browser_download_url='https://example.invalid/' + name, **extra)

    def test_digest_first(self):
        release = {'assets': [self.asset(self_update.ASSET, digest='sha256:' + 'a' * 64),
                              self.asset(self_update.ASSET + '.sha256')]}
        self.assertEqual(self_update.pick_asset(release)[1], ('digest', 'a' * 64))

    def test_sha256_file(self):
        release = {'assets': [self.asset(self_update.ASSET), self.asset(self_update.ASSET + '.sha256')]}
        url, (kind, value) = self_update.pick_asset(release)
        self.assertEqual(kind, 'file')
        self.assertTrue(value.endswith('.sha256'))

    def test_no_hash_no_update(self):
        with self.assertRaises(LookupError):
            self_update.pick_asset({'assets': [self.asset(self_update.ASSET)]})
        with self.assertRaises(LookupError):
            self_update.pick_asset({'assets': []})

    def test_sha256_line(self):
        self.assertEqual(self_update.sha256_text('B' * 64 + '  NHL19Native-windows-x86_64.zip\n'), 'b' * 64)
        with self.assertRaises(ValueError):
            self_update.sha256_text('not a hash')


class ExtractTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def zip(self, members):
        path = self.root / 'a.zip'
        with zipfile.ZipFile(path, 'w') as z:
            for name, data in members.items():
                z.writestr(name, data)
        return path

    def test_extract(self):
        archive = self.zip({'NHL19Native/NHL19.exe': b'exe', 'NHL19Native/bin/sacredfire-game.exe': b'game'})
        folder = self_update.extract(archive, self.root / 'out')
        self.assertEqual((folder / 'NHL19.exe').read_bytes(), b'exe')

    def test_unsafe_member(self):
        archive = self.zip({'NHL19Native/bin/x': b'', '../evil.txt': b'x'})
        with self.assertRaises(ValueError):
            self_update.extract(archive, self.root / 'out')
        self.assertFalse((self.root / 'evil.txt').exists())

    def test_wrong_layout(self):
        with self.assertRaises(ValueError):
            self_update.extract(self.zip({'other/file': b''}), self.root / 'out')


class BatchTests(unittest.TestCase):
    def test_batch(self):
        text = self_update.batch_text(r'C:\T\files\NHL19Native', r'C:\Games\NHL 19', 4242, r'C:\Games\NHL 19\NHL19.exe', r'C:\T\update.log')
        self.assertIn('Wait-Process -Id 4242', text)
        self.assertIn(r'robocopy "C:\T\files\NHL19Native" "C:\Games\NHL 19" /E', text)
        self.assertNotIn('/PURGE', text.upper())
        self.assertNotIn('/MIR', text.upper())
        self.assertIn(r'start "" "C:\Games\NHL 19\NHL19.exe"', text)
        self.assertTrue(text.startswith('@echo off\r\nchcp 65001'))


class CheckTests(unittest.TestCase):
    def run_check(self, release=None, error=None):
        out = io.StringIO()
        with mock.patch.object(self_update, 'latest_release', side_effect=error, return_value=release), \
                contextlib.redirect_stdout(out):
            code = self_update.main(['self_update.py', 'check', 'v0.3.2'])
        return code, dict(line.split('=', 1) for line in out.getvalue().splitlines())

    def test_newer(self):
        code, values = self.run_check({'tag_name': 'v0.3.3', 'html_url': 'https://github.com/x/y/releases/tag/v0.3.3'})
        self.assertEqual(code, 0)
        self.assertEqual(values, {'latest': 'v0.3.3', 'newer': '1', 'page': 'https://github.com/x/y/releases/tag/v0.3.3'})

    def test_same(self):
        self.assertEqual(self.run_check({'tag_name': 'v0.3.2'})[1]['newer'], '0')

    def test_offline(self):
        code, values = self.run_check(error=OSError('no network'))
        self.assertEqual(code, 1)
        self.assertIn('no network', values['error'])


class ApplyTests(unittest.TestCase):
    def test_hash_mismatch_changes_nothing(self):
        release = {'tag_name': 'v0.3.3', 'assets': [dict(name=self_update.ASSET, browser_download_url='u',
                                                         digest='sha256:' + '0' * 64)]}
        out = io.StringIO()
        with mock.patch.object(self_update, 'latest_release', return_value=release), \
                mock.patch.object(self_update, 'download', return_value=hashlib.sha256(b'x').hexdigest()), \
                mock.patch.object(self_update.subprocess, 'Popen') as popen, contextlib.redirect_stdout(out):
            code = self_update.main(['self_update.py', 'apply', 'C:\\Games\\NHL19', '1', 'C:\\Games\\NHL19\\NHL19.exe'])
        self.assertEqual(code, 1)
        self.assertIn('nothing was changed', out.getvalue())
        popen.assert_not_called()


if __name__ == '__main__':
    unittest.main()
