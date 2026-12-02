from paths import ROOT
import contextlib
import io
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import merge_update


class MergeUpdateTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def folder(self, name, files):
        path = self.root / name
        for rel, data in files.items():
            (path / rel).parent.mkdir(parents=True, exist_ok=True)
            (path / rel).write_bytes(data)
        return path

    def test_patch_suffix(self):
        base = self.folder('CUSA11126', {'eboot.bin': b'base'})
        update = self.folder('CUSA11126-patch', {'eboot.bin': b'update'})
        self.assertEqual(merge_update.split(base), (base, update))
        self.assertEqual(merge_update.split(update), (base, update))

    def test_release_names(self):
        # EU dumps under their release names: the base game (V0100) and the 1.60 backport update.
        base = self.folder('EP0006-CUSA11116_00-NHLICEHOCKEY2019-A0100-V0100_CZAR',
                           {'eboot.bin': b'base', 'databigs/game_60.big': b'data'})
        update = self.folder('EP0006-BACKPORT_5.05_CUSA11116_00-NHLICEHOCKEY2019-A0100-V0160_CZAR',
                             {'eboot.bin': b'update'})
        self.folder('EP0006-CUSA99999_00-OTHERGAME-A0100-V0200_CZAR', {'eboot.bin': b'other'})
        self.assertEqual(merge_update.split(base), (base, update))
        self.assertEqual(merge_update.split(update), (base, update))
        merged = merge_update.merge(base, update)
        self.assertEqual(merged.name, base.name + '-merged')
        self.assertEqual((merged / 'eboot.bin').read_bytes(), b'update')
        self.assertEqual((merged / 'databigs/game_60.big').read_bytes(), b'data')
        self.assertEqual(merge_update.split(merged), (merged, None))  # the merged folder is played as is
        self.assertEqual(merge_update.split(base), (base, update))  # not mistaken for a release

    def test_release_name_alone(self):
        game = self.folder('EP0006-CUSA11116_00-NHLICEHOCKEY2019-A0160-V0100_CZAR', {'eboot.bin': b'game'})
        self.assertEqual(merge_update.split(game), (game, None))

    def run_main(self, *args):
        out = io.StringIO()
        with mock.patch('sys.argv', ['merge_update.py', *map(str, args)]), contextlib.redirect_stdout(out), \
                contextlib.redirect_stderr(io.StringIO()):
            merge_update.main()
        return out.getvalue().strip()

    def test_update_folder_chosen(self):
        # The launcher's "Update folder": an update dumped somewhere else than beside the game.
        base = self.folder('games/NHL 19', {'eboot.bin': b'base', 'data.big': b'data'})
        update = self.folder('downloads/the update', {'eboot.bin': b'update'})
        merged = Path(self.run_main(base, update))
        self.assertEqual(merged, base.with_name('NHL 19-merged'))
        self.assertEqual((merged / 'eboot.bin').read_bytes(), b'update')
        self.assertEqual((merged / 'data.big').read_bytes(), b'data')
        self.assertEqual(self.run_main(base, ''), str(base))  # empty: found beside it (none here)
        self.assertEqual(self.run_main(base, base), str(base))
        with self.assertRaises(SystemExit):
            self.run_main(base, self.root / 'nowhere')


if __name__ == '__main__':
    unittest.main()
