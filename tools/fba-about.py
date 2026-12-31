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
    "image-generation": "Local model service",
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


def main(app_id):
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
    terminal = sys.stdin.isatty() and sys.stderr.isatty()

    def render():
        nonlocal updating
        updating = True
        for key, control in switches.items():
            control.set_active(permissions[key] == "on")
            control.set_state(permissions[key] == "on")
            control.set_sensitive(terminal and not busy and permissions[key] != "unavailable")
            control.set_tooltip_text("The installed bundle does not request this permission"
                                     if permissions[key] == "unavailable" else None)
        close.set_sensitive(not busy)
        remove.set_sensitive(terminal and not busy)
        updating = False

    def complete(success, removing):
        nonlocal busy
        busy = False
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
        status.set_text("Permission saved. It applies on the next launch." if success else
                        "The change was not completed. See the terminal for details.")
        render()
        return False

    def authorize(arguments, removing=False):
        nonlocal busy
        if busy or not terminal:
            return
        busy = True
        status.set_text("Authorize this action in the terminal that opened About.")
        render()

        def run():
            try:
                success = subprocess.run([str(PREFIX / "bin/doas"), *arguments]).returncode == 0
            except OSError as error:
                print(f"FBA authorization: {error}", file=sys.stderr)
                success = False
            GLib.idle_add(complete, success, removing)

        threading.Thread(target=run, daemon=True).start()

    def toggle(_control, active, key):
        if updating:
            return False
        if permissions[key] != "unavailable":
            authorize([str(PREFIX / "libexec/fba-permissions-helper"), app_id,
                       key, "on" if active else "off"])
        return True

    for key, title_text in LABELS.items():
        # The local service is only relevant for bundles explicitly using it.
        if key == "image-generation" and permissions[key] == "unavailable":
            continue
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
        dialog = Gtk.MessageDialog(transient_for=window, modal=True,
                                   message_type=Gtk.MessageType.WARNING,
                                   buttons=Gtk.ButtonsType.CANCEL,
                                   text=f"Uninstall {name}?")
        dialog.format_secondary_text("This removes the installation for all users. Saved app data is kept. Administrator authorization is required.")
        dialog.add_button("Uninstall", Gtk.ResponseType.ACCEPT)
        dialog.set_default_response(Gtk.ResponseType.CANCEL)
        response = dialog.run()
        dialog.destroy()
        if response == Gtk.ResponseType.ACCEPT:
            authorize([str(PREFIX / "bin/fba"), "uninstall", app_id], removing=True)

    remove.connect("clicked", confirm)
    if not terminal:
        status.set_text("Open About from a terminal to authorize changes.")
    render()
    window.show_all()
    Gtk.main()


if __name__ == "__main__":
    try:
        if len(sys.argv) != 2:
            raise ValueError("Expected one installed FBA app ID")
        main(sys.argv[1])
    except (OSError, ValueError, ImportError, RuntimeError, subprocess.SubprocessError) as error:
        print(f"FBA About: {error}", file=sys.stderr)
        sys.exit(1)
