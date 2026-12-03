#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Real dpkg-deb/APT integration with an isolated package database and signed
# offline repository. No fixture is installed into the container's real root.
set -euo pipefail
umask 022
source_root=$(cd -- "$(dirname "$0")/../.." && pwd)

prepare() {
    local base=$1
    mkdir -p "$base/repo" "$base/local" "$base/keys"
    chmod 755 "$base"
    chmod 700 "$base/keys"
    fixture() {
        local name=$1 arch=$2 destination=$3 depends=${4:-} conflicts=${5:-}
        local dir=$base/stage-$name-$arch
        mkdir -p "$dir/DEBIAN" "$dir/usr/share/mnos-bridge-test"
        cat > "$dir/DEBIAN/control" <<EOF
Package: $name
Version: 1.0
Architecture: $arch
Maintainer: Disposable fixture <test@example.invalid>
Description: Isolated real APT bridge test fixture
EOF
        if [ -n "$depends" ];then printf 'Depends: %s\n' "$depends" >> "$dir/DEBIAN/control";fi
        if [ -n "$conflicts" ];then printf 'Conflicts: %s\n' "$conflicts" >> "$dir/DEBIAN/control";fi
        printf 'original-%s\n' "$name" > "$dir/usr/share/mnos-bridge-test/$name"
        if [ "$name" = mnos-bridge-local ];then
            mkdir -p "$dir/usr/share/applications/mnos-nested"
            cat > "$dir/usr/share/applications/mnos-bridge-probe.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=mnOS bridge probe
Exec=xmessage Real-package-bridge
Icon=utilities-terminal
EOF
            cp "$dir/usr/share/applications/mnos-bridge-probe.desktop" "$dir/usr/share/applications/mnos-nested/probe.desktop"
            cp "$dir/usr/share/applications/mnos-bridge-probe.desktop" "$dir/usr/share/applications/space name.desktop"
        fi
        if [ "$name" = mnos-bridge-empty ];then rm -rf "$dir/usr";fi
        dpkg-deb --root-owner-group --build "$dir" "$destination" >/dev/null
    }
    fixture mnos-bridge-dep all "$base/repo/mnos-bridge-dep.deb"
    fixture mnos-bridge-apt all "$base/repo/mnos-bridge-apt.deb"
    fixture mnos-bridge-batch-a all "$base/repo/mnos-bridge-batch-a.deb"
    fixture mnos-bridge-batch-b all "$base/repo/mnos-bridge-batch-b.deb" 'mnos-bridge-batch-a (= 1.0)'
    fixture mnos-bridge-unused all "$base/repo/mnos-bridge-unused.deb"
    fixture mnos-bridge-empty all "$base/repo/mnos-bridge-empty.deb"
    fixture python3-mnos-bridge all "$base/repo/python3-mnos-bridge.deb"
    fixture g++ all "$base/repo/compiler.deb"
    fixture mnos-bridge-tampered all "$base/repo/mnos-bridge-tampered.deb"
    fixture mnos-bridge-local all "$base/local/local app's package.deb" 'mnos-bridge-dep (= 1.0)'
    fixture mnos-bridge-wrong amd64 "$base/local/wrong-amd64.deb"
    fixture mnos-bridge-wrong arm64 "$base/local/wrong-arm64.deb"
    fixture mnos-bridge-rv riscv64 "$base/local/compatible-riscv64.deb"
    fixture mnos-bridge-conflict all "$base/local/conflict.deb" '' mnos-bridge-apt
    fixture mnos-bridge-dash- all "$base/local/dash-name.deb"
    mkdir -p "$base/stage-control/DEBIAN"
    printf 'Package: mnos-bridge-control\nVersion: 1.0\033[2J\nArchitecture: all\nMaintainer: test <test@example.invalid>\nDescription: Invalid control fixture\n' > "$base/stage-control/DEBIAN/control"
    dpkg-deb --build --nocheck "$base/stage-control" "$base/local/control.deb" >/dev/null 2>&1
    : > "$base/repo/Packages"
    for file in "$base/repo/"*.deb;do
        dpkg-deb --field "$file" >> "$base/repo/Packages"
        printf 'Filename: %s\nSize: %s\nSHA256: %s\n\n' "$(basename "$file")" "$(stat -c %s "$file")" "$(sha256sum "$file" | cut -d' ' -f1)" >> "$base/repo/Packages"
    done
    gzip -n -c "$base/repo/Packages" > "$base/repo/Packages.gz"
    {
        printf 'Origin: mnOS disposable bridge test\nSuite: stable\nArchitectures: amd64 arm64 riscv64 all\nDate: %s\nSHA256:\n' "$(LC_ALL=C date -Ru)"
        for file in Packages Packages.gz;do
            printf ' %s %s %s\n' "$(sha256sum "$base/repo/$file" | cut -d' ' -f1)" "$(stat -c %s "$base/repo/$file")" "$file"
        done
    } > "$base/repo/Release"
    GNUPGHOME=$base/keys gpg --batch --pinentry-mode loopback --passphrase '' --quick-generate-key 'mnOS disposable bridge test' ed25519 sign 1d >/dev/null 2>&1
    GNUPGHOME=$base/keys gpg --batch --yes --export > "$base/archive.gpg"
    GNUPGHOME=$base/keys gpg --batch --yes --clearsign --digest-algo SHA256 -o "$base/repo/InRelease" "$base/repo/Release"
    printf 'Prepared signed offline fixtures: %s\n' "$base"
}

run_tests() {
    [ "${MNOS_PACKAGE_TEST_CONTAINER:-}" = 1 ] && [ "$(id -u)" = 0 ] && [ -f /.dockerenv ] || {
        printf 'Run only in a disposable/isolated test container with MNOS_PACKAGE_TEST_CONTAINER=1.\n' >&2;exit 2;
    }
    local base=$1 arch global_status_before
    case "$base" in /tmp/mnos-bridge-*) ;; *) printf 'Use a dedicated /tmp/mnos-bridge-* directory.\n' >&2;exit 2;;esac
    global_status_before=$(sha256sum /var/lib/dpkg/status)
    arch=$(dpkg --print-architecture)
    case "$arch" in amd64|arm64|riscv64) ;; *) exit 2;;esac
    test -s "$base/archive.gpg"
    test -s "$base/repo/InRelease"
    chmod 755 "$base"
    mkdir -p "$base/root/var/lib/dpkg" "$base/apt/lists/partial" "$base/cache/archives/partial" "$base/etc/empty" "$base/log"
    : > "$base/root/var/lib/dpkg/status"
    cat > "$base/etc/sources.list" <<EOF
deb [signed-by=$base/archive.gpg] file:$base/repo ./
EOF
    cat > "$base/apt.conf" <<EOF
Dir::Etc::main "/dev/null";
Dir::Etc::parts "$base/etc/empty";
Dir::Etc::sourcelist "$base/etc/sources.list";
Dir::Etc::sourceparts "$base/etc/empty";
Dir::State::status "$base/root/var/lib/dpkg/status";
Dir::State::lists "$base/apt/lists";
Dir::Cache::archives "$base/cache/archives";
Dir::Cache::pkgcache "$base/cache/pkgcache.bin";
Dir::Cache::srcpkgcache "$base/cache/srcpkgcache.bin";
Dir::Log "$base/log";
DPkg::Options { "--root=$base/root"; };
EOF
    export APT_CONFIG=$base/apt.conf DPKG_ADMINDIR=$base/root/var/lib/dpkg
    c++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$source_root/live/src" "$source_root/native/guest/package-bridge.cpp" -o "$base/mnos-convert-production"
    c++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$source_root/live/src" "-DMNOS_BRIDGE_TEST_NATIVE_ARCH=\"$arch\"" "$source_root/native/guest/package-bridge.cpp" -o "$base/mnos-convert"
    local bridge=$base/mnos-convert production=$base/mnos-convert-production
    apt-get update > "$base/update.log" 2>&1
    "$production" inspect "$base/local/local app's package.deb" > "$base/inspect.log"
    grep -Fxq 'MNOS-CONVERT INSPECT PASS' "$base/inspect.log"
    grep -Fq 'Depends: mnos-bridge-dep (= 1.0)' "$base/inspect.log"
    "$production" inspect "$base/local/compatible-riscv64.deb" >/dev/null
    for bad in wrong-amd64.deb wrong-arm64.deb;do
        if "$production" inspect "$base/local/$bad" > "$base/rejected.log" 2>&1;then exit 1;fi
        grep -Fq 'Incompatible package architecture' "$base/rejected.log"
    done
    if "$production" inspect "$base/local/control.deb" > "$base/control-rejected.log" 2>&1;then exit 1;fi
    if LC_ALL=C grep -q $'\033' "$base/control-rejected.log";then printf 'Archive diagnostics leaked a terminal escape.\n' >&2;exit 1;fi
    if [ "$arch" != riscv64 ];then
        if "$production" apt mnos-bridge-apt > "$base/runtime-rejected.log" 2>&1;then exit 1;fi
        grep -Fq 'only inside the mnOS Debian riscv64' "$base/runtime-rejected.log"
    fi
    ln -s "$base/local/local app's package.deb" "$base/local/link.deb"
    ln -s "$base/local" "$base/linked-directory"
    mkfifo "$base/local/pipe.deb"
    printf 'not a Debian package\n' > "$base/local/invalid.deb"
    for bad in "$base/local/link.deb" "$base/linked-directory/local app's package.deb" "$base/local/pipe.deb" "$base/local/invalid.deb" /proc/version;do
        if timeout 5 "$production" inspect "$bad" > "$base/rejected.log" 2>&1;then exit 1;fi
    done
    if printf 'n\n' | "$bridge" install "$base/local/local app's package.deb" > "$base/declined.log" 2>&1;then exit 1;fi
    test ! -e "$base/root/usr/share/mnos-bridge-test/mnos-bridge-local"
    # The inspected input is snapshotted: replacing the pathname after the
    # trust prompt must not substitute a different archive for APT.
    cp "$base/local/local app's package.deb" "$base/local/changing.deb"
    mkfifo "$base/answer"
    "$bridge" install "$base/local/changing.deb" < "$base/answer" > "$base/install.log" 2>&1 & local installer=$!
    exec 8>"$base/answer"
    for attempt in {1..200};do
        if grep -Fq 'Trust and install this file?' "$base/install.log";then break;fi
        sleep .05
    done
    grep -Fq 'Trust and install this file?' "$base/install.log"
    local snapshot=
    for candidate in /var/tmp/mnos-convert.*;do
        if [ -f "$candidate/package.deb" ] && cmp -s "$candidate/package.deb" "$base/local/changing.deb";then snapshot=$candidate;break;fi
    done
    test -n "$snapshot"
    test "$(stat -c %a "$snapshot")" = 700
    test "$(stat -c %a "$snapshot/package.deb")" = 600
    cp "$base/local/wrong-amd64.deb" "$base/local/changing.deb"
    printf 'y\ny\n' >&8
    exec 8>&-
    wait "$installer"
    test ! -e "$snapshot"
    test "$(cat "$base/root/usr/share/mnos-bridge-test/mnos-bridge-local")" = original-mnos-bridge-local
    test "$(cat "$base/root/usr/share/mnos-bridge-test/mnos-bridge-dep")" = original-mnos-bridge-dep
    grep -Fq 'mnos-bridge-probe.desktop' "$base/install.log"
    grep -Fxq 'Installed: mnos-bridge-local 1.0 all' "$base/install.log"
    "$bridge" apps mnos-bridge-local | grep -Fq 'Native: linux open mnos-bridge-probe.desktop'
    "$bridge" apps mnos-bridge-local > "$base/desktop-inventory.log"
    grep -Fxq 'mnos-nested-probe.desktop' "$base/desktop-inventory.log"
    if grep -Fq 'space name.desktop' "$base/desktop-inventory.log";then exit 1;fi
    printf 'y\ny\n' | "$bridge" install "$base/local/dash-name.deb" > "$base/local-dash.log" 2>&1
    grep -Fxq 'Installed: mnos-bridge-dash- 1.0 all' "$base/local-dash.log"
    printf 'y\n' | "$bridge" apt mnos-bridge-apt > "$base/apt-install.log" 2>&1
    grep -Fxq 'Installed: mnos-bridge-apt 1.0 all' "$base/apt-install.log"
    "$bridge" install mnos-bridge-apt > "$base/apt-existing.log" 2>&1
    printf 'y\n' | "$bridge" apt g++ > "$base/apt-plus.log" 2>&1
    test -e "$base/root/usr/share/mnos-bridge-test/g++"
    # One repository query may return partial or regex-expanded results. Every
    # requested exact target must resolve before any APT mutation begins.
    local before
    before=$(sha256sum "$base/root/var/lib/dpkg/status")
    for other in mnos-bridge-does-not-exist 'mnos-bridge-.' mnos-bridge-apt+;do
        if "$bridge" apt mnos-bridge-unused "$other" > "$base/batch-rejected.log" 2>&1;then exit 1;fi
        test "$(sha256sum "$base/root/var/lib/dpkg/status")" = "$before"
        test ! -e "$base/root/usr/share/mnos-bridge-test/mnos-bridge-unused"
    done
    printf 'y\n' | "$bridge" apt mnos-bridge-batch-b mnos-bridge-batch-a g++ mnos-bridge-batch-a > "$base/batch-install.log" 2>&1
    grep -Fxq 'Installed: mnos-bridge-batch-a 1.0 all' "$base/batch-install.log"
    grep -Fxq 'Installed: mnos-bridge-batch-b 1.0 all' "$base/batch-install.log"
    test -e "$base/root/usr/share/mnos-bridge-test/mnos-bridge-batch-a"
    test -e "$base/root/usr/share/mnos-bridge-test/mnos-bridge-batch-b"
    # Qualified/unqualified requests for the same base retain independent APT
    # candidate selection; request order must not affect the selected package.
    "$bridge" apt mnos-bridge-batch-a mnos-bridge-batch-a:all > "$base/batch-overlap.log" 2>&1
    "$bridge" apt mnos-bridge-batch-a:all mnos-bridge-batch-a > "$base/batch-overlap-reversed.log" 2>&1
    for file in "$base/batch-overlap.log" "$base/batch-overlap-reversed.log";do
        test "$(grep -Fxc 'Installed: mnos-bridge-batch-a 1.0 all' "$file")" = 2
    done
    printf 'y\n' | "$bridge" apt mnos-bridge-empty > "$base/empty-install.log" 2>&1
    "$bridge" apps mnos-bridge-empty > "$base/empty-apps.log"
    grep -Fq 'No desktop entries' "$base/empty-apps.log"
    # The combined query must still refuse an unpacked/unconfigured record.
    cp "$base/root/var/lib/dpkg/status" "$base/status-complete"
    sed '/^Package: mnos-bridge-empty$/,/^$/s/^Status: install ok installed$/Status: install ok unpacked/' "$base/status-complete" > "$base/root/var/lib/dpkg/status"
    if "$bridge" apps mnos-bridge-empty > "$base/unconfigured.log" 2>&1;then exit 1;fi
    grep -Fq 'not fully installed' "$base/unconfigured.log"
    cp "$base/status-complete" "$base/root/var/lib/dpkg/status"
    before=$(sha256sum "$base/root/var/lib/dpkg/status")
    for target in mnos-bridge-apt- 'mnos-bridge-.' 'mnos-bridge-apt+' --allow-unauthenticated 'mnos-bridge-apt;touch /tmp/bridge-injection' mnos-bridge-apt:amd64;do
        if "$bridge" apt "$target" > "$base/selector-rejected.log" 2>&1;then exit 1;fi
        test "$(sha256sum "$base/root/var/lib/dpkg/status")" = "$before"
    done
    if printf 'y\ny\n' | "$bridge" install "$base/local/conflict.deb" > "$base/no-remove.log" 2>&1;then exit 1;fi
    test -e "$base/root/usr/share/mnos-bridge-test/mnos-bridge-apt"
    test ! -e "$base/root/usr/share/mnos-bridge-test/mnos-bridge-conflict"
    if "$bridge" apt python3-mnos-bridge </dev/null > "$base/python-eof.log" 2>&1;then exit 1;fi
    grep -Fq 'Installation cancelled' "$base/python-eof.log"
    printf 'y\ny\n' | "$bridge" apt python3-mnos-bridge > "$base/python-accepted.log" 2>&1
    test -e "$base/root/usr/share/mnos-bridge-test/python3-mnos-bridge"
    printf 'tampered\n' >> "$base/repo/mnos-bridge-tampered.deb"
    if printf 'y\n' | "$bridge" apt mnos-bridge-tampered > "$base/tampered.log" 2>&1;then exit 1;fi
    grep -Eq 'Hash Sum mismatch|unexpected size' "$base/tampered.log"
    test ! -e "$base/root/usr/share/mnos-bridge-test/mnos-bridge-tampered"
    if runuser -u nobody -- "$bridge" apt mnos-bridge-apt > "$base/nonroot.log" 2>&1;then exit 1;fi
    grep -Fq 'require guest root' "$base/nonroot.log"
    test "$(sha256sum /var/lib/dpkg/status)" = "$global_status_before"
    printf 'PASS package bridge: real signed APT dependency install, stable DEB snapshot, architecture guards, batched exact candidates, combined installed inventory, no removal, notices, desktop IDs, nonroot denial and tamper rejection\n'
    printf 'Bridge evidence: %s\n' "$base"
}

case "${1:-}" in
    prepare) prepare "${2:?fixture directory}";;
    run) run_tests "${2:?fixture directory}";;
    '') work=$(mktemp -d /tmp/mnos-bridge-test.XXXXXX);prepare "$work";run_tests "$work";;
    *) exit 2;;
esac
