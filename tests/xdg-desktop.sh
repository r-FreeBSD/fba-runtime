#!/bin/sh
# Run on a fresh disposable FreeBSD VM with the FBA package and xdotool/Xvfb installed.
set -eu
test "${FBA_TEST_XDG_VM:-0}" = 1
test "$(id -u)" = 0

app=org.r-freebsd.XdgOpenTest
account=fbaxdg$$
work=$(mktemp -d /var/tmp/fba-xdg-test.XXXXXXXX)
auth=/usr/local/etc/doas.conf
! pw usershow "$account" >/dev/null 2>&1
test ! -e "/var/db/fba/apps/$app"
test ! -L "$auth"

cleanup() {
    result=$?
    trap - EXIT
    if [ "$result" -ne 0 ]; then
        cat "$work/launcher.log" "$work/service.log" "$work/xvfb.log" 2>/dev/null || true
    fi
    if [ -n "${launcher:-}" ]; then kill "$launcher" 2>/dev/null || true; fi
    if [ -n "${display_pid:-}" ]; then kill "$display_pid" 2>/dev/null || true; fi
    if [ "${auth_changed:-}" = yes ]; then
        if [ -f "$work/doas.backup" ]; then
            cp -p "$work/doas.backup" "$auth"
        else
            rm -f "$auth"
        fi
    fi
    exit "$result"
}
trap cleanup EXIT

firewall() {
    if [ -f /etc/pf.conf ]; then sha256 -q /etc/pf.conf; fi
    if kldstat -n pf.ko >/dev/null 2>&1; then
        pfctl -a '*' -sr
        pfctl -a '*' -sn
    fi
    sysctl -n net.inet.ip.forwarding
}
firewall > "$work/firewall-before"
umask 077
if [ -f "$auth" ]; then cp -p "$auth" "$work/doas.backup"; fi
auth_changed=yes
printf '\npermit nopass %s as root cmd /usr/local/libexec/fba-run-helper\n' "$account" >> "$auth"
umask 022

chmod 0755 "$work"
pw useradd "$account" -d "$work/home" -m -s /bin/sh
install -d -o "$account" -g "$account" -m 0700 "$work/project" "$work/runtime"
install -m 0444 tests/xdg-open-probe.c "$work/project/probe.c"
install -m 0444 LICENSE "$work/project/LICENSE"
cat > "$work/project/fba.json" <<'JSON'
{
  "app": {
    "id": "org.r-freebsd.XdgOpenTest", "name": "XDG portal test", "version": "1",
    "summary": "Test the standard GTK file chooser in a jail",
    "command": "/app/probe", "license_file": "LICENSE",
    "permissions": {"network": false, "filesystem": [], "devices": ["wayland"],
                    "desktop": {"file-open": true, "file-save": true}}
  },
  "build": {
    "command": ["sh", "-c", "cc -Wall -Wextra -Werror $(pkg-config --cflags gtk+-3.0) probe.c -o probe $(pkg-config --libs gtk+-3.0)"],
    "binary": "probe",
    "libraries": ["/usr/local/lib/gdk-pixbuf-2.0/2.10.0/loaders/libpixbufloader-png.so"],
    "resources": [
      {"source": "LICENSE", "target": "LICENSE"},
      {"source": "/usr/local/share/xkeyboard-config-2", "target": "usr/local/share/xkeyboard-config-2"},
      {"source": "/usr/local/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache",
       "target": "usr/local/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache"},
      {"source": "/usr/local/lib/gdk-pixbuf-2.0/2.10.0/loaders/libpixbufloader-png.so",
       "target": "usr/local/lib/gdk-pixbuf-2.0/2.10.0/loaders/libpixbufloader-png.so"},
      {"source": "/usr/local/share/mime/mime.cache", "target": "usr/local/share/mime/mime.cache"},
      {"source": "/usr/local/share/glib-2.0/schemas/gschemas.compiled",
       "target": "usr/local/share/glib-2.0/schemas/gschemas.compiled"},
      {"source": "/usr/local/share/icons/hicolor/index.theme", "target": "usr/local/share/icons/hicolor/index.theme"}
    ]
  }
}
JSON
export HOME="$work/home"
export DISPLAY=:104 XAUTHORITY="$work/xauth" XDG_RUNTIME_DIR="$work/runtime"
touch "$XAUTHORITY"
chmod 0600 "$XAUTHORITY"
xauth add "$DISPLAY" . "$(openssl rand -hex 16)"
chown "$account:$account" "$XAUTHORITY"
Xvfb "$DISPLAY" -screen 0 1100x800x24 -nolisten tcp -auth "$XAUTHORITY" > "$work/xvfb.log" 2>&1 &
display_pid=$!
su -m "$account" -c "fba build '$work/project/fba.json'"
fba install --allow-unsigned "$work/project/dist/$app.fba"
printf 'native FBA portal fixture\n' > "$work/approved.txt"
su -m "$account" -c "fba run '$app'" > "$work/launcher.log" 2>&1 &
launcher=$!
select_file() {
    title=$1
    selected=$2
    window=
    for attempt in $(seq 1 100); do
        window=$(xdotool search --onlyvisible --name "^$title$" 2>/dev/null | head -1)
        if [ -n "$window" ]; then break; fi
        if ! kill -0 "$launcher" 2>/dev/null; then return 1; fi
        sleep 0.2
    done
    test -n "$window"
    xdotool windowfocus --sync "$window" key --clearmodifiers ctrl+l
    sleep 0.5
    xdotool key --clearmodifiers ctrl+a
    xdotool type --clearmodifiers --delay 30 "$selected"
    xdotool key --clearmodifiers Return
    sleep 0.5
    if xdotool getwindowname "$window" >/dev/null 2>&1; then
        xdotool key --clearmodifiers Return
    fi
}
select_file "Share a copy with $app" "$work/approved.txt"
if [ "${FBA_TEST_XDG_WRITABLE:-0}" = 1 ]; then
    install -d -o "$account" -g "$account" -m 0700 "$work/exports"
    printf 'unrelated file\n' > "$work/exports/untouched.txt"
    select_file "Save a document from $app" "$work/exports/approved-save.txt"
fi
wait "$launcher"
launcher=
grep -Fx 'gtk-standard-file-chooser=ok' "$work/launcher.log"
if [ "${FBA_TEST_XDG_WRITABLE:-0}" = 1 ]; then
    grep -Fx 'gtk-standard-save-file=ok' "$work/launcher.log"
    grep -Fx 'first GTK save' "$work/exports/approved-save.txt"
    state="/var/db/fba/data/$(id -u "$account")/$app"
    touch "$state/expect-read-only"
    chmod 0440 "$work/exports/approved-save.txt"
    su -m "$account" -c "fba run '$app'" >> "$work/launcher.log" 2>&1
    grep -Fx 'gtk-read-only-replacement=denied' "$work/launcher.log"
    grep -Fx 'first GTK save' "$work/exports/approved-save.txt"
    rm "$state/expect-read-only"
    editors="$account-editors"
    pw groupadd "$editors" -M "$account"
    chgrp "$editors" "$work/exports/approved-save.txt"
    chmod 0640 "$work/exports/approved-save.txt"
    su -m "$account" -c "fba run '$app'" >> "$work/launcher.log" 2>&1
    grep -Fx 'gtk-persistent-writable-document=ok' "$work/launcher.log"
    grep -Fx 'updated from second GTK launch' "$work/exports/approved-save.txt"
    grep -Fx 'unrelated file' "$work/exports/untouched.txt"
    test "$(stat -f %Lp "$work/exports/approved-save.txt")" = 640
    test "$(stat -f %Sg "$work/exports/approved-save.txt")" = "$editors"
    printf 'existing document\n' > "$work/exports/edit-existing.txt"
    chown "$account:$account" "$work/exports/edit-existing.txt"
    touch "$state/choose-edit"
    su -m "$account" -c "fba run '$app'" >> "$work/launcher.log" 2>&1 &
    launcher=$!
    select_file "Share an editable file with $app" "$work/exports/edit-existing.txt"
    wait "$launcher"
    launcher=
    rm "$state/choose-edit"
    grep -Fx 'gtk-writable-open=ok' "$work/launcher.log"
    grep -Fx 'edited through writable open' "$work/exports/edit-existing.txt"
    touch "$state/expect-no-grant"
    DOAS_USER="$account" /usr/local/libexec/fba-permissions-helper "$app" file-save off
    su -m "$account" -c "fba run '$app'" > "$work/revoked.log" 2>&1
    grep -Fx 'gtk-previous-grant=denied' "$work/revoked.log"
    fba uninstall "$app"
    fba install --allow-unsigned "$work/project/dist/$app.fba"
    su -m "$account" -c "fba run '$app'" > "$work/reinstalled.log" 2>&1
    grep -Fx 'gtk-previous-grant=denied' "$work/reinstalled.log"
    DOAS_USER="$account" /usr/local/libexec/fba-permissions-helper "$app" file-save on
    touch "$state/expect-service-stop"
    su -m "$account" -c "fba run '$app'" > "$work/service.log" 2>&1 &
    launcher=$!
    for attempt in $(seq 1 100); do
        if [ -f "$state/service-test-ready" ]; then break; fi
        kill -0 "$launcher"
        sleep 0.2
    done
    test -f "$state/service-test-ready"
    kill -KILL "$(pgrep -U "$account" -x fba-xdg-documents)"
    if wait "$launcher"; then
        echo "Launcher succeeded after writable document service stopped" >&2
        exit 1
    fi
    launcher=
    grep -F 'The private writable document filesystem closed unexpectedly' "$work/service.log"

fi
fba uninstall "$app"
firewall > "$work/firewall-after"
cmp "$work/firewall-before" "$work/firewall-after"
