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
        tail -40 "$work/session.log" "$work/agent.log" "$work/xvfb.log" 2>/dev/null || true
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
su -m "$user" -c "fba build '$work/hello/fba.json'"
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
from gi.repository import Gio

while True:
    for action in ("about", "launch"):
        command = Path.home() / action
        if command.exists():
            command.unlink()
            entry = Gio.DesktopAppInfo.new_from_filename(sys.argv[1])
            assert entry is not None and "About" in entry.list_actions()
            if action == "about":
                entry.launch_action("About", None)
            else:
                entry.launch([], None)
    time.sleep(0.1)
PY
su -m "$user" -c "ck-launch-session dbus-run-session -- sh -c '
    xfwm4 --compositor=off >/dev/null 2>&1 &
    /usr/local/libexec/polkit-gnome-authentication-agent-1 >&2 &
    exec python3 \"$work/menu.py\" \"$entry\"
'" > "$work/session.log" 2>&1 </dev/null &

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
    xdotool search --onlyvisible --class 'olkit-gnome' 2>/dev/null | while read -r candidate; do
        size=$(xdotool getwindowgeometry --shell "$candidate" | awk -F= '$1=="WIDTH" {print $2}')
        if [ "${size:-0}" -gt 100 ]; then printf '%s\n' "$candidate"; fi
    done | grep .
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
app_pid() {
    ps -axo pid,jid,comm | awk '$2 > 0 && $3 ~ /(^|\/)hello-ui$/ {print $1}' | grep .
}

sleep 2
open_menu about
about=$(wait_for window --name '^About Hello World$')
xdotool mousemove --window "$about" 469 229 click 1
dialog=$(wait_for prompt)
xdotool windowfocus "$dialog" key Escape
wait_for permission on
sleep .5
xdotool mousemove --window "$about" 469 229 click 1
authenticate
wait_for permission off

open_menu launch
authenticate
pid=$(wait_for app_pid)
test -n "$pid"
test -d "/var/db/fba/data/$uid/$id"
procstat -e "$pid" | grep -q 'FBA_NETWORK=none'
kill -TERM "$pid"
wait_for sh -c '! jls -j fba_HelloUI >/dev/null 2>&1'

xdotool mousemove --window "$about" 72 609 click 1
confirm=$(xdotool getwindowfocus)
test "$confirm" != "$about"
# The confirmation has Cancel on the left and Uninstall on the right.
size=$(xdotool getwindowgeometry --shell "$confirm")
width=$(printf '%s\n' "$size" | awk -F= '$1=="WIDTH" {print $2}')
height=$(printf '%s\n' "$size" | awk -F= '$1=="HEIGHT" {print $2}')
xdotool mousemove --window "$confirm" "$((width * 3 / 4))" "$((height - 24))" click 1
authenticate
wait_for test ! -e "$entry"
test ! -L "$entry"
test ! -e "/var/db/fba/apps/$id"
test -d "/var/db/fba/data/$uid/$id"
policy_state > "$work/firewall-after"
cmp "$work/firewall-before" "$work/firewall-after"
