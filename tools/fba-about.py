#!/usr/bin/env python3
"""Host-side installed-app information and permission controls."""
import os
from pathlib import Path
import subprocess
import sys
import threading

PREFIX = Path(__file__).resolve().parent.parent
LABELS = {
    "network": "Internet access",
    "gpu": "Graphics acceleration",
    "audio-playback": "Audio playback",
    "audio-record": "Microphone",
    "camera": "Camera",
    "file-open": "Open files you select",
    "file-save": "Save files to a location you choose",
    "notifications": "Notifications",
    "accessibility": "Assistive technology",
}


def read_app(app_id):
    result = subprocess.run([str(PREFIX / "bin/fba"), "app-permissions", app_id],
                            check=True, timeout=10, stdout=subprocess.PIPE, text=True)
    name, version, display, *rows = result.stdout.rstrip("\n").split("\n")
    permissions = {}
    for row in rows:
        key, state = row.split("\t")
        if key in permissions or state not in {"on", "off", "unavailable"}:
            raise ValueError("Invalid app permission response")
        permissions[key] = state
    if permissions.keys() != LABELS.keys():
        raise ValueError("App permission response is incomplete")
    return name, version, display, permissions


def main(app_id, desktop=False):
    if os.getuid() == 0 or os.getuid() != os.geteuid():
        raise ValueError("Open About as an ordinary desktop user")

    import gi
    gi.require_version("Gtk", "3.0")
    from gi.repository import GLib, Gtk

    name, version, display, permissions = read_app(app_id)
    window = Gtk.Window(title=f"About {name}")
    window.set_default_size(530, 650)
    window.connect("destroy", Gtk.main_quit)
    content = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=16)
    content.set_border_width(24)
    window.add(content)

    def label(text, wrap=False):
        widget = Gtk.Label(label=text, xalign=0)
        widget.set_line_wrap(wrap)
        return widget

    title = label(name, True)
    title.get_style_context().add_class("title")
    content.pack_start(title, False, False, 0)
    content.pack_start(label(f"Version {version}  ·  {display}\n{app_id}", True), False, False, 0)
    content.pack_start(label("Permissions"), False, False, 0)
    note = label("Close the app before making changes. A switch can restore a permission only if the installed bundle declares it.", True)
    content.pack_start(note, False, False, 0)
    scroller = Gtk.ScrolledWindow(hscrollbar_policy=Gtk.PolicyType.NEVER)
    content.pack_start(scroller, True, True, 0)
    listing = Gtk.ListBox(selection_mode=Gtk.SelectionMode.NONE)
    scroller.add(listing)
    switches = {}
    updating = False
    busy = False

    status = label("", True)
    status.get_accessible().set_name("Operation status")
    content.pack_start(status, False, False, 0)
    footer = Gtk.Box(spacing=8)
    content.pack_end(footer, False, False, 0)
    remove = Gtk.Button(label="Uninstall…")
    remove.get_style_context().add_class("destructive-action")
    footer.pack_start(remove, False, False, 0)
    close = Gtk.Button(label="Close")
    close.connect("clicked", lambda _: window.close())
    footer.pack_end(close, False, False, 0)
    window.connect("delete-event", lambda *_: busy)
    terminal = not desktop and sys.stdin.isatty() and sys.stderr.isatty()
    graphical = os.access(PREFIX / "bin/pkexec", os.X_OK)
    can_authorize = terminal or graphical

    def render():
        nonlocal updating
        updating = True
        for key, control in switches.items():
            control.set_active(permissions[key] == "on")
            control.set_state(permissions[key] == "on")
            control.set_sensitive(can_authorize and not busy and permissions[key] != "unavailable")
            control.set_tooltip_text("The installed bundle does not request this permission"
                                     if permissions[key] == "unavailable" else None)
        close.set_sensitive(not busy)
        remove.set_sensitive(can_authorize and not busy)
        updating = False

    def complete(code, removing):
        nonlocal busy
        busy = False
        success = code == 0
        if success and removing:
            window.destroy()
            return False
        try:
            _, _, _, current = read_app(app_id)
            permissions.update(current)
        except (OSError, ValueError, subprocess.SubprocessError):
            permissions.update(dict.fromkeys(LABELS, "unavailable"))
            status.set_text("App information is unavailable. Close and reopen About.")
            render()
            remove.set_sensitive(False)
            return False
        if success:
            status.set_text("Permission saved. It applies on the next launch.")
        elif not terminal and code == 126:
            status.set_text("Authorization canceled.")
        elif not terminal and code == 127:
            status.set_text("Authorization was unavailable or denied. Check your desktop authorization agent.")
        else:
            status.set_text("The change could not be completed. Close the app and try again.")
        render()
        return False

    def authorize(arguments, removing=False):
        nonlocal busy
        if busy or not can_authorize:
            return
        busy = True
        if terminal:
            helper = ([str(PREFIX / "bin/fba"), "uninstall"] if removing else
                      [str(PREFIX / "libexec/fba-permissions-helper")])
            command = [str(PREFIX / "bin/doas"), *helper, *arguments]
            status.set_text("Authorize this action in the terminal that opened About.")
        else:
            command = [str(PREFIX / "bin/pkexec"), "--disable-internal-agent",
                       str(PREFIX / "libexec/fba-desktop-helper"),
                       "uninstall" if removing else "permission", *arguments]
            status.set_text("Authorize this action in the desktop prompt.")
        render()

        def run():
            try:
                code = subprocess.run(command).returncode
            except OSError as error:
                print(f"FBA authorization: {error}", file=sys.stderr)
                code = 127
            GLib.idle_add(complete, code, removing)

        threading.Thread(target=run, daemon=True).start()

    def toggle(_control, active, key):
        if updating:
            return False
        if permissions[key] != "unavailable":
            authorize([app_id, key, "on" if active else "off"])
        return True

    for key, title_text in LABELS.items():
        row = Gtk.Box(spacing=12)
        row.set_border_width(12)
        row.pack_start(label(title_text, True), True, True, 0)
        control = Gtk.Switch(valign=Gtk.Align.CENTER)
        control.get_accessible().set_name(title_text)
        row.pack_end(control, False, False, 0)
        listing.add(row)
        switches[key] = control
        control.connect("state-set", toggle, key)

    def confirm(_button):
        dialog = Gtk.MessageDialog(title="Confirm uninstall", transient_for=window, modal=True,
                                   message_type=Gtk.MessageType.WARNING,
                                   buttons=Gtk.ButtonsType.CANCEL,
                                   text=f"Uninstall {name}?")
        dialog.format_secondary_text("This removes the installation for all users. Saved app data is kept. Administrator authorization is required.")
        dialog.add_button("Uninstall", Gtk.ResponseType.ACCEPT)
        dialog.set_default_response(Gtk.ResponseType.CANCEL)
        response = dialog.run()
        dialog.destroy()
        if response == Gtk.ResponseType.ACCEPT:
            authorize([app_id], removing=True)

    remove.connect("clicked", confirm)
    if not can_authorize:
        status.set_text("Desktop authorization is unavailable.")
    render()
    window.show_all()
    Gtk.main()


if __name__ == "__main__":
    try:
        desktop = len(sys.argv) == 3 and sys.argv[2] == "--desktop"
        if len(sys.argv) != 2 and not desktop:
            raise ValueError("Expected one installed FBA app ID")
        main(sys.argv[1], desktop=desktop)
    except (OSError, ValueError, ImportError, RuntimeError, subprocess.SubprocessError) as error:
        print(f"FBA About: {error}", file=sys.stderr)
        sys.exit(1)
