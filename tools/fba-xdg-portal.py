#!/usr/bin/env python3
"""App-scoped XDG FileChooser service on FBA's private session bus."""
import argparse
import os
from pathlib import Path
import re
import runpy
import secrets
import sys

from gi.repository import Gio, GLib

BUS = "org.freedesktop.portal.Desktop"
OBJECT = "/org/freedesktop/portal/desktop"
CHOOSER = "org.freedesktop.portal.FileChooser"
NOTIFICATIONS = "org.freedesktop.Notifications"
A11Y = "org.a11y.Bus"
PROPERTIES = "org.freedesktop.DBus.Properties"
REQUEST = "org.freedesktop.portal.Request"
LIMIT = 64 * 1024 * 1024
MAX_FILES = 16
DIRECTORY = os.O_RDONLY | os.O_DIRECTORY | os.O_CLOEXEC | os.O_NOFOLLOW
selected_file = runpy.run_path(str(Path(__file__).with_name("fba-portal.py")))["selected_file"]

FILE_INTERFACE = Gio.DBusNodeInfo.new_for_xml(f"""<node>
  <interface name="{CHOOSER}">
    <method name="OpenFile"><arg type="s" direction="in"/><arg type="s" direction="in"/>
      <arg type="a{{sv}}" direction="in"/><arg type="o" direction="out"/></method>
    <method name="SaveFile"><arg type="s" direction="in"/><arg type="s" direction="in"/>
      <arg type="a{{sv}}" direction="in"/><arg type="o" direction="out"/></method>
    <property name="version" type="u" access="read"/>
  </interface>
</node>""").interfaces[0]
REQUEST_INTERFACE = Gio.DBusNodeInfo.new_for_xml(f"""<node><interface name="{REQUEST}">
  <method name="Close"/><signal name="Response"><arg type="u"/><arg type="a{{sv}}"/></signal>
</interface></node>""").interfaces[0]

SETTINGS = "org.freedesktop.portal.Settings"
APPEARANCE = "org.freedesktop.appearance"
SETTINGS_INTERFACE = Gio.DBusNodeInfo.new_for_xml(f"""<node><interface name="{SETTINGS}">
    <method name="ReadAll"><arg type="as" direction="in"/><arg type="a{{sa{{sv}}}}" direction="out"/></method>
    <method name="Read"><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="out"/></method>
    <method name="ReadOne"><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="out"/></method>
    <signal name="SettingChanged"><arg type="s"/><arg type="s"/><arg type="v"/></signal>
    <property name="version" type="u" access="read"/>
</interface></node>""").interfaces[0]

NOTIFY_INTERFACE = Gio.DBusNodeInfo.new_for_xml("""<node>
  <interface name="org.freedesktop.Notifications">
    <method name="Notify"><arg type="s" direction="in"/><arg type="u" direction="in"/>
      <arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="s" direction="in"/>
      <arg type="as" direction="in"/><arg type="a{sv}" direction="in"/><arg type="i" direction="in"/>
      <arg type="u" direction="out"/></method>
    <method name="CloseNotification"><arg type="u" direction="in"/></method>
    <method name="GetCapabilities"><arg type="as" direction="out"/></method>
    <method name="GetServerInformation"><arg type="s" direction="out"/><arg type="s" direction="out"/>
      <arg type="s" direction="out"/><arg type="s" direction="out"/></method>
    <signal name="NotificationClosed"><arg type="u"/><arg type="u"/></signal>
    <signal name="ActionInvoked"><arg type="u"/><arg type="s"/></signal>
  </interface>
</node>""").interfaces[0]
A11Y_INTERFACE = Gio.DBusNodeInfo.new_for_xml("""<node>
  <interface name="org.a11y.Status">
    <property name="IsEnabled" type="b" access="read"/>
    <property name="ScreenReaderEnabled" type="b" access="read"/>
  </interface>
</node>""").interfaces[0]


def connect(address):
    return Gio.DBusConnection.new_for_address_sync(
        address, Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT |
        Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION, None, None)


def own(connection, name):
    reply = connection.call_sync("org.freedesktop.DBus", "/org/freedesktop/DBus",
                                 "org.freedesktop.DBus", "RequestName",
                                 GLib.Variant("(su)", (name, 4)), GLib.VariantType.new("(u)"),
                                 Gio.DBusCallFlags.NONE, 3000, None)
    if reply.unpack() != (1,):
        raise RuntimeError("Private bus service name is unavailable")


def register_settings(connection, gtk_settings):
    properties = {"color-scheme": "gtk-application-prefer-dark-theme",
                  "reduced-motion": "gtk-enable-animations"}

    def read(key):
        enabled = gtk_settings.get_property(properties[key])
        return GLib.Variant("u", int(enabled if key == "color-scheme" else not enabled))

    def call(_connection, _sender, _path, _interface, method, parameters, invocation):
        if method == "ReadAll":
            namespaces, = parameters.unpack()
            matched = not namespaces or any(
                not name or name == APPEARANCE or
                (name.endswith(".*") and APPEARANCE.startswith(name[:-1])) for name in namespaces)
            values = {APPEARANCE: {key: read(key) for key in properties}} if matched else {}
            invocation.return_value(GLib.Variant("(a{sa{sv}})", (values,)))
            return
        namespace, key = parameters.unpack()
        if namespace != APPEARANCE or key not in properties:
            invocation.return_dbus_error("org.freedesktop.portal.Error.NotFound", "Unknown appearance setting")
            return
        value = read(key)
        if method == "Read":
            value = GLib.Variant("v", value)
        invocation.return_value(GLib.Variant("(v)", (value,)))

    def changed(_settings, _property, key):
        connection.emit_signal(None, OBJECT, SETTINGS, "SettingChanged",
                               GLib.Variant("(ssv)", (APPEARANCE, key, read(key))))

    connection.register_object(OBJECT, SETTINGS_INTERFACE, call, lambda *_args: GLib.Variant("u", 2))
    for key, prop in properties.items():
        gtk_settings.connect("notify::" + prop, changed, key)


def forward_desktop(connection, upstream, notifications, accessibility):
    """Expose only services already permitted by the existing host-bus proxy."""
    if notifications:
        notify_path = "/org/freedesktop/Notifications"

        def call(_connection, _sender, _path, interface, method, parameters, invocation):
            def finished(source, result):
                try:
                    invocation.return_value(source.call_finish(result))
                except GLib.Error as error:
                    invocation.return_gerror(error)

            upstream.call(NOTIFICATIONS, notify_path, interface, method, parameters, None,
                          Gio.DBusCallFlags.NONE, 3000, None, finished)

        def notice_signal(_upstream, _sender, _path, interface, member, parameters):
            connection.emit_signal(None, notify_path, interface, member, parameters)

        connection.register_object(notify_path, NOTIFY_INTERFACE, call)
        for member in ("NotificationClosed", "ActionInvoked"):
            upstream.signal_subscribe(NOTIFICATIONS, NOTIFICATIONS, member, notify_path, None,
                                      Gio.DBusSignalFlags.NONE, notice_signal)
        own(connection, NOTIFICATIONS)
    if accessibility:
        path = "/org/a11y/bus"

        def status(_connection, _sender, _path, interface, name):
            reply = upstream.call_sync(A11Y, path, PROPERTIES, "Get",
                                       GLib.Variant("(ss)", (interface, name)), GLib.VariantType.new("(v)"),
                                       Gio.DBusCallFlags.NONE, 1000, None)
            return reply.get_child_value(0).get_variant()

        def status_signal(_upstream, _sender, _path, interface, member, parameters):
            connection.emit_signal(None, path, interface, member, parameters)

        connection.register_object(path, A11Y_INTERFACE, None, status)
        upstream.signal_subscribe(A11Y, PROPERTIES, "PropertiesChanged", path, None,
                                  Gio.DBusSignalFlags.NONE, status_signal)
        own(connection, A11Y)


class FileChooser:
    def __init__(self, connection, session, choose):
        self.connection = connection
        self.choose = choose
        self.remaining = LIMIT
        self.files = 0
        self.request = None
        self.documents = os.open(session / "documents", DIRECTORY)
        connection.register_object(OBJECT, FILE_INTERFACE, self.open, self.property)
        connection.signal_subscribe("org.freedesktop.DBus", "org.freedesktop.DBus",
                                    "NameOwnerChanged", "/org/freedesktop/DBus", None,
                                    Gio.DBusSignalFlags.NONE, self.owner_changed)
        own(connection, BUS)

    def property(self, _connection, _sender, _path, _interface, _name):
        return GLib.Variant("u", 2)

    def open(self, _connection, sender, _path, _interface, method, parameters, invocation):
        options = {}
        vardict = parameters.get_child_value(2)
        for key, signature in (("handle_token", "s"), ("directory", "b"), ("writable", "b"),
                               ("multiple", "b"), ("filters", "a(sa(us))")):
            value = vardict.lookup_value(key, None)
            if value is not None:
                if value.get_type_string() != signature:
                    invocation.return_dbus_error("org.freedesktop.DBus.Error.InvalidArgs",
                                                 "Invalid file chooser option")
                    return
                options[key] = value.unpack()
        token = options.get("handle_token", secrets.token_hex(16))
        if not isinstance(token, str) or not re.fullmatch(r"[A-Za-z0-9_]{1,128}", token):
            invocation.return_dbus_error("org.freedesktop.DBus.Error.InvalidArgs", "Invalid request token")
            return
        if self.request is not None:
            invocation.return_dbus_error("org.freedesktop.DBus.Error.LimitsExceeded",
                                         "An FBA file chooser is already open")
            return
        path = f"{OBJECT}/request/{sender[1:].replace('.', '_')}/{token}"
        registration = self.connection.register_object(path, REQUEST_INTERFACE, self.close)
        self.request = (sender, path, registration, None)
        invocation.return_value(GLib.Variant("(o)", (path,)))
        if method != "OpenFile" or options.get("directory") or options.get("writable"):
            GLib.idle_add(self.finish, path, 2)
            return
        try:
            cancel = self.choose(options, lambda files: self.finish(path, 0 if files else 1, files))
            self.request = (sender, path, registration, cancel)
        except (OSError, ValueError, GLib.Error):
            GLib.idle_add(self.finish, path, 2)

    def close(self, _connection, sender, path, _interface, _method, _parameters, invocation):
        if self.request is None or self.request[:2] != (sender, path):
            invocation.return_dbus_error("org.freedesktop.DBus.Error.AccessDenied", "Request belongs to another client")
            return
        self.finish(path)
        invocation.return_value(None)

    def owner_changed(self, _connection, _sender, _path, _interface, _signal, parameters):
        name, _, new = parameters.unpack()
        if self.request is not None and name == self.request[0] and not new:
            self.finish(self.request[1])

    def finish(self, path, response=None, files=()):
        if self.request is None or path != self.request[1]:
            return False
        sender, _, registration, cancel = self.request
        self.request = None
        self.connection.unregister_object(registration)
        if cancel is not None:
            cancel()
        results = {}
        if response == 0:
            try:
                results["uris"] = GLib.Variant("as", self.export(files))
            except (OSError, ValueError):
                response = 2
        if response is not None:
            self.connection.emit_signal(sender, path, REQUEST, "Response",
                                        GLib.Variant("(ua{sv})", (response, results)))
        return False

    def export(self, files):
        if not files or len(files) > MAX_FILES - self.files:
            raise ValueError("Session document limit reached")
        batch = secrets.token_hex(16)
        os.mkdir(batch, 0o700, dir_fd=self.documents)
        exported = []
        size = 0
        try:
            batch_fd = os.open(batch, DIRECTORY, dir_fd=self.documents)
            try:
                for file in files:
                    # The random directory avoids collisions and exposes no host path.
                    name = f"{len(exported)}-{Path(file).name}"
                    if len(os.fsencode(name)) > 255:
                        raise ValueError("Document name is too long")
                    source = selected_file(file)
                    try:
                        if os.fstat(source).st_size > self.remaining - size:
                            raise ValueError("Session document size limit reached")
                        fd = os.open(name, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW | os.O_CLOEXEC,
                                     0o400, dir_fd=batch_fd)
                        exported.append(name)
                        with os.fdopen(fd, "wb") as output:
                            while True:
                                block = os.read(source, min(65536, self.remaining - size + 1))
                                if not block:
                                    break
                                size += len(block)
                                if size > self.remaining:
                                    raise ValueError("Session document size limit reached")
                                output.write(block)
                    finally:
                        os.close(source)
            except BaseException:
                for name in exported:
                    os.unlink(name, dir_fd=batch_fd)
                raise
            finally:
                os.close(batch_fd)
        except BaseException:
            os.rmdir(batch, dir_fd=self.documents)
            raise
        self.files += len(exported)
        self.remaining -= size
        return [(Path("/.fba-session/documents") / batch / name).as_uri() for name in exported]


def gtk_chooser(Gtk, app_id):
    def choose(options, complete):
        dialog = Gtk.FileChooserNative.new(f"Share a copy with {app_id}", None,
                                           Gtk.FileChooserAction.OPEN, "Share copy", "Cancel")
        dialog.set_local_only(True)
        dialog.set_select_multiple(options.get("multiple") is True)
        for label, entries in options.get("filters", ())[:16]:
            selected = Gtk.FileFilter()
            selected.set_name(label[:128])
            for kind, pattern in entries[:16]:
                if kind == 0:
                    selected.add_pattern(pattern[:256])
                if kind == 1:
                    selected.add_mime_type(pattern[:256])
            dialog.add_filter(selected)
        dialog.connect("response", lambda _dialog, code: complete(
            dialog.get_filenames() if code == Gtk.ResponseType.ACCEPT else ()))
        timer = GLib.timeout_add_seconds(300, lambda: (complete(()), False)[1])
        dialog.show()

        def cancel():
            GLib.source_remove(timer)
            dialog.destroy()

        return cancel

    return choose


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("app_id")
    parser.add_argument("session", type=Path)
    parser.add_argument("--notifications", action="store_true")
    parser.add_argument("--accessibility", action="store_true")
    args = parser.parse_args()
    if os.geteuid() == 0:
        parser.error("Run the XDG file chooser as the desktop user")
    import gi
    gi.require_version("Gtk", "3.0")
    from gi.repository import Gtk
    Gtk.init([])
    connection = connect(f"unix:path={args.session / 'xdg-bus'}")
    register_settings(connection, Gtk.Settings.get_default())
    service = FileChooser(connection, args.session, gtk_chooser(Gtk, args.app_id))
    if args.notifications or args.accessibility:
        forward_desktop(connection, connect(f"unix:path={args.session / 'bus'}"),
                        args.notifications, args.accessibility)
    (args.session / "xdg-ready").touch(mode=0o600, exist_ok=False)
    GLib.MainLoop().run()
    os.close(service.documents)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, RuntimeError, GLib.Error) as error:
        print(f"FBA XDG FileChooser: {error}", file=sys.stderr)
        sys.exit(1)
