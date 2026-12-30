"""SDK regressions that run without FreeBSD or privileges."""
import importlib.util
from pathlib import Path
import tarfile
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("fba_build", ROOT / "tools/fba-build.py")
sdk = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sdk)


gui_spec = importlib.util.spec_from_file_location("fba_gui", ROOT / "tools/fba-gui.py")
gui = importlib.util.module_from_spec(gui_spec)
gui_spec.loader.exec_module(gui)


class GuiBoundaryTests(unittest.TestCase):
    def test_gui_refuses_root(self):
        with patch.object(gui.os, "geteuid", return_value=0), self.assertRaisesRegex(ValueError, "ordinary"):
            gui.launch("org.r-freebsd.Test")

    def test_gui_rejects_invalid_app_id_before_starting_processes(self):
        with patch.object(gui.os, "geteuid", return_value=1001), self.assertRaisesRegex(ValueError, "Invalid app ID"):
            gui.launch("../../other-command")

    def test_gui_requires_an_existing_desktop(self):
        with patch.object(gui.os, "geteuid", return_value=1001), patch.dict(gui.os.environ, {}, clear=True), self.assertRaisesRegex(ValueError, "X11 desktop"):
            gui.launch("org.r-freebsd.Test")


class BuildTests(unittest.TestCase):
    def test_image_paths_cannot_escape_or_replace_runtime_metadata(self):
        for path in ("../escape", "/absolute", "a/../../escape", "a\\b", "manifest.json",
                     "dev/dri", "dev/dri/renderD128", ".fba-state/file", ".fba-x11", "a\x00b", "."):
            with self.subTest(path=path), self.assertRaises(ValueError):
                sdk.image_path(Path("/image"), path)

    def test_library_aliases_share_one_canonical_object(self):
        with tempfile.TemporaryDirectory() as temp:
            image = Path(temp) / "image"
            canonical = Path("/usr/local/lib/drivers.so")
            sources = [canonical, Path("/usr/local/lib/dri/iris.so"), Path("/usr/local/lib/dri/swrast.so")]
            def copy(source, target):
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(b"ELF fixture")
            with patch.object(sdk.Path, "resolve", return_value=canonical), patch.object(sdk, "copy_file", side_effect=copy) as copier:
                sdk.copy_libraries(image, sources)
            self.assertEqual(copier.call_count, 1)
            self.assertEqual((image / "usr/local/lib/dri/iris.so").readlink(), Path("../drivers.so"))
            self.assertEqual((image / "usr/local/lib/dri/swrast.so").read_bytes(), b"ELF fixture")

    def test_unresolved_library_fails_closed(self):
        result = type("Result", (), {"returncode": 0, "stdout": "libmissing.so => not found", "stderr": ""})()
        with patch.object(sdk.subprocess, "run", return_value=result), self.assertRaises(ValueError):
            sdk.dependencies(Path("/app"))

    def test_archive_preserves_layout_and_is_repeatable(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            image = root / "image"
            (image / "app").mkdir(parents=True)
            (image / "app/program").write_bytes(b"compiled fixture")
            (image / "app/program").chmod(0o755)
            (image / "socket").symlink_to("/.fba-x11")
            a, b = root / "a.fba", root / "b.fba"
            sdk.write_archive(image, a)
            sdk.write_archive(image, b)
            self.assertEqual(a.read_bytes(), b.read_bytes())
            with tarfile.open(a) as archive:
                self.assertEqual(archive.extractfile("app/program").read(), b"compiled fixture")
                self.assertEqual(archive.getmember("app/program").mode, 0o755)
                self.assertEqual(archive.getmember("socket").linkname, "/.fba-x11")
                self.assertEqual(archive.getmember("app/program").uid, 0)

    def test_duplicate_destination_does_not_overwrite_input(self):
        with tempfile.TemporaryDirectory() as temp:
            source, target = Path(temp) / "source", Path(temp) / "target"
            source.write_text("new")
            target.write_text("kept")
            with self.assertRaises(ValueError):
                sdk.copy_file(source, target)
            self.assertEqual(target.read_text(), "kept")


if __name__ == "__main__":
    unittest.main(verbosity=2)
