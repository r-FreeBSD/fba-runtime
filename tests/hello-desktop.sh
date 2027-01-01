#!/bin/sh
# Run only in a fresh FreeBSD CI guest with the runtime package installed.
set -eu
test "${FBA_TEST_DESKTOP_VM:-0}" = 1
test "$(id -u)" = 0
umask 022

user=fbaaboutqa
id=org.r-freebsd.HelloUI
entry="/usr/local/share/applications/fba-$id.desktop"
rules=/usr/local/etc/polkit-1/rules.d/49-fba-desktop-test.rules
! pw usershow "$user" >/dev/null 2>&1
test ! -e "$rules"
test ! -e "/var/db/fba/apps/$id"
work=$(mktemp -d /var/tmp/fba-hello-desktop.XXXXXXXX)
chmod 0755 "$work"
export DISPLAY=:103 XAUTHORITY="$work/xauth"

cleanup() {
    status=$?
    trap - EXIT
    if [ "$status" -ne 0 ]; then
        tail -40 "$work/session.log" "$work/xvfb.log" 2>/dev/null || true
        xdotool search --onlyvisible --name '.*' getwindowname %@ 2>/dev/null || true
        ck-list-sessions || true
    fi
    pkill -TERM -U "$user" 2>/dev/null || true
    if [ -n "${xvfb:-}" ]; then kill "$xvfb" 2>/dev/null || true; fi
    rm -f "$rules"
    exit "$status"
}
trap cleanup EXIT

policy_state() {
    if [ -f /etc/pf.conf ]; then sha256 -q /etc/pf.conf; fi
    if kldstat -n pf.ko >/dev/null 2>&1; then
        pfctl -s info | awk '/^Status:/ {print $2}'
        pfctl -a '*' -sr
        pfctl -a '*' -sn
    fi
    sysctl -n net.inet.ip.forwarding
}
policy_state > "$work/firewall-before"
pw useradd "$user" -d "$work/home" -m -s /bin/sh
uid=$(id -u "$user")
(umask 077; openssl rand -hex 18 > "$work/password")
pw usermod "$user" -h 0 < "$work/password"
cp -R examples/hello-ui "$work/hello"
chown -R "$user:$user" "$work/hello"
export HOME="$work/home"
CARGO_PROFILE_RELEASE_OPT_LEVEL=0 su -m "$user" -c "fba build '$work/hello/fba.json'"
fba install --allow-unsigned "$work/hello/dist/$id.fba"

service dbus onestatus >/dev/null 2>&1 || service dbus onestart
install -d -m 0755 /usr/local/etc/polkit-1/rules.d
# Xvfb has no active physical seat. Challenge only this account for these actions.
cat > "$rules" <<'RULE'
polkit.addRule(function(action, subject) {
    if (subject.user !== "fbaaboutqa" || !subject.local) return;
    if (action.id === "org.r-freebsd.fba.permission") return polkit.Result.AUTH_SELF;
    if (action.id === "org.r-freebsd.fba.launch" || action.id === "org.r-freebsd.fba.uninstall")
        return polkit.Result.AUTH_ADMIN;
});
polkit.addAdminRule(function(action, subject) {
    if (subject.user === "fbaaboutqa" && subject.local &&
        (action.id === "org.r-freebsd.fba.launch" || action.id === "org.r-freebsd.fba.uninstall"))
        return ["unix-user:fbaaboutqa"];
});
RULE
install -d -m 0700 -o "$user" -g "$user" "$work/runtime"
export XDG_RUNTIME_DIR="$work/runtime"
touch "$XAUTHORITY"
chmod 0600 "$XAUTHORITY"
xauth add "$DISPLAY" . "$(openssl rand -hex 16)"
chown "$user:$user" "$XAUTHORITY"
Xvfb "$DISPLAY" -screen 0 1160x900x24 -nolisten tcp -auth "$XAUTHORITY" > "$work/xvfb.log" 2>&1 &
xvfb=$!

cat > "$work/menu.py" <<'PY'
from pathlib import Path
import sys
import time
import gi
gi.require_version("Atspi", "2.0")
from gi.repository import Atspi, Gio, GLib

def activate(node, name):
    try:
        if node.get_name() == name:
            action = node.get_action_iface()
            if action is not None and action.get_n_actions() > 0:
                return action.do_action(0)
        for index in range(node.get_child_count()):
            child = node.get_child_at_index(index)
            if child is not None and activate(child, name):
                return True
    except GLib.Error:
        # A window can close while the accessibility tree is being read.
        return False
    return False

while True:
    for action in ("about", "launch", "toggle", "remove"):
        command = Path.home() / action
        if not command.exists():
            continue
        if action in ("about", "launch"):
            entry = Gio.DesktopAppInfo.new_from_filename(sys.argv[1])
            assert entry is not None and "About" in entry.list_actions()
            if action == "about":
                entry.launch_action("About", None)
            else:
                entry.launch([], None)
        else:
            nodes = Atspi.get_desktop(0)
            target = {"toggle": "Internet access", "remove": "Uninstall…"}[action]
            if not activate(nodes, target):
                continue
        command.unlink()
        print("Desktop action:", action, flush=True)
    time.sleep(0.1)
PY
cat > "$work/session.sh" <<'SH'
set -eu
consolekit_session() {
    gdbus call --system --timeout 5 --dest org.freedesktop.ConsoleKit \
        --object-path /org/freedesktop/ConsoleKit/Manager \
        --method org.freedesktop.ConsoleKit.Manager.GetSessionForUnixProcess "$1"
}

session=$(consolekit_session "$$")
xfwm4 --compositor=off >/dev/null 2>&1 &
/usr/local/libexec/polkit-gnome-authentication-agent-1 >&2 &
if [ "$(consolekit_session "$!")" != "$session" ]; then
    echo "The authentication agent did not join the test ConsoleKit session" >&2
    exit 1
fi
touch "$HOME/consolekit-ready"
exec python3 "$1" "$2"
SH

wait_for() {
    for i in $(jot 60); do
        if "$@"; then return 0; fi
        sleep .5
    done
    printf 'Timed out waiting for %s\n' "$1" >&2
    return 1
}
window() {
    xdotool search --onlyvisible "$@" 2>/dev/null | head -1 | grep .
}
permission() {
    su -m "$user" -c "fba app-permissions '$id'" | grep -q "$(printf 'network\t%s' "$1")"
}
prompt() {
    for candidate in $(xdotool search --onlyvisible --class 'olkit' 2>/dev/null); do
        size=$(xdotool getwindowgeometry --shell "$candidate" | awk -F= '$1=="WIDTH" {print $2}')
        if [ "${size:-0}" -gt 100 ]; then printf '%s\n' "$candidate"; return 0; fi
    done
    window --name 'Authentication|Authenticate'
}
authenticate() {
    dialog=$(wait_for prompt)
    xdotool windowfocus "$dialog"
    tr -d '\n' < "$work/password" | xdotool type --clearmodifiers --file -
    xdotool key Return
}
open_menu() {
    su -m "$user" -c "touch '$work/home/$1'"
}
check_internet() {
    SSL_CERT_FILE=/etc/ssl/cert.pem \
        jexec -u "$user" fba_HelloUI /usr/bin/fetch -4 -T 10 -q -o /dev/null https://example.com/
}
app_stopped() {
    ! jls -j fba_HelloUI >/dev/null 2>&1 || return 1
    # The launch helper still holds this lock while it cleans up after jail removal.
    lockf -s -k -t 0 "/var/db/fba/locks/app-$id" /usr/bin/true
}
app_pid() {
    ps -axo pid,jid,comm | awk '$2 > 0 && $3 ~ /(^|\/)hello-ui$/ {print $1}' | grep .
}

wait_for xdotool getdisplaygeometry >/dev/null
su -m "$user" -c "ck-launch-session dbus-run-session -- sh '$work/session.sh' '$work/menu.py' '$entry'" \
    > "$work/session.log" 2>&1 </dev/null &
wait_for test -f "$work/home/consolekit-ready"
open_menu about
wait_for window --name '^About Hello World$' >/dev/null
open_menu toggle
wait_for test ! -e "$work/home/toggle"
dialog=$(wait_for prompt)
xdotool windowfocus "$dialog" key Escape
wait_for permission on
sleep .5
open_menu toggle
wait_for test ! -e "$work/home/toggle"
authenticate
wait_for permission off

open_menu launch
authenticate
pid=$(wait_for app_pid)
test -n "$pid"
test -d "/var/db/fba/data/$uid/$id"
procstat -e "$pid" | grep -q 'FBA_NETWORK=none'
if [ "${FBA_TEST_DESKTOP_INTERNET:-0}" = 1 ]; then
    if check_internet; then
        echo "HTTPS unexpectedly worked with Internet access off" >&2
        exit 1
    fi
fi
kill -TERM "$pid"
wait_for app_stopped

if [ "${FBA_TEST_DESKTOP_INTERNET:-0}" = 1 ]; then
    open_menu toggle
    wait_for test ! -e "$work/home/toggle"
    authenticate
    wait_for permission on

    open_menu launch
    authenticate
    pid=$(wait_for app_pid)
    procstat -e "$pid" | grep -q 'FBA_NETWORK=internet'
    check_internet
    printf '%s\n' 'Hello World HTTPS followed the About Internet switch in both directions.'
    kill -TERM "$pid"
    wait_for app_stopped
fi

open_menu remove
wait_for test ! -e "$work/home/remove"
confirm=$(wait_for window --name '^Confirm uninstall$')
size=$(xdotool getwindowgeometry --shell "$confirm")
width=$(printf '%s\n' "$size" | awk -F= '$1=="WIDTH" {print $2}')
height=$(printf '%s\n' "$size" | awk -F= '$1=="HEIGHT" {print $2}')
xdotool mousemove --window "$confirm" "$((width * 3 / 4))" "$((height - 24))" click 1
authenticate
wait_for test ! -L "$entry"
test ! -e "/var/db/fba/apps/$id"
test -d "/var/db/fba/data/$uid/$id"
policy_state > "$work/firewall-after"
cmp "$work/firewall-before" "$work/firewall-after"
