# mnOS native kernel and desktop

[Standalone native installation and security notes / 自研版安装和安全说明](SECURITY.md)

[Signing both the native installer and the on-disk kernel / 自研版 Secure Boot](installer/SECURE-BOOT.md)

Build the standalone installer with `GUEST=0 sh installer/build.sh` in the
native builder. The host kernel on both targets comes from this directory.
The standalone images contain the mnOS GUI and native applications. Linux
software requires the separate guest-enabled build described below.

Press `L` on the disk selection screen to switch the installer between English
and Simplified Chinese for this session. Use `R` to rescan. Check the disk
number, capacity and connection on both screens. **Typing `ERASE` and pressing
Enter deletes every partition on that disk.** Escape cancels at the confirmation
screen. The installer checks the same device path, media ID and sector count
before writing. Keep the drive attached. Some devices cannot reliably report
replacement media. The UEFI header displays the boot policy for this launch.

After setup of the data volume, the installer reads the boot file back from
the target disk and compares every byte. On a large image this can take about
as long as writing it. The second half of the bar advances as data matches.
Wait for the completion screen before removing the media.

By default the installer places mnOS first in the firmware boot order after
verifying the written disk. Press `U` during disk selection to leave the
existing order alone. Other entries and the Secure Boot trust store are
preserved. Remove the installer after success. If UEFI variables are
read-only or temporary, select the installed disk in the firmware boot menu.

Native 0.11 includes the original C RV64GC/Sv39 machine and a real Linux
guest with APT, Firefox ESR and an X11 application center: build with `GUEST=1` after
`guest/build.sh` and `bash guest/build-debian.sh`. This executes Linux
inside the native desktop; it does not add a host Linux ABI. See
[two editions and exact runtime limits](../EDITIONS.md). `system` unifies native
status queries; `linux` controls the guest. The older release notes below
describe builds without the guest payload.

[Current installation and application guide](https://github.com/zengyiqian2014-boop/mnOS/releases/download/v0.11-native-preview.1/EDITIONS.md)
· [Historical desktop 0.4 installation guide](DESKTOP.md)

Current development source adds file-manager rename, copy/cut/paste and pagination,
editor path tracking, atomic sparse-file copying, and controlled Linux stop/restart.
See the [native workspace guide](WORKSPACE.zh.md) for shortcuts, persistence and
shutdown limits. These additions are newer than the published 0.11 installers.

The 0.11 offline installers include 433 Debian binary packages and 32 categorized
tool entries. AMD64 and ARM64 both passed installation, disk boot with the ISO
removed, APT transactions, real Firefox JavaScript rendering, editor input,
C++ compilation, GDB breakpoints, Strace and loopback Nmap tests. The corresponding
package inventory, screenshots and logs are attached to the release. This is
still a development preview; [measured application startup times](https://github.com/zengyiqian2014-boop/mnOS/releases/download/v0.11-native-preview.1/PERFORMANCE.md)
show the substantial cost of software interpretation.

An experimental x86_64 and ARM64 kernel written in freestanding C and assembly.
The desktop installer uses our original x86 UEFI loader. Legacy BIOS diagnostic
media use GRUB Multiboot2; ARM64 supports direct FDT boot and UEFI
with FDT or ACPI. Linux does not run underneath either kernel. See the
[ARM64 build, tests and compatibility limits](arch/arm64/README.md).
The implemented list below describes x86 unless stated otherwise.
The GNU toolchain, GRUB and Noto font are external components. Original code is
GPL-3.0-or-later; the font license is in `assets/FONT-LICENSE.txt`.

## Implemented

- Sparse physical page allocation up to **64 TiB of physical address space**,
  limited further by the processor's address width. High RAM has a separate
  direct map; page tables use 1 GiB pages when available and 2 MiB/4 KiB otherwise.
- Dynamic CPU records discovered through ACPI MADT, including 32-bit x2APIC IDs.
  There is **no fixed CPU-count array cap**. Each online CPU has its own guarded
  stacks, TSS, page tables, ring-3 tasks and preemptive timer. Idle uses HLT.
- Supervisor/user separation, W^X, NX, null/stack guards, CR0 write protection,
  optional SMEP/SMAP and checked system-call pointers. SWAPGS protects per-CPU
  context when a user process clears its GS selector.
- Original ELF64 static executable loader shared by x86_64 and ARM64. Current
  source accepts files up to 64 KiB, mapping up to 127 image pages in a private
  2 MiB window plus one guarded stack page. RX, read-only and RW/NX segments can
  span multiple separately allocated pages; BSS and page padding start zeroed.
  Invalid architecture, out-of-range segments, overlapping pages, W+X, dynamic
  linking, TLS and invalid entry points are rejected before loading. Partial
  allocation failures release all owned pages. The original small probe ABI
  remains supported. This expansion is newer than the published 0.11 image.
- Dynamic native processes on both architectures: independent address spaces,
  timer preemption, round-robin ready queue, sleep deadlines, process ownership,
  per-process statistics and deferred reclamation after switching page tables.
  Process descriptors come from the physical allocator, not a fixed app array.
- Original [MNFS](FILESYSTEM.md): copy-on-write metadata/data, CRC32C, 64-bit
  sparse files, directories, rename, truncate, collection and one saved snapshot.
  `/ram` is temporary; a GPT MNFS partition installed by our GUI (or legacy whole MNFS disk) is mounted at `/disk`,
  opened read-only for validation. Authenticated home-directory writes are enabled
  after login; root can explicitly lock the volume. Boot never formats a disk.
- Local account enrollment/login, separate ordinary/root passwords, user home
  permissions, password changes, root account creation and session locking.
- Original multi-window desktop, searchable launcher, files, text editor, settings,
  graphical UEFI installer, English/Chinese console help, PS/2 keyboard/mouse,
  optional COM1 serial, PCI enumeration and basic ACPI S5 power-off.
- QEMU/Bochs DISPI 2D mode switching, three wallpapers and MNFS-backed display
  preferences. Other firmware framebuffers retain their boot-time display mode.

The graphical installer and account form work without a serial console on
the tested QEMU machines. Use PS/2 on AMD64 and a modern VirtIO MMIO keyboard
on [ARM64](arch/arm64/README.md). Press `B` on the disk selection page to try
the system without installing. The running system can still mount existing
MNFS volumes. Use a blank test disk if you want a temporary session.

Memory validation covers allocator boundaries at 64 TiB and an actual QEMU boot
with **33 TiB of sparse guest RAM**, including reads/writes above 32 TiB. This is
addressability testing, not a stress test of 33 TiB of physical RAM. SMP tests
boot 4, 8 and 32 CPUs plus two CPUs with sparse APIC IDs 0 and 256. Dynamic data
structures do not mean literally unlimited CPUs: firmware, APIC IDs, RAM and
tested scale still impose limits.

The [native xHCI/UVC driver](USB.md) adds USB 2 high-speed YUY2 camera preview
on direct root ports, with explicit start/stop and automatic stop at lock.
Its original C implementation uses native MMIO/DMA, not Linux drivers. USB hubs,
USB HID, hot-add, compressed video and physical-camera validation remain open.

CPU hotplug, task migration, NUMA placement, native network/Wi-Fi/audio,
AHCI/NVMe, GPU acceleration, unbounded executable mapping and a POSIX/Linux
ABI are not implemented. `exec PATH` can now run a static native ELF from MNFS,
with multiple applications on the boot CPU alongside the fixed test workers.
This is not Linux binary compatibility.
Native authentication covers the local graphical/serial console and its file and
settings operations; it is separate from Linux PAM/sudo and is not POSIX UID/ACL
support for arbitrary native programs. Application ownership is captured at
launch; the native file ABI enforces that owner's current session and home
permissions. Account administration is not exposed as an application syscall.
Speculation mitigations and a full
security audit remain outstanding. No performance advantage over RHEL/Linux or
security certification is claimed. Native 0.11 runs Debian riscv64 Firefox and
the bundled tools in its optional software guest. Official AMD64/ARM64 VS Code
packages, a broader CTF tool set and Linux hardware drivers require the separate
Linux Edition; a guest driver does not add a native host device driver.
The [original-system scope and implementation route](SYSTEM.md) records the
native target, external components and remaining work.

## Help and kernel commands

`help` **defaults to English**. `-cn` selects Chinese explicitly in both the
native console and the Linux terminal:

```text
help
help -cn
kernel help
kernel help -cn
help display
help -cn kernel display
help all
help -cn all
```

Native command syntax is `kernel <instruction> [object]`:

```text
kernel info
kernel cpu
kernel memory
kernel gpu
kernel devices
kernel test
kernel display 1600x900
kernel wallpaper 1
kernel save-settings
kernel exec /ram/bin/hello
kernel ps
kernel kill 2
kernel security
kernel fonts
kernel unicode
kernel disk status
tools native
tools linux
```

Display modes: 1024×768, 1280×720, 1600×900, 1920×1080 and 2560×1440, subject to
the supported DISPI adapter and available VRAM.
The settings selector skips modes that exceed VRAM; QEMU VirtIO VGA's 8 MiB
legacy framebuffer does not fit 2560×1440 at 32 bpp. Wallpaper IDs: 0 contours,
1 grid, 2 plain. `kernel save-settings` writes the signed-in user's
`/disk/home/NAME/display.cfg` (root uses `/disk/root/display.cfg`). Ordinary users
can change and save their own preferences. A root-imposed `disk lock` blocks
disk writes until root unlocks it. Preferences load after authentication.

## Accounts and ordinary-user operations

First boot asks for an ordinary username/password and a separate root password,
then opens the ordinary session. There is no default password. Passwords use
PBKDF2-HMAC-SHA256 with 600,000 iterations and a fresh 128-bit random salt.
x86 uses RDRAND, UEFI firmware entropy or the original VirtIO PCI entropy driver
(modern/transitional); ARM64 uses VirtIO MMIO, UEFI firmware entropy or RNDR.
The UEFI loaders try the firmware RNG protocol, then TPM 2.0 / TPM 1.2 GetRandom.
A fresh 256-bit seed initializes a rekeying ChaCha20 generator; the temporary
seed is erased. This replaces the old finite ARM firmware random-byte pool.
Only GetRandom is sent to a TPM; ownership, PCRs and stored keys are not changed.
Creation fails closed if none is available. On physical machines without CPU RNG,
boot in UEFI mode and check whether firmware exposes an enabled TPM/RNG service.
Legacy BIOS/CSM boot does not use this UEFI fallback. For QEMU, attach
`-device virtio-rng-pci` on x86; on ARM FDT guests use `-device virtio-rng-device`
with modern MMIO enabled.
`tests/firmware_vm.cpp` boots the release EFI image under OVMF with CPU RNG disabled
and no VirtIO RNG, verifies enrollment through TPM 2.0, then verifies refusal
without a TPM. TPM 1.2 has protocol tests, but has not been verified on real hardware.
No timestamp or fixed seed is accepted for creating credentials. If entropy
is unavailable the kernel reports the non-random early stack marker in
`kernel security`. Creating a new password remains blocked. Password input is
masked and kept out of command history and serial output. The full phrase
contributes to the hash, including bytes after the editable suffix. Failed
authentication imposes a delay. Root sessions expire after five minutes.

With no supported framebuffer the kernel can present the same authenticated
session on a trusted serial port. Treat serial access as physical console
access, even with a display attached. The terminal suppresses local command
echo and synchronous file output on the UART. System and application
diagnostics may still be visible there. See [limitations](SECURITY.md).

| Command or operation | Permission |
| --- | --- |
| Queries, display/wallpaper, reboot/shutdown of this local session | Signed-in user |
| Read/write/create/rename/delete files under `/home/NAME/` | That user or root |
| `passwd` | Own account, after current-password verification |
| `su` / `exit` | Authenticate root / return to previous ordinary session |
| `logout` or `lock` | Lock the session; subsequent input requires login |
| `exec PATH`, `ps`, `kill PID` | Signed-in user; executable must be readable under the console path policy |
| `useradd NAME`, `passwd NAME`, volume lock/unlock, snapshot and collection | Root |

Up to 16 native accounts are currently stored. `/root` is private; `/system`
credential data is inaccessible through console file commands, including aliases
and rename destinations. Dot/empty path components are rejected before access
checks. Native applications have a checked file system-call interface tied to
their launch owner and current authenticated session; they cannot administer
accounts through that interface.

The credential record resides in the MNFS disk's `/system/accounts.bin`; without
a disk, accounts are temporary and enrollment repeats next boot. A damaged store
locks access instead of enabling new enrollment. Restoring a disk snapshot also
restores its account record and locks the session for reauthentication. This
protects console access, not against someone editing an unencrypted disk or
replacing the unsigned kernel offline. MNFS has no at-rest encryption yet.

File commands: `fs`, `ls [PATH]`, `stat PATH`, `cat PATH [OFFSET]`, `write PATH
TEXT`, `writeat PATH OFFSET TEXT`, `mkdir PATH`, `rm PATH`, `mv FROM TO`,
`truncate PATH SIZE`, `gc [/ram|/disk]`, `disk unlock|lock`, and `snapshot
save|restore|drop [/ram|/disk]`. They also accept the `kernel ` prefix. Unprefixed
paths select `/ram`; include `/disk/` to access the persistent volume. `cat`
displays at most 512 bytes per call. The console accepts at most 255 ASCII bytes
per command; the filesystem API supports 255-byte names and 1024-byte paths.

Every implemented command has a detailed English/Chinese entry, including
syntax, permissions, examples and failure cases. `Tab` completes commands,
kernel instructions and selected objects; Up/Down scroll up to 512 output lines.
The reference text is generated from the same registry:
[English](COMMANDS.en.txt) / [中文](COMMANDS.zh.txt).
`kernel disk status` is read-only for ordinary users; lock/unlock require root.
Malformed volume arguments are rejected before any operation. Power commands
open a confirmation dialog. `tools` reports the actual executable environment.
Run `linux status` to check the installed kernel. Full and Lite describe the
native feature set. The Linux guest is a separate build option (`GUEST=1`).
An image without the guest shows a notice in Settings, omits the launcher
entry and declines guest requests without asking for consent or allocating a
data disk. The kernel checks for all three embedded segments (Linux, device
tree and root filesystem). This presence check does not authenticate the ISO.
With the bundled guest image, `linux start` executes Linux shell programs in the
original software interpreter. `linux open applications` opens its graphical
application center; APT and the bundled Debian riscv64 Firefox run in that guest.
This does not add Linux syscalls to the host ABI. Official AMD64/ARM64 VS Code
packages require the separate Linux Edition.

Other console commands: `uname`, `mem`, `tasks`, `pci`, `test`, `uptime`, `clear`,
`reboot`, `shutdown`. F1–F7 select pages; `t` opens the console. F7 shows display
settings; R/W/S change resolution/wallpaper/save. Outside the console, `p` opens
the power menu; R/S/Escape reboot, shut down or cancel. Serial input uses the
same commands. Use PS/2 input, not a USB tablet.

## Persistent disk example

On the build host (or using the Linux environment's installed `mnfs` tool):

```sh
make -C native all host-tools
native/build/mnfs format native/build/data.img 64
qemu-system-x86_64 -m 512 -smp 4 -cpu max -vga std \
  -cdrom native/build/native-demo.iso -boot order=d \
  -drive file=native/build/data.img,format=raw,if=ide,index=0
```

`format` creates a **new regular file only** and refuses existing paths, symlinks
and device nodes. Native ATA supports legacy PIO ports and 512-byte sectors; use
QEMU's default i440fx/IDE machine for this example. The Linux launcher's q35/
VirtIO disk does not expose this native ATA path. Create an ordinary account
named `demo` at enrollment and sign in, then use the native console:

```text
write /disk/home/demo/note saved-on-disk
writeat /disk/home/demo/large 4294967294 crosses-4-GiB
kernel save-settings
su
snapshot save /disk
disk lock
exit
```

Use a disposable image while testing this early filesystem. Linux accesses MNFS
images through the `mnfs` utility; MNFS is not the Linux root filesystem and is
not APFS-compatible. FAT may still be used for the standard EFI boot partition.

## Build and verification

For the current original graphical installer, use the C/C++ test suite and
the native builder (separate from the historical Linux live-image builder):

```sh
docker build -t mnos-native-builder -f native/Builder.Dockerfile .
docker run --rm --user "$(id -u):$(id -g)" --network none \
  -v "$PWD/native:/native" -w /native \
  mnos-native-builder bash tests/desktop_ci.sh
```

Host tests run ASan/UBSan against font layout, allocation, large files, B-tree
splits, snapshots, ENOSPC rollback, damaged data/metadata, torn writes and reordered
write caches. VM tests install to a fresh disk, boot without the ISO, exercise
the editor and account boundaries, and verify saved files/settings after reboot.
For a removable-media regression, run `MNOS_TEST_USB_INSTALL=1 bash tests/desktop_ci.sh`
in the same build environment. Only a temporary USB mass-storage image receives
a boot index. The signed-media tests exercise both optical and USB installation.
Use `make installer-storage-test` to check discovery, media changes, all installer
glyphs and the minimum 800×600 layout on a build host.
The same gate runs process isolation, native file ABI and ARM console regressions.
See [desktop validation and limits](DESKTOP.md). Historical Python diagnostics
remain for old BIOS/Linux releases. The optional UEFI test uses the distribution
utility `virt-fw-vars` to create disposable firmware variables on the test host.

The standalone demo remains interactive after checks. Full dual-boot ISOs use
`./live/build.sh qemu` or `./live/build.sh hardware`. The unsigned native
entry requires Secure Boot off. The offline signing procedure above applies
only to standalone native media. The source and font are included in `/usr/src/mnos-native` on both
full ISOs. Normal builds use the checked-in font atlas. After editing UI text:

```sh
cd native
cc -std=c11 -O2 tools/font.c $(pkg-config --cflags --libs freetype2) -o build/font-gen
build/font-gen /path/NotoSansCJK-Regular.ttc /path/DejaVuSansMono.ttf /path/DejaVuSans.ttf src/ui.c > assets/font.c
build/font-gen /path/NotoSansCJK-Regular.ttc /path/DejaVuSansMono.ttf /path/DejaVuSans.ttf installer/main.c installer > assets/installer-font.c
cc -std=c11 -O2 tools/icons.c -lm -o build/icon-gen
build/icon-gen > assets/icons.c
```

The C generators run only on the build host. The kernel uses the checked-in
coverage atlases, fixed-point font metrics and its own drawing/layout routines;
FreeType and Python are not runtime dependencies. Noto UI faces use proportional
advances, the terminal uses DejaVu Sans Mono, and each original application icon
is rasterized separately at 20, 24, 40 and 48 pixels with 8x coverage sampling.
The full atlas covers 49,776 Unicode scalar values from Noto CJK and DejaVu:
all printable ASCII, CJK, Kana, Hangul, extended Latin, Greek, Cyrillic and
many symbols. UTF-8 decoding accepts valid 1–4 byte sequences and substitutes
U+FFFD for invalid sequences/unavailable glyphs. A bounded 4-bit RLE decoder
reduces bitmaps to about 8 MiB; monospace CJK shares bitmap storage. Exact UI
sizes retain baked metrics; other Unicode text falls back to scaled 18px glyphs.
This is not complete Unicode coverage: no IME, bidirectional layout, complex
shaping, grapheme-aware cursor movement or color emoji. Keyboard text entry is
currently ASCII. `kernel unicode` displays a real multilingual rendering sample.

## System-call ABI

`int 0x80`: RAX operation, RDI/RSI arguments, RAX result; other registers are
preserved. Calls: 0 bounded console write (length ≤256), 1 yield, 2 local CPU
ticks, 3 exit, 4 boot-probe report (test task only), 5 sleep (1–1000 ticks).
Bad addresses return -14; invalid arguments -22; unknown calls -38. Dynamic
applications also use calls 6/7 for PID/UID and 8 for the native file API below.

## Native executable milestone (2026-10-16)

`src/exec.c` implements the ELF parser without Linux code or a Linux guest
kernel. `build/user.elf` and `build/arm64/user.elf` are standalone linked user
executables; their code enters the existing isolated address spaces through the
loader. x86 fault probes remain raw fixtures; its two scheduled workers use ELF.
ARM workers and fault probes all use the ELF path. Native runtime and new tests
are C, assembly and shell; no Python implementation was added.

Verification: `make host-tests` includes ASan/UBSan tests of both architectures,
truncated headers, integer overflow, BSS, rejected-input destination preservation,
permissions, entry points and 40,000 deterministic malformed-input mutations.
After building and packing both test images, `bash tests/exec_boot.sh` checks a
four-CPU x86 TCG boot and six ARM TCG boots (A53/GIC2, A72/four CPUs, max/eight
CPUs/GIC3/EL2, 8 GiB RAM, UEFI/FDT and UEFI/ACPI). These assert actual user-mode
isolation and preemption, not only successful parsing. This does not test real
hardware or Apple Virtualization.framework.

The next dependencies for a broader native application environment are file
descriptors, directory enumeration, larger mappings, drivers and a general application
ABI/toolchain. The Linux installer
release remains separate; this source milestone does not switch its default
kernel or make Firefox/VS Code native applications.

## Run native programs from MNFS

Sign in to the native console, then run:

```text
exec /ram/bin/hello
exec /ram/bin/spin
exec /ram/bin/spin
ps
kill 2
```

`hello` checks initialized data and zero-filled BSS, writes to the graphical
console/serial output, sleeps for two ticks, then exits with status 7. `spin`
does not yield; the timer still schedules other tasks and accepts console input.
Use the actual PID shown by `ps` for `kill`. `kernel exec`, `kernel ps` and
`kernel kill` are equivalent forms. Neither command requires a root session.

The built-in examples are provisioned into `/ram/bin` at boot and read back
through the same MNFS path as disk applications. To add a separately compiled
program to a **detached** MNFS image on the host:

```sh
make -C native user-programs host-tools
# For ARM: make -C native -f arch/arm64/Makefile user-programs
native/build/mnfs disk.img mkdir /bin
native/build/mnfs disk.img import /bin/hello native/build/user/hello.elf
# Use native/build/arm64/user/hello.elf for an ARM guest.
```

`import` accepts a regular host file and creates a new MNFS path; it refuses to
replace an existing destination. Never modify an image while a VM has it open.
After booting the native kernel with that disk attached, `exec /disk/bin/hello`
runs the disk file. Permissions are checked before reading: `/system`, another
user's home and `/root` remain inaccessible to ordinary users. MNFS does not yet
store an executable bit, so readable native ELF files are executable.

`ps` lists the calling account's applications; root can see all applications.
It includes PID, owner UID, user-mode timer ticks, dispatches and syscall counts.
`kill PID` requires ownership or root. PIDs increase monotonically without reuse
during a boot, so an old PID cannot target a newly allocated process descriptor.

Exit, user faults, `kill`, logout and switching accounts retire applications.
The scheduler changes address spaces before freeing the private page tables and
all image and stack pages; kernel mappings remain shared and owned by the kernel.
Payload and descriptor pages are wiped before release. Malformed ELF and allocation
failure release partially allocated pages while other applications keep running. Unknown app
system calls return -38; an application fault terminates that application instead
of panicking the kernel. Existing boot probes keep their strict panic-on-failure
behavior. An application does not gain kernel privilege when launched by root.

Each application uses its mapped image pages plus six 4 KiB pages: descriptor,
stack and four private page tables. Legacy one-code/one-data-page programs still
use eight pages. Admission reserves 64 free physical pages for kernel work.
The process count is bounded by available memory and the signed 64-bit PID space;
there is no fixed application-slot limit. This reserve is not an OOM recovery
guarantee for arbitrary future kernel allocations.

Ready-queue selection/removal is O(1). Sleep insertion is O(number of sleepers);
timer wakeup visits only expired deadlines. `ps` and PID lookup remain linear.
The console's identity check scans processes only when the logged-in UID changes,
rather than rescanning the registry at each timer interrupt.
Returning to the same address space avoids an unnecessary page-table reload/TLB
flush. These changes reduce avoidable work; they are not a throughput comparison
against Linux. All application queues are currently owned by the boot CPU and
mutated with local IRQs masked; other CPUs continue their independent boot workers.

Current limits: applications are **pinned to the boot CPU**, no command-line
arguments, at most 64 KiB of ELF file input and 127 image pages with separate
RX/read-only/RW permissions, plus one guarded stack page. No dynamic linker,
file descriptors, fork, exec
replacement, wait API, signals or Linux/POSIX binary compatibility. These are
native development facilities, not a replacement for the Linux desktop yet.
The multi-page loader and [freestanding C/C++ examples](user/README.md) are newer
than the published 0.11 ISO; its single-page application limit remains unchanged.
Only general-purpose registers are currently saved. FP/SIMD access explicitly
traps on both architectures (x86 CR0.EM/TS; ARM CPACR_EL1), instead of inheriting
firmware settings or exposing unsaved extended state. Compile applications with
`-mgeneral-regs-only`; FP/SIMD context support remains future work.
ARM64 saves/restores each process's TPIDR_EL0 and initializes it to zero. x86
has no FS/GS TLS API yet; FS starts at zero, user GS starts at zero, and
FSGSBASE instructions are disabled. Firmware register defaults are not the ABI.

Application ABI (`user/api.h`): x86 uses `int 0x80`, RAX call/result and RDI/RSI
arguments; ARM uses `svc #0`, X8 call, X0 result/first argument and X1 second
argument. Calls: 0 console write (up to 256 bytes within one mapped page), 1 yield,
2 tick count, 3 exit (low eight bits of status), 5 sleep (1–1000 ticks),
6 process ID, 7 owner UID, 8 native file request. Errors:
-14 bad user address, -22 invalid length/delay, -38 unsupported call. Output
controls are sanitized; the buffer is read through a validated physical alias.

### Native user file API

This addition first ships in **v0.3-native-preview.2**; the earlier fixed
Preview 1 release does not contain call 8. The public C ABI is `include/file_api.h`,
with a wrapper in `user/api.h`. It is independent of Linux/POSIX file descriptors.

Call 8 accepts a pointer to a 40-byte `native_file_request` and its exact size.
The five fixed-width fields are operation, absolute path pointer, buffer pointer,
length and offset. Unused fields must be zero. Paths are NUL-terminated, at most
1024 bytes excluding NUL. A request or data buffer must fit within one mapped
user page; code pages are allowed as input but never as syscall output. A read
or write transfers at most 4096 bytes. Larger files use repeated 64-bit-offset
operations; the file-size bound is MNFS's signed 64-bit limit.

| Operation | Buffer / length | Offset | Result |
| --- | --- | --- | --- |
| `NATIVE_FILE_READ` | Writable buffer / requested bytes | Byte offset | Bytes read; 0 at EOF |
| `NATIVE_FILE_WRITE` | Readable buffer / bytes | Byte offset | Bytes committed; file must already exist |
| `NATIVE_FILE_CREATE`, `NATIVE_FILE_MKDIR`, `NATIVE_FILE_REMOVE` | Zero / zero | Zero | 0 on success |
| `NATIVE_FILE_TRUNCATE` | Zero / zero | New size | 0 on success |
| `NATIVE_FILE_STAT` | Writable `native_file_stat` / 24 | Zero | 0; fills size, inode, directory flag |
| `NATIVE_FILE_HOME` | Writable path buffer / capacity; path field zero | 0 RAM, 1 disk | Path length excluding NUL; missing disk returns -2 |

Each call checks the process's captured UID against the signed-in account. The
same canonical-path policy as the console applies: ordinary users mutate only
children of their own home; other homes, `/root` and protected `/system` data
are denied. Root still cannot read raw credential records through this ABI.
No filesystem operation formats media, changes ownership or bypasses a volume
lock. Requests and input bytes are copied before mutation; read output is copied
only after successful checksum-checked I/O. Operations currently run synchronously
on the boot CPU with interrupts masked; async/blocking-driver scheduling remains
future work. The ARM PE build uses pre-mapped 64 KiB kernel stacks without a
Windows CRT stack-growth helper.

Errors are negative: -2 absent, -5 I/O/corruption, -12 memory, -13 permission,
-14 user address, -17 exists, -20 not-directory, -21 is-directory, -22 invalid,
-28 space, -30 read-only, -36 path too long, -39 nonempty directory.

The `filetest` native C application uses the calling user's home, writes and
reads binary data across a block boundary above 32 TiB, verifies stat/EOF and
permission failures, and checks persisted bytes on the next boot. Host tests
exercise the production account policy, MNFS and user-copy code under ASan/UBSan;
the lifecycle QEMU test runs the same ELF on both architectures and boots twice.

Reproducible native-only QA (C/C++/assembly/shell, no Python test driver):

```sh
docker build -t mnos-native-builder -f native/Builder.Dockerfile .
docker run --rm --network none -v "$PWD/native:/native" -w /native \
  mnos-native-builder bash tests/process_ci.sh
```

The lifecycle VM test imports external ELF files into a new disposable MNFS disk
and enrolls an ordinary account. It runs 16 non-yielding applications plus four
sleeping applications with different private data and identities. While they
remain alive, it exercises normal exit, read-only code faults, invalid pointers,
unknown syscalls and FP/SIMD traps. Every spinning PID must gain CPU ticks;
private-data processes must remain alive after repeated sleep/wake cycles.
ARM64's private TPIDR_EL0 must survive those switches; attempts to write its
read-only thread pointer, or to use x86 WRFSBASE outside the ABI, must fault.
The test checks eight pages per live process, out-of-order termination, stale
PIDs, logout revocation and exact free-page restoration, then boots the same
disk again to execute its persisted ELF. Malformed/wrong-machine/W+X ELF and
protected-path rejection remain covered.

`tests/process.c` links the production C process manager and ELF loader under
ASan/UBSan with simulated CPU/page-table hooks. It exercises 512 concurrent
descriptors, all eight allocation-failure points, sorted and tied sleep deadlines,
owner/root permissions, current-root reclamation, pressure with a 64-page kernel
reserve, and 1,000 create/retire cycles. The host queue microbenchmark reports
selection cost only; it excludes interrupts, hardware page-table changes and
TLB effects, and is not an end-to-end OS performance score.

Local validation on **2026-10-19** used Debian 13 and QEMU 10.0.13 with TCG:

| Check | Result |
| --- | --- |
| Production process manager with ASan/UBSan | PASS: 512 concurrent descriptors, eight allocation failures, 1,000 reclamation cycles |
| x86_64 BIOS/IDE, two CPUs | PASS: 20 concurrent programs, fault/register isolation, complete reclamation, persisted login and second boot |
| ARM64 UEFI/FDT/VirtIO, two CPUs | PASS: same lifecycle, private TPIDR_EL0, persisted login and second boot |
| x86 four-CPU boot plus six ARM CPU/GIC/direct/UEFI configurations | PASS: preemption and boot isolation checks |
| ELF, physical allocator, MNFS and authentication host regressions | PASS under ASan/UBSan |

These are native-kernel tests, not a desktop migration or a new production
security/performance certification. The linked preview.2 installer remains the
previous release. The `Native process lifecycle` CI workflow reproduces this
suite and retains serial logs and native diagnostic ISOs.
