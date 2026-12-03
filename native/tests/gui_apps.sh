#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
umask 022
root=$(cd -- "$(dirname "$0")/../.." && pwd)
if [ -z "${DISPLAY:-}" ];then exec xvfb-run -a bash "$0";fi
work=$(mktemp -d)
export MNOS_GUI_DIRECTORY=$work/socket-dir MNOS_GUI_NO_START=1
export XDG_DATA_HOME=$work/data XDG_DATA_DIRS=/usr/local/share:/usr/share HOME=$work/home LC_ALL=C
mkdir -p "$HOME"
server=
manager=
cleanup() { for pid in "$server" "$manager";do if [ -n "$pid" ];then kill "$pid" 2>/dev/null || :;wait "$pid" 2>/dev/null || :;fi;done; }
trap cleanup EXIT
c++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$root/live/src" "$root/native/guest/app-center.cpp" $(pkg-config --cflags --libs gtk+-3.0 gio-unix-2.0) -o "$work/mnos-apps"
c++ -std=c++17 -O2 -Wall -Wextra -Werror "$root/native/guest/gui-client.cpp" -o "$work/mnos-gui"
c++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$root/live/src" "-DMNOS_TOOLS_PROGRAM=\"$work/mnos-tools\"" "$root/native/guest/toolkit.cpp" -o "$work/mnos-tools"
c++ -std=c++17 -O2 -Wall -Wextra -Werror -DMNOS_TOOLKIT_BUILDER "-DMNOS_TOOLS_PROGRAM=\"$work/mnos-tools\"" "$root/native/guest/toolkit.cpp" -o "$work/toolkit-builder"
"$work/toolkit-builder" --desktop-dir "$XDG_DATA_HOME/applications"
bash "$root/native/tests/toolkit.sh" "$work/mnos-tools" "$work/toolkit-builder"
c++ -std=c++17 -O2 -Wall -Wextra -Werror "$root/native/guest/window-wait.cpp" $(pkg-config --cflags --libs x11) -o "$work/mnos-window-wait"
c++ -std=c++17 -O2 -Wall -Wextra -Werror "$root/native/tests/window_wait.cpp" $(pkg-config --cflags --libs x11) -o "$work/window-wait-test"
"$work/window-wait-test" "$work/mnos-window-wait"
# Match the shipped guest WM: a mapped window can be covered or still await
# its first GTK paint. Exercise actual reparenting and raising under twm.
cat > "$HOME/.twmrc" <<'EOF'
NoGrabServer
RandomPlacement
TitleFont "fixed"
MenuFont "fixed"
IconFont "fixed"
ResizeFont "fixed"
EOF
twm > "$work/twm.log" 2>&1 & manager=$!
c++ -std=c++17 -O2 -Wall -Wextra -Werror "$root/native/tests/gui_apps.cpp" $(pkg-config --cflags --libs gtk+-3.0 x11) -o "$work/gui-test"
"$work/mnos-apps" --serve > "$work/server.log" 2>&1 & server=$!
for attempt in {1..100};do
    if [ -S "$MNOS_GUI_DIRECTORY/socket" ];then break;fi
    sleep .05
done
kill -0 "$manager" || { cat "$work/twm.log";exit 1; }
"$work/gui-test" "$work" "$work/mnos-gui" "$work/mnos-window-wait" || { cat "$work/server.log" "$work/twm.log";exit 1; }
c++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$root/live/src" "-DMNOS_CONVERT_PROGRAM=\"$work/gui-package-test\"" "$root/native/tests/gui_packages.cpp" $(pkg-config --cflags --libs gtk+-3.0 gio-unix-2.0 x11) -o "$work/gui-package-test"
"$work/gui-package-test" "$work"
printf 'GUI paint evidence: %s/appcenter-painted.ppm\n' "$work"
