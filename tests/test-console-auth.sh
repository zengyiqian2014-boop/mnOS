#!/bin/sh
# Guard the legacy image's console authentication boundary.
set -eu

ROOT=$(CDPATH= cd "$(dirname "$0")/.." && pwd)
reject() {
    if grep -En "$1" "$2"; then
        echo "unexpected console path in $2" >&2
        exit 1
    fi
}

test "$(awk -F: '$1 == "root" { print $2 }' "$ROOT/etc/shadow")" = '!'
test "$(awk -F: '$1 == "user" { print $2 }' "$ROOT/etc/shadow")" = '!'

grep -q '^tty1::respawn:/bin/mnos-console tty1 38400 linux$' "$ROOT/etc/inittab"
grep -q '^ttyS0::respawn:/bin/mnos-console ttyS0 115200 vt100$' "$ROOT/etc/inittab"
reject 'respawn:.*(/bin/(a)?sh|mnos-desktop)' "$ROOT/etc/inittab"

grep -Fq 'ttyS0) exec /sbin/getty -L -l /bin/mnos-login "$speed" "$console" "$term"' "$ROOT/bin/mnos-console"
grep -Fq '*) exec /sbin/getty -l /bin/mnos-login "$speed" "$console" "$term"' "$ROOT/bin/mnos-console"
grep -Fxq '/bin/stty -echo -echonl' "$ROOT/bin/mnos-login"
grep -Fxq 'exec /bin/login user' "$ROOT/bin/mnos-login"
reject 'login .*-[[:alnum:]]*f|/bin/(a)?sh -' "$ROOT/bin/mnos-login"
grep -Fq '/sbin/mnos-enroll' "$ROOT/bin/mnos-console"
grep -Fq 'mnos.setup=ttyS0' "$ROOT/bin/mnos-console"
grep -Fq 'SETUP_CONSOLE=${SETUP_CONSOLE:-tty1}' "$ROOT/build.sh"
awk -F: 'NF!=9 || ($2!="!" && $2!="*") {exit 1}' "$ROOT/etc/shadow"
reject 'exec /bin/(a)?sh|mnos-desktop' "$ROOT/bin/mnos-console"

grep -Fq "*' mnos.desktop=1 '*)" "$ROOT/etc/profile"
grep -Fq '[ "${MNOS_DESKTOP_SESSION:-0}" != 1 ]' "$ROOT/etc/profile"
grep -Fq '[ "$(tty 2>/dev/null)" = /dev/tty1 ]' "$ROOT/etc/profile"
grep -Fq 'chmod 0600 /etc/shadow' "$ROOT/etc/init.d/rcS"
grep -Fq 'chown user:user /home/user' "$ROOT/etc/init.d/rcS"
echo 'PASS locked legacy image and authenticated console configuration'
