#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
mkdir -p build/desktop
export GUEST=0
# process_ci runs the entire sanitizer suite and checks the ELF kernels. Keep
# its log for the release instead of compiling and running that suite twice.
bash tests/process_ci.sh 2>&1 | tee build/desktop/process-regression.log
cp build/process-host-tests.log build/desktop/host-tests.log
installer/build.sh | tee build/desktop/build.log
bash tests/rebuild_media.sh | tee build/desktop/rebuild.log
c++ -std=c++17 -O2 -Wall -Wextra -Werror tests/desktop_vm.cpp -o build/desktop-vm
for arch in amd64 arm64; do
  build/desktop-vm build/desktop "$arch" 2>&1 | tee "build/desktop/validation-$arch.log"
done
c++ -std=c++17 -O2 -Wall -Wextra -Werror tests/factor_vm.cpp -lcrypto -o build/factor-vm
for arch in amd64 arm64; do
  build/factor-vm build/desktop "$arch" 2>&1 | tee "build/desktop/factor-validation-$arch.log"
done
# The desktop changes focus after an authentication boundary.
c++ -std=c++17 -O2 -Wall -Wextra -Werror tests/arm64_console.cpp -o build/arm64/console-test
build/arm64/console-test build/arm64 2>&1 | tee build/desktop/arm64-console-regression.log
cc -std=c11 -O2 -Wall -Wextra -Werror tools/screenshots.c -lz -o build/screenshots
build/screenshots build/desktop
