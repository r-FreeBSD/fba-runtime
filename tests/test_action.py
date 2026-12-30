"""Action input boundaries and real SDK staging; native VM build is separately qualified."""
import importlib.util
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location('fba_action', ROOT / 'tools/fba-action.py')
action = importlib.util.module_from_spec(spec)
spec.loader.exec_module(action)


class ActionTests(unittest.TestCase):
    def test_recipe_and_package_and_library_inputs(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / 'fba.json').write_text('{}')
            good = action.inputs(root, 'fba.json', 'go zig015 openjdk21 libobjc2',
                                 '/usr/local/openjdk21/lib/server:/usr/local/openjdk21/lib')
            self.assertEqual(good['packages'], ['go', 'zig015', 'openjdk21', 'libobjc2'])
            for names in ('-y', 'go;id', 'go\n--yes', 'lang/go', 'https://example.com/pkg'):
                with self.subTest(packages=names), self.assertRaises(ValueError):
                    action.inputs(root, 'fba.json', names, '')
            for library in ('/etc', '../lib', '/usr/local/../etc', '/usr/local/lib\n'):
                with self.subTest(library=library), self.assertRaises(ValueError):
                    action.inputs(root, 'fba.json', '', library)
            outside = root.parent / (root.name + '-outside')
            outside.write_text('{}')
            try:
                (root / 'alias.json').symlink_to(outside)
                for recipe in ('../escape', '/absolute', 'alias.json'):
                    with self.subTest(recipe=recipe), self.assertRaises(ValueError):
                        action.inputs(root, recipe, '', '')
            finally: outside.unlink()

    def test_local_action_staging_does_not_recurse_or_overwrite_existing_paths(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / 'tools').mkdir()
            (root / 'tools/fba-action.py').write_text('trusted SDK fixture')
            (root / 'fba.json').write_text('{}')
            with patch.object(action, 'SDK', root), patch.object(action.shutil, 'which', return_value=None), patch.dict(os.environ, {'FBA_INPUT_RECIPE': 'fba.json',
                    'FBA_INPUT_PACKAGES': 'go', 'FBA_INPUT_LIBRARY_PATH': ''}):
                action.stage(root)
                staged = root / action.STAGED
                self.assertEqual((staged / 'tools/fba-action.py').read_text(), 'trusted SDK fixture')
                self.assertFalse((staged / action.STAGED).exists())
                self.assertEqual(json.loads((staged / 'action-config.json').read_text())['packages'], ['go'])
                with self.assertRaises(ValueError): action.stage(root)

    def test_staging_refuses_output_symlink(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / 'fba.json').write_text('{}')
            (root / action.OUTPUT).symlink_to(root.parent, target_is_directory=True)
            with patch.dict(os.environ, {'FBA_INPUT_RECIPE': 'fba.json', 'FBA_INPUT_PACKAGES': '', 'FBA_INPUT_LIBRARY_PATH': ''}):
                with self.assertRaises(ValueError): action.stage(root)
            self.assertFalse((root / action.STAGED).exists())


if __name__ == '__main__': unittest.main(verbosity=2)
