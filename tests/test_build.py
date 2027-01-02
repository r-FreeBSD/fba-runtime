"""SDK regressions that run without FreeBSD or privileges."""
import importlib.util
import json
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
    def test_broker_failure_reaches_desktop_launcher(self):
        import os
        from unittest.mock import Mock

        read_fd, write_fd = os.pipe()
        with os.fdopen(write_fd, "wb") as marker:
            marker.write(b"FBA_NETWORK_FAILED\n")
        with os.fdopen(read_fd, "rb") as control:
            helper = Mock(stdout=control, returncode=os.EX_UNAVAILABLE)
            helper.wait.return_value = os.EX_UNAVAILABLE
            with self.assertRaisesRegex(RuntimeError, "Internet service closed unexpectedly"):
                gui.wait_for_app(helper, [], None, None)

    def test_gui_refuses_root(self):
        with patch.object(gui.os, "geteuid", return_value=0), self.assertRaisesRegex(ValueError, "ordinary"):
            gui.launch("org.r-freebsd.Test")

    def test_gui_rejects_invalid_app_id_before_starting_processes(self):
        with patch.object(gui.os, "geteuid", return_value=1001), self.assertRaisesRegex(ValueError, "Invalid app ID"):
            gui.launch("../../other-command")

    def test_gui_requires_an_existing_desktop(self):
        with patch.object(gui.os, "geteuid", return_value=1001), patch.dict(gui.os.environ, {}, clear=True), self.assertRaisesRegex(ValueError, "desktop"):
            gui.launch("org.r-freebsd.Test")


class DesktopPolicyTests(unittest.TestCase):
    def test_render_nodes_follow_only_their_own_drm_alias(self):
        with tempfile.TemporaryDirectory() as work:
            dev = Path(work)
            (dev / "dri").mkdir()
            (dev / "drm").mkdir()
            (dev / "drm/0").touch()
            node = dev / "dri/renderD128"
            self.assertFalse(gui.has_render_node(dev))
            node.symlink_to("../drm/128")
            self.assertFalse(gui.has_render_node(dev))
            (dev / "drm/128").touch()
            self.assertTrue(gui.has_render_node(dev))
            node.unlink()
            node.symlink_to("../drm/0")
            self.assertFalse(gui.has_render_node(dev))
            node.unlink()
            node.touch()
            self.assertTrue(gui.has_render_node(dev))

    def test_policy_comes_from_the_authorized_helper_and_is_strictly_typed(self):
        import io, json
        policy = {"id": "org.r-freebsd.Test", "uid": gui.os.getuid(),
                  **{key: False for key in ("wayland", "gpu", "file_open", "file_save", "notifications", "accessibility")}}
        helper = type("Helper", (), {"stdout": io.BytesIO(b"FBA_SESSION " + json.dumps(policy).encode() + b"\n")})()
        selector = type("Selector", (), {"register": lambda *_: None, "select": lambda *_, **kw: [True],
                                        "__enter__": lambda self: self, "__exit__": lambda *_: None})()
        with patch.object(gui.selectors, "DefaultSelector", return_value=selector):
            self.assertFalse(gui.session_config(helper, policy["id"])["wayland"])
            policy["gpu"] = 1
            helper.stdout = io.BytesIO(b"FBA_SESSION " + json.dumps(policy).encode() + b"\n")
            with self.assertRaises(ValueError):
                gui.session_config(helper, policy["id"])
            policy["gpu"] = True
            policy["file_save"] = "yes"
            helper.stdout = io.BytesIO(b"FBA_SESSION " + json.dumps(policy).encode() + b"\n")
            with self.assertRaises(ValueError):
                gui.session_config(helper, policy["id"])
            del policy["file_save"]
            helper.stdout = io.BytesIO(b"FBA_SESSION " + json.dumps(policy).encode() + b"\n")
            with self.assertRaises(ValueError):
                gui.session_config(helper, policy["id"])
            policy["file_save"] = False
            helper.stdout = io.BytesIO(b"FBA_SESSION " + json.dumps(policy).encode() + b"\n")
            with self.assertRaises(ValueError):
                gui.session_config(helper, "org.r-freebsd.Other")

    def test_bus_addresses_are_local_and_single(self):
        self.assertEqual(gui.local_bus("unix:path=/tmp/user-bus"), "unix:path=/tmp/user-bus")
        for address in (None, "tcp:host=localhost,port=1234", "unix:abstract=test", "unix:path=/bus;tcp:host=x", "unix:path=/bus\n"):
            with self.subTest(address=address), self.assertRaises(ValueError):
                gui.local_bus(address)

    def test_notifications_and_accessibility_never_grant_a_broad_bus(self):
        normal = gui.bus_rules()
        self.assertTrue(normal)
        self.assertFalse(any(rule.startswith(("--talk", "--own", "--sloppy")) for rule in normal))
        self.assertTrue(all("org.freedesktop.Notifications" in rule for rule in normal))
        self.assertEqual(gui.bus_rules(notifications=False), [])
        accessibility = gui.bus_rules(accessibility=True)
        self.assertFalse(any(rule.startswith(("--talk", "--own")) for rule in accessibility))
        self.assertTrue(any("Socket.Embed@" in rule for rule in accessibility))
        self.assertFalse(any("GetChildren" in rule or "RegisterKeystrokeListener" in rule for rule in accessibility))


class BuildTests(unittest.TestCase):
    def test_directory_resources_keep_layout_and_internal_file_aliases(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "runtime/lib").mkdir(parents=True)
            (root / "runtime/lib/data").write_text("runtime data")
            (root / "runtime/alias").symlink_to("lib/data")
            files = sdk.resource_files(root, [{"source": "runtime", "target": "app/runtime"}])
            self.assertEqual([target for source, target in files], ["app/runtime/alias", "app/runtime/lib/data"])
            self.assertEqual([source.read_text() for source, target in files], ["runtime data"] * 2)

    def test_directory_resources_reject_escaping_and_directory_aliases_and_special_files(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "runtime").mkdir()
            (root / "outside").write_text("host secret fixture")
            alias = root / "runtime/alias"
            for target in ("../outside", "../runtime"):
                alias.symlink_to(target)
                with self.assertRaises(ValueError):
                    sdk.resource_files(root, [{"source": "runtime", "target": "app/runtime"}])
                alias.unlink()
            import os
            os.mkfifo(alias)
            with self.assertRaises(ValueError):
                sdk.resource_files(root, [{"source": "runtime", "target": "app/runtime"}])

    def test_empty_directory_cannot_hide_an_invalid_resource_target(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "empty").mkdir()
            for target in ("../escape", "manifest.json", "dev/dri", "/absolute"):
                with self.subTest(target=target), self.assertRaises(ValueError):
                    sdk.resource_files(root, [{"source": "empty", "target": target}])

    def test_image_paths_cannot_escape_or_replace_runtime_metadata(self):
        for path in ("../escape", "/absolute", "a/../../escape", "a\\b", "manifest.json",
                     "dev/dri", "dev/dri/renderD128", "dev/dsp0", "dev/video0", ".fba-state/file", ".fba-x11", "a\x00b", "."):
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

    def test_installed_package_cannot_bundle_a_binary_it_does_not_own(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            binary = root / "unrelated"
            binary.write_bytes(b"\x7fELF")
            recipe = root / "fba.json"
            recipe.write_text(json.dumps({
                "app": {"id": "org.r-freebsd.Test", "command": "/app/test"},
                "build": {"package": "editor", "binary": str(binary)},
            }))
            with (patch.object(sdk.platform, "system", return_value="FreeBSD"),
                  patch.object(sdk.os, "geteuid", return_value=1001),
                  patch.object(sdk.subprocess, "check_output", return_value="editor-1\n"),
                  patch.object(sdk.subprocess, "run", return_value=sdk.subprocess.CompletedProcess(
                      ["pkg", "which"], 0, "other-1\n")),
                  self.assertRaisesRegex(ValueError, "not owned by the installed package editor")):
                sdk.build(recipe)

    def test_unresolved_library_fails_closed(self):
        result = type("Result", (), {"returncode": 0, "stdout": "libmissing.so => not found", "stderr": ""})()
        with patch.object(sdk.subprocess, "run", return_value=result), self.assertRaises(ValueError):
            sdk.dependencies(Path("/app"))

    def test_freebsd_static_elf_diagnostics_are_accepted_but_other_errors_are_not(self):
        for message in ("not a dynamic executable", "not a dynamic ELF executable"):
            result = type("Result", (), {"returncode": 1, "stdout": "", "stderr": message})()
            with patch.object(sdk.subprocess, "run", return_value=result):
                self.assertEqual(sdk.dependencies(Path("/app")), [])
        result = type("Result", (), {"returncode": 1, "stdout": "", "stderr": "Permission denied"})()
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
