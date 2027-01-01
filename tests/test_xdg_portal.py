"""Exercise the FileChooser request protocol against a real private D-Bus daemon."""
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from urllib.parse import urlparse, unquote

try:
    from gi.repository import Gio, GLib
except ImportError:
    Gio = GLib = None

ROOT = Path(__file__).resolve().parents[1]


def load(filename):
    spec = importlib.util.spec_from_file_location(filename, ROOT / "tools" / filename)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def desktop_fixture(session):
    portal = load("fba-xdg-portal.py")
    upstream = portal.connect(f"unix:path={session / 'host-bus'}")

    def notify(_connection, _sender, _path, _interface, method, _parameters, invocation):
        if method == "GetCapabilities":
            invocation.return_value(GLib.Variant("(as)", (["body"],)))
        else:
            invocation.return_dbus_error("org.freedesktop.DBus.Error.AccessDenied", "Fixture policy")

    def status(_connection, _sender, _path, _interface, _property):
        return GLib.Variant("b", True)

    upstream.register_object("/org/freedesktop/Notifications", portal.NOTIFY_INTERFACE, notify)
    upstream.register_object("/org/a11y/bus", portal.A11Y_INTERFACE, None, status)
    portal.own(upstream, portal.NOTIFICATIONS)
    portal.own(upstream, portal.A11Y)
    portal.own(upstream, "org.freedesktop.secrets")
    (session / "host-ready").touch()
    GLib.MainLoop().run()


def fixture(session):
    portal = load("fba-xdg-portal.py")

    def choose(options, complete):
        def respond():
            paths = [session / "source.txt"]
            if options.get("multiple"):
                paths.append(session / "source two.txt")
            if options.get("filters"):
                paths = []
            complete(paths)
            return False
        timer = GLib.timeout_add(250, respond)
        return lambda: GLib.source_remove(timer)

    class Appearance:
        def get_property(self, name):
            return name == "gtk-application-prefer-dark-theme"

        def connect(self, *_args):
            pass

    connection = portal.connect(f"unix:path={session / 'xdg-bus'}")
    portal.register_settings(connection, Appearance())
    service = portal.FileChooser(connection, session, choose)
    portal.forward_desktop(connection, portal.connect(f"unix:path={session / 'host-bus'}"), True, True)
    (session / "ready").touch()
    GLib.MainLoop().run()
    os.close(service.documents)


@unittest.skipUnless(Gio is not None and shutil.which("dbus-daemon"), "requires Gio and dbus-daemon")
class FileChooserTests(unittest.TestCase):
    def setUp(self):
        path = tempfile.TemporaryDirectory(prefix="fba-xdg-")
        self.addCleanup(path.cleanup)
        self.session = Path(path.name)
        self.portal = load("fba-xdg-portal.py")
        gui = load("fba-gui.py")
        config = self.session / "config"
        socket = self.session / "xdg-bus"
        config.write_text(gui.private_bus_config(socket))
        (self.session / "documents").mkdir()
        (self.session / "source.txt").write_text("approved document")
        (self.session / "source two.txt").write_text("another document")
        host = self.session / "host-bus"
        host_config = self.session / "host-config"
        host_config.write_text(gui.private_bus_config(host).replace(
            '<allow own="org.a11y.Bus" />', '<allow own="org.a11y.Bus" /><allow own="org.freedesktop.secrets" />'))
        self.launch(["dbus-daemon", "--nofork", "--config-file=" + str(host_config)], host)
        self.launch([sys.executable, __file__, "--desktop-fixture", str(self.session)], self.session / "host-ready")
        self.launch(["dbus-daemon", "--nofork", "--config-file=" + str(config)], socket)
        self.launch([sys.executable, __file__, "--fixture", str(self.session)], self.session / "ready")
        self.address = f"unix:path={socket}"
        self.client = self.portal.connect(self.address)
        self.addCleanup(self.client.close_sync, None)

    def launch(self, args, ready):
        process = subprocess.Popen(args, stderr=subprocess.PIPE)
        self.addCleanup(process.stderr.close)
        self.addCleanup(self.stop, process)
        deadline = time.monotonic() + 5
        while not ready.exists():
            if process.poll() is not None:
                self.fail(process.stderr.read().decode())
            self.assertLess(time.monotonic(), deadline, f"Timed out starting {args[0]}")
            time.sleep(0.02)

    @staticmethod
    def stop(process):
        if process.poll() is None:
            process.terminate()
            process.wait(timeout=5)

    def begin(self, method, token, options=None):
        sender = self.client.get_unique_name()[1:].replace(".", "_")
        path = f"{self.portal.OBJECT}/request/{sender}/{token}"
        replies = []
        subscription = self.client.signal_subscribe(
            self.portal.BUS, self.portal.REQUEST, "Response", path, None,
            Gio.DBusSignalFlags.NONE, lambda *args: replies.append(args[-1].unpack()))
        self.addCleanup(self.client.signal_unsubscribe, subscription)
        reply = self.client.call_sync(
            self.portal.BUS, self.portal.OBJECT, self.portal.CHOOSER, method,
            GLib.Variant("(ssa{sv})", ("", "", {"handle_token": GLib.Variant("s", token), **(options or {})})),
            GLib.VariantType.new("(o)"), Gio.DBusCallFlags.NONE, 2000, None)
        self.assertEqual(reply.unpack(), (path,))
        return path, replies

    def wait(self, replies, stop_after=3):
        deadline = time.monotonic() + stop_after
        context = GLib.MainContext.default()
        while not replies and time.monotonic() < deadline:
            while context.pending():
                context.iteration(False)
            time.sleep(0.01)
        return replies

    def test_stock_app_can_register_its_name_on_the_private_bus(self):
        self.portal.own(self.client, "org.xfce.mousepad")
        with self.assertRaises(GLib.Error):
            self.portal.own(self.client, "org.freedesktop.secrets")
        with self.assertRaisesRegex(RuntimeError, "name is unavailable"):
            self.portal.own(self.client, self.portal.BUS)

    def test_standard_open_returns_only_session_uris(self):
        _, replies = self.begin("OpenFile", "two_files", {"multiple": GLib.Variant("b", True)})
        self.assertTrue(self.wait(replies))
        code, results = replies[0]
        self.assertEqual(code, 0)
        uris = [unquote(urlparse(uri).path) for uri in results["uris"]]
        paths = [self.session / Path(uri).relative_to("/.fba-session") for uri in uris]
        self.assertEqual([path.read_text() for path in paths], ["approved document", "another document"])
        self.assertTrue(all(path.stat().st_mode & 0o777 == 0o400 for path in paths))

    def test_save_directory_and_writable_requests_fail_closed(self):
        for i, method, options in ((1, "SaveFile", {}), (2, "OpenFile", {"directory": GLib.Variant("b", True)}),
                                   (3, "OpenFile", {"writable": GLib.Variant("b", True)})):
            _, replies = self.begin(method, f"blocked_{i}", options)
            self.assertEqual(self.wait(replies), [(2, {})])
        self.assertEqual(list((self.session / "documents").iterdir()), [])

    def test_save_grant_and_writable_open_validate_the_approved_file(self):
        store = self.session / "grants"
        store.mkdir(mode=0o700)
        saved = self.session / "new.txt"
        uri = self.portal.grant_document(store, saved, save=True)
        self.assertTrue(uri.startswith("file:///.fba-documents/"))
        self.assertFalse(saved.exists())
        with self.assertRaisesRegex(ValueError, "runtime files"):
            self.portal.grant_document(store, store / "forged-record", save=True)
        selected = self.session / "source.txt"
        uri = self.portal.grant_document(store, selected, save=False)
        self.assertTrue(uri.endswith("/source.txt"))
        linked = self.session / "linked.txt"
        linked.symlink_to(selected)
        with self.assertRaises(OSError):
            self.portal.grant_document(store, linked, save=False)
        hardlink = self.session / "hard.txt"
        os.link(selected, hardlink)
        with self.assertRaisesRegex(ValueError, "regular file"):
            self.portal.grant_document(store, selected, save=False)

    def test_close_is_sender_scoped_and_suppresses_response(self):
        path, replies = self.begin("OpenFile", "cancelled")
        second = self.portal.connect(self.address)
        self.addCleanup(second.close_sync, None)

        def close(client):
            return client.call_sync(self.portal.BUS, path, self.portal.REQUEST, "Close", None, None,
                                    Gio.DBusCallFlags.NONE, 2000, None)
        with self.assertRaisesRegex(GLib.Error, "AccessDenied"):
            close(second)
        close(self.client)
        self.assertEqual(self.wait(replies, stop_after=0.4), [])
        self.assertEqual(list((self.session / "documents").iterdir()), [])

    def test_cancel_and_oversized_document(self):
        filters = GLib.Variant("a(sa(us))", [("Cancel fixture", [(0, "*.txt")])])
        _, replies = self.begin("OpenFile", "cancel", {"filters": filters})
        self.assertEqual(self.wait(replies), [(1, {})])
        with (self.session / "source.txt").open("r+b") as source:
            source.truncate(self.portal.LIMIT + 1)
        _, replies = self.begin("OpenFile", "too_large")
        self.assertEqual(self.wait(replies), [(2, {})])
        self.assertEqual(list((self.session / "documents").iterdir()), [])

    def test_settings_exposes_only_standard_appearance_keys(self):
        def read(method, parameters):
            return self.client.call_sync(self.portal.BUS, self.portal.OBJECT, self.portal.SETTINGS,
                                         method, parameters, None, Gio.DBusCallFlags.NONE, 3000, None)
        appearance = self.portal.APPEARANCE
        self.assertEqual(read("ReadOne", GLib.Variant("(ss)", (appearance, "color-scheme"))).unpack(), (1,))
        self.assertEqual(read("ReadAll", GLib.Variant("(as)", (["org.freedesktop.*"],))).unpack(),
                         ({appearance: {"color-scheme": 1, "reduced-motion": 1}},))
        with self.assertRaisesRegex(GLib.Error, "NotFound"):
            read("ReadOne", GLib.Variant("(ss)", ("org.example.private", "password")))

    def test_app_bus_preserves_filtered_notification_and_accessibility_calls(self):
        call = self.client.call_sync
        flags = Gio.DBusCallFlags.NONE
        result = call(self.portal.NOTIFICATIONS, "/org/freedesktop/Notifications", self.portal.NOTIFICATIONS,
                      "GetCapabilities", None, None, flags, 3000, None)
        self.assertEqual(result.unpack(), (["body"],))
        status = "/org/a11y/bus"
        prop = "org.freedesktop.DBus.Properties"
        result = call(self.portal.A11Y, status, prop, "Get",
                      GLib.Variant("(ss)", ("org.a11y.Status", "ScreenReaderEnabled")), None, flags, 3000, None)
        self.assertEqual(result.unpack(), (True,))
        with self.assertRaises(GLib.Error):
            call(self.portal.A11Y, status, prop, "Set",
                 GLib.Variant("(ssv)", ("org.a11y.Status", "ScreenReaderEnabled", GLib.Variant("b", False))),
                 None, flags, 3000, None)
        result = call("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                      "NameHasOwner", GLib.Variant("(s)", ("org.freedesktop.secrets",)), None, flags, 3000, None)
        self.assertEqual(result.unpack(), (False,))



if __name__ == "__main__":
    if sys.argv[1:2] == ["--fixture"]:
        fixture(Path(sys.argv[2]))
    elif sys.argv[1:2] == ["--desktop-fixture"]:
        desktop_fixture(Path(sys.argv[2]))
    else:
        unittest.main()
