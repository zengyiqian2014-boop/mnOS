# Linux guest on the original mnOS kernel

The host remains the original C/assembly mnOS kernel. Its own RV64GC/Sv39
interpreter runs Linux 6.12 and Debian riscv64; neither QEMU nor a hidden Linux
host executes guest instructions in the installed system. QEMU and libslirp
are used only by build/test tools. This is software interpretation, not hardware
virtualization. See [edition boundaries](../../EDITIONS.md).

Host authentication deadlines and displayed uptime use the calibrated hardware
counter, independently of timer interrupt delivery. A sustained KVM interpreter
load previously caused delayed PIT interrupts to advance the session clock by
235 seconds in three real seconds after the load stopped. The focused session
regression reproduces ten minutes of load and checks uptime while busy, root
permission transitions afterward, and the absence of clock catch-up. The root
session still expires after five minutes; this fix does not lengthen its lifetime.

The guest includes APT, glibc, a dynamic linker, Xorg/fbdev, Xterm, twm,
the C++ mnOS application center, Firefox ESR, Mousepad, Thunar, the C++ toolchain,
standard file/process/network commands, nano and a categorized offline toolkit.
The toolkit contains 32 entries backed by 28 Debian packages: Nmap, Netcat,
Socat, Tcpdump, Curl, Dig, Traceroute, OpenSSH, IP/SS, GDB, Strace, Binutils,
File/XXD, OpenSSL/SHA-256, GCC/G++, GNU assembler, NASM, Make, CMake, Ninja,
pkg-config, Git, Htop, Lsof, Lsblk and Unzip. This is a starting network/reversing
toolkit, not a claim to include every CTF framework. GDB's required Python
libraries are retained as upstream dependencies; the launcher is C++.
Software must have a riscv64
or architecture-independent build. An AMD64 or ARM64 DEB is not translated into
another architecture by unpacking it. Official VS Code AMD64/ARM64 packages
therefore remain a Linux Edition feature; arbitrary applications and 3D/GPU
acceleration are not promised.

## Build

Use the dependencies in `native/Builder.Dockerfile`. Inside a disposable root
builder with a registered `qemu-riscv64` binfmt handler and permission to mount
`/proc`:

```sh
cd native
guest/build.sh
bash tests/guest_boot.sh
bash guest/build-debian.sh
make host-tests
GUEST=1 installer/build.sh
```

`tests/guest_boot.sh` runs the compiled Linux image and its initial RAM disk
in the hosted build of the mnOS interpreter. It checks the running kernel and
BusyBox versions, a shell pipeline and a clean shutdown. It uses the minimum
128 MiB guest configuration. The device tree is handed off below 64 MiB and
the 3 MiB framebuffer starts at 64 MiB. The installed desktop sizes guest RAM
separately. APT and GUI application checks run later on the installed system.

`build.sh` verifies the SHA-256 digests of Linux 6.12.121, BusyBox 1.38.0
and musl 1.2.6. The latter includes the upstream fix for CVE-2025-26519.
BusyBox labels 1.38.0 unstable. This remains preview media. Build output for
the static toolchain and kernel is cached separately for each set of source
digests. Use a fresh trusted build directory for releases. The packaging step
checks the three archives again against `SOURCES.sha256` before adding them.

The guest kernel build checks its final configuration for strong stack
protection, strict kernel RWX, hardened user copies, fortified memory
operations and list integrity checks. These options apply inside the guest.
The interpreter itself runs with native kernel privileges. It is unsuitable
as a security boundary for running untrusted code.

The small bootstrap uses static LP64/musl. The Debian filesystem uses the normal
LP64D/glibc ABI; the original interpreter implements F and D without host floating
point. Debian packages are authenticated by Debian's archive keys. Package
versions are recorded in `build/guest/DEBIAN-PACKAGES.tsv`; builds use the current
Debian 13 repositories and are not bit-for-bit reproducible across repository
updates. mnOS programs use C/C++/assembly, not Python or Java. GTK build tools
and their unused dependencies are removed after compilation; only dependencies
needed by the selected runtime packages remain. The package manifest records them.

`prepare-debian.sh` produces `rootfs.squashfs`. The native installer embeds this
file together with Linux, so booting the guest and opening its included desktop
does not require a download. Installing additional packages with APT requires
network access. An integrated installer is larger than the separate USB driver
preview; compare filenames, checksums and package manifests, not size alone.

On AMD64, a large EFI file can overlap the ELF's fixed low-memory destination:
firmware selects the PE address while a temporary file buffer is still live.
When a fixed allocation fails, the loader stages the ELF above its destination
and copies it only after `ExitBootServices`. A separate assembly handoff uses
its own stack and page tables while the original EFI image is overwritten.
The final firmware map must cover the entire destination with reclaimable RAM;
runtime services, ACPI/NVS, MMIO, holes and invalid descriptors are refused.
Only the temporary ELF staging pages are returned to the physical allocator.
`bash tests/efi_large.sh` exercises this path using a test-only 768 MiB payload
on a 2 GiB QEMU machine, with TPM-backed enrollment and no-entropy refusal.
The synthetic payload is never included in installation media.

The outer ARM64 QEMU/TCG test also interprets the original host, so cold browser
startup can take much longer than on a directly executed host. A previous pass
needed 13.35 billion guest instructions and 54 minutes of interpreter time before
the Firefox window appeared. The window wait is bounded to 4500 seconds, followed
by an independent check that the actual page's JavaScript paints its canvas.
Tests record window/render timings; failures include visible X11 window titles,
process/memory/session diagnostics and the guest display rather than only host
statistics. Browser sandboxing and Debian security updates remain enabled.

Before ISO packaging, `verify-image.sh` extracts the guest's init, desktop
session, launchers and corresponding application sources. It compares them
with the current build inputs, checks the executable architecture and validates
the guest kernel configuration and hashes. A stale staging directory fails
the build instead of producing an ISO with an older initialization script.

The Debian builder precomputes Fontconfig's le64 caches after rounding font
directory timestamps to SquashFS's second precision. This avoids invalidating
the caches and rescanning all fonts during the first interpreted X11 launch.
It also generates the MIME cache needed by GTK's embedded icons. The guest
kernel enables shared memory and memfd; init mounts `/dev/shm` as a separate
tmpfs with mode 1777, `nosuid` and `nodev`. Pages are allocated on demand, with
the kernel's default size limit proportional to the guest's RAM.

## Use and persistence

On the host, `linux open applications` asks to enable simulation, then starts the
application center in X11. `linux open desktop` shows the graphical terminal.
`linux start` opens the line console. F5 returns to the host. In the Linux window:

```sh
apt update
apt install x11-utils
apt list --installed
mnos-gui list
mnos-gui show network
mnos-gui list reverse
mnos-tools list
mnos-tools packages
mnos-tools help nmap
mnos-tools open gdb
mnos-tools check
mnos-gui open firefox-esr.desktop
mnos-gui run mousepad /root/example.txt
# In Xterm, applications open real windows:
xmessage 'Hello from Debian'
nano /root/example.txt
poweroff
```

A cold X11/GTK start on an outer software VM can take many minutes. The launcher
keeps the request pending for up to 30 minutes while its session supervisor is
alive, and reports an early exit immediately. Startup details are in
`/tmp/mnos-gui.log` and `/run/mnos-gui/session.log`; failures also appear in the
Linux terminal. This is a bounded compatibility path, not a claim of interactive
performance on every host.

The application center discovers visible installed `.desktop` entries through
GIO, refreshes on installation, and searches names, IDs and descriptions. Its
Install action opens an APT terminal through `mnos-pkg`. Programs without desktop
entries can use `mnos-gui run PROGRAM [ARG...]`; argument splitting never invokes
a shell. `show`, `desktop`, `hide` and `status` reuse one graphical session.
Requests use a private Unix socket with peer-UID checks and bounded async reads.
Closing the center hides its window, leaving other applications running.
If a launched child exits with an error or signal, the center reopens with the
failure and records it in `/run/mnos-gui/session.log`.

The category selector combines with text search: Applications, Network, Reverse
engineering, Cryptography, Development and System. Tool icons open a terminal
with the tool's purpose, example and its own help; they do not launch a scan or
modify a device. `mnos-tools run TOOL [ARG...]` executes the actual tool directly
from a standard system directory, preserving literal arguments and exit status.
Commands can also be run by their normal names. `mnos-tools check` fails if any
catalog executable is missing, including after an APT removal. `mnos-tools help
-cn` is Chinese; `--help` is English. GCC produces riscv64 executables; NASM's
x86 output requires another execution environment.

`mnos-pkg install` asks an additional default-no confirmation for explicitly named
Python packages and `linux-libc-dev`. APT still shows dependencies and its own
confirmation. Header files consume disk space; they are not runtime libraries
and do not themselves cause memory leaks. Direct `apt` retains upstream behavior.

### Importing Debian packages

The next source build includes a C++ package bridge, `mnos-convert`. It installs
compatible Debian packages into this guest; it does not translate a Linux ELF
into the original kernel's syscall ABI or change its CPU architecture.

From the original desktop terminal:

```text
linux convert mousepad
linux inspect /root/Downloads/application.deb
linux convert /root/Downloads/application.deb
linux open org.xfce.mousepad.desktop
```

First use retains the Linux enable/deny prompt. File paths refer to the Linux
guest, not the original MNFS filesystem; download or copy the DEB inside the
guest first. The Linux application center's Install dialog accepts an APT
package name or lets the user select a guest-local DEB. Inspection/installation
runs in a visible terminal so confirmations and failures remain readable.

Inside the Linux environment:

```sh
mnos-convert inspect ./application.deb
mnos-convert install ./application.deb
mnos-convert apt mousepad
mnos-convert apps mousepad
mnos-convert open org.xfce.mousepad.desktop
```

Inspection reports package identity and architecture without running maintainer
scripts. Import validates a private copy before APT installs it, resolves
dependencies, preserves APT confirmation and reports installed desktop IDs.
The copy lives in a private directory under `/var/tmp`, on the installed
guest's disk overlay rather than its RAM-backed `/tmp`, and is removed when
the command finishes.
Only `riscv64`/`all` packages match this guest, including when the outer mnOS
host is AMD64 or ARM64. APT packages come from the configured signed repositories;
a local DEB is user-supplied code, not automatically authenticated by APT.
Missing dependencies need network access. After successful installation the
application list refreshes, and `linux open ID.desktop` launches the program in
the same graphical guest. A failed install never reports conversion success.

Official AMD64/ARM64 VS Code DEBs still cannot run in this RV64 guest. Repacking
them, changing their `Architecture` field, or renaming their ELF files would not
make their instructions or system calls compatible.

Use `help` / `help -cn` in either environment. Guest root has no host account
privileges. The host's authenticated user owns a private sparse 8 GiB
`linux-data.img` in their MNFS home directory. Linux mounts the bundled SquashFS
read-only and an ext4 upper layer from this file. Packages and files survive a
clean shutdown. A run without an installed disk uses temporary storage. A locked
or invalid existing data disk prevents startup instead of silently replacing it.

Power off inside Linux before `linux stop`, logging out or powering off the host.
Forced stop is equivalent to a power failure: unflushed work can be lost. Stopping
wipes RAM, not the persistent data file. Closing the window leaves jobs running.
The guest defaults off after every host login. `linux pause` freezes execution;
`linux resume` continues it. Ordinary idle waits yield the CPU without stopping
scheduled jobs. Guest time follows the host's monotonic timer.

At 100 Hz, a fixed 100,000 instructions per tick capped a busy guest at
10 million instructions per second. When the host finishes that work early,
the guest can use the rest of a 5 ms time slice, up to 500,000 instructions in
total. Slower hosts keep the original 100,000 instruction budget and 32 ms
guard. The host checks the clock between batches of at most 1,024 instructions.
A device request can take longer. These limits apply to a running guest only.
An idle or paused guest receives no extra work.

RAM defaults to half the available host memory, up to 1 GiB. `linux memory MIB`
changes the limit while stopped (128 MiB..512 GiB, bounded by available host RAM).
The host reserves 32 MiB and allocates private pages on demand. For APT/X11, use
at least 768 MiB guest RAM and a 4 GiB host. A larger limit is not extra physical
RAM and does not add CPUs. There is one interpreted CPU.

## Device boundary

`guest_devices.c` validates guest physical buffers, sizes and disk offsets.
The host advertises a 128 KiB maximum disk request. The Linux driver gathers
each bio into a bounded contiguous buffer, so one host transaction persists the
request instead of committing every 4 KiB page separately. Older hosts retain
the 4 KiB fallback. This is synchronous batching: a successful write still
finishes the MNFS transaction before returning, and PREFLUSH/FUA are preserved.
The AMD64 ATA driver additionally negotiates up to 16 sectors per MULTIPLE PIO
phase. Unadvertised or rejected MULTIPLE mode keeps single-sector commands;
partial I/O errors are returned without retrying writes. Cache flushes and
30-second device timeouts remain. This reduces status polling, but is not a
measurement of overall speed and does not add DMA or hardware virtualization.
Supervisor-only SBI extension `0x09004d4e` provides:

- Read-only bundled SquashFS and the private writable data file, never a raw host disk.
- Ethernet frames through the original VirtIO 1.0 PCI/MMIO driver. Linux handles
  TCP/IP and obtains its address through DHCP. Only one guest owns this NIC.
- Keyboard and absolute pointer events, host CSPRNG entropy and initial time.

Xorg renders to a reserved 1024x768 XRGB framebuffer that the original GUI reads.
There is no host filesystem passthrough or accelerated 3D. Physical Wi-Fi,
non-VirtIO NICs and universal hardware compatibility are not implemented here.
The interpreter is a bounded kernel component, not yet a separately isolated
native user process; this is not a security certification.

## Validation

`make host-tests` covers integer-only floating point, ISA/MMU/privilege checks,
SBI buffer boundaries, disk bounds, consent, session changes and RAM wiping under
ASan/UBSan. `tools/guest-desktop.c` runs the same interpreter/device implementation
on a development host, using libslirp only as the test NIC. It supports
`MNOS_GUEST_COMMANDS`, `MNOS_GUEST_INPUT` and `MNOS_GUEST_EVENTS` FIFOs.

Hosted execution is not evidence of a native boot. The release gate is
`MNOS_TEST_LINUX_GUEST=1 build/desktop-vm build/desktop amd64` and `arm64`:
install to a new disk, remove the ISO, boot the original kernel, authenticate,
write a 1 MiB binary file and verify its checksum again after guest poweroff,
run signed APT update/install over native VirtIO, open X11, deliver real input,
discover installed apps, open the real GTK center and Mousepad, and check pixels
painted by JavaScript in a real Firefox window, compile and execute C++, hit a
GDB breakpoint, record real syscalls with Strace, discover a loopback service
with Nmap, and open a categorized tool's help in Xterm,
shut down and verify package/file persistence. `MNOS_TEST_PROXY` can set a test
network proxy; no development proxy is baked into the image.

The native-boot test checks the bundled GUI before downloading packages. Its two
APT steps each have a one-hour ceiling and report elapsed time: parsing the full
Debian catalog under an outer QEMU software CPU can take billions of interpreted
instructions. AMD64 and ARM64 run in separate CI jobs on matching host
architectures; the release gate requires both, their matching source commit and
identical guest package versions. GUI startup/window waits are bounded at 30
minutes (one hour for the browser). A single C++ `mnos-window-wait` process
keeps an X11 connection open and waits for window creation, mapping and title
change events, including hidden ancestors and reparented windows. It sleeps on
the connection instead of repeatedly querying every window or dynamically
linking `xdotool` while the application starts. Timeout diagnostics include the GUI
session log; CI also retains the last captured framebuffer after a failure.
When `/dev/kvm` is available on a matching
architecture, the **test host** can use it;
`MNOS_TEST_TCG=1` forces TCG. This does not add hardware acceleration to the
installed RV64 guest. The tests also boot without CPU/VirtIO random devices to
exercise the UEFI TPM entropy fallback and refusal when all trusted sources are absent.

`bash native/tests/gui_apps.sh` separately tests the GTK service and CLI under
Xvfb: window-wait timeouts, hidden/renamed/reparented windows, desktop discovery,
tool categories and a real help terminal, hidden entries, literal arguments and a
silent client's inability to block the UI. These hosted checks complement the
native boot tests; they do not replace them. Firefox runs with its standard
sandbox; the guest kernel enables user namespaces and seccomp for that purpose.

## Sources and licenses

The release publisher verifies corresponding sources before upload. Archives
above the per-asset size limit are split into numbered parts without dropping
files. `SOURCE-ARCHIVES.sha256` retains each original archive's hash;
`SOURCE-ARCHIVES.md` explains reassembly, and `SHA256SUMS` checks each
downloaded part against the release manifest. No padding is added to the ISO.

Linux and `mnos_devices.c` use GPL-2.0-only; BusyBox uses GPL-2.0-only; musl uses
MIT. Native interpreter/device/UI code uses GPL-3.0-or-later. Debian components
retain `/usr/share/doc/*/copyright`. Preserve source hashes, kernel/BusyBox
configs, package versions and complete corresponding upstream sources when
publishing binary releases. The Debian rootfs is upstream software, not a claim
that the Linux kernel or desktop programs were authored by mnOS.

`linux stats` reports the current guest's retired instructions, interpreter time,
private-disk I/O time, calls, transferred bytes and errors. Times have millisecond
resolution; disk time is included in interpreter time. Counters reset when the
guest stops and are available only to its signed-in host owner.
