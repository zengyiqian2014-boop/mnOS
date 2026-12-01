#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Exercise the real tool dispatcher; no executable stubs replace its programs.
set -euo pipefail
program=$(realpath "${1:?Usage: toolkit.sh TOOL_PROGRAM TOOL_BUILDER}")
builder=$(realpath "${2:?}")
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
"$program" --help > "$work/help"
grep -q '^mnOS Linux toolkit$' "$work/help"
"$program" help -cn > "$work/help-cn"
grep -q 'mnOS Linux 工具箱' "$work/help-cn"
"$program" packages > "$work/packages"
"$builder" --packages > "$work/build-packages"
cmp "$work/packages" "$work/build-packages"
test "$(sort -u "$work/packages" | wc -l)" = "$(wc -l < "$work/packages")"
"$program" list crypto > "$work/list"
awk -F '\t' 'NF != 5 || $2 != "crypto" {exit 1} END {if (NR != 2) exit 1}' "$work/list"
for args in 'list missing' 'run missing' 'help missing' 'open missing' 'help sha256sum extra'; do
    # Intentional splitting: only the fixed test cases above are used.
    if "$program" $args > "$work/error" 2>&1; then echo "Invalid request accepted: $args" >&2;exit 1;fi
done
"$program" help sha256sum > "$work/tool-help"
grep -q 'Usage:.*sha256sum' "$work/tool-help"
# Names containing shell syntax must be passed literally. An untrusted PATH
# must not replace a catalog tool, even when it supplies an executable match.
cd "$work"
printf 'abc' > '$(touch injected); $HOME'
mkdir bin
printf '#!/bin/sh\ntouch path-hijacked\nexit 99\n' > bin/sha256sum
chmod +x bin/sha256sum
PATH="$work/bin:$PATH" "$program" run sha256sum '$(touch injected); $HOME' > sum
grep -q '^ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad' sum
test ! -e injected && test ! -e path-hijacked
if "$program" run sha256sum missing-file > /dev/null 2>&1; then echo 'Lost real tool failure status' >&2;exit 1;fi
"$builder" --desktop-dir "$work/entries"
test "$(find "$work/entries" -name '*.desktop' | wc -l)" = "$("$program" list | wc -l)"
if command -v desktop-file-validate >/dev/null; then desktop-file-validate "$work/entries/"*.desktop;fi
printf 'PASS toolkit: real program help, literal argv, fixed executable paths, categories, localized help, package/desktop inventory, exit status\n'
