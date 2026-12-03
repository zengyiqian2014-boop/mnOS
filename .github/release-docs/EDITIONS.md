# Using this mnOS Native release

[中文](EDITIONS.zh.md)

The AMD64 and ARM64 ISOs in this release install the original C/assembly mnOS
kernel and its native graphical desktop. Choose the ISO for the machine's CPU.
The bundled Linux environment runs inside mnOS and is off until you enable it.
The separate Linux Edition boots Debian Linux and is a different download.

These are full offline images: the installer, native system, Linux kernel,
Debian riscv64 filesystem and bundled applications are already present. Adding
packages through APT requires network access. CI installs to a blank 16 GiB
disk with 4 GiB RAM, removes the ISO and boots the installed system again.

## Start applications and tools

In the native terminal, run `linux open applications` and confirm. This opens
the searchable application center. `linux open desktop` opens an Xterm;
`linux start` opens the line-oriented Linux console. F5 returns to the host.
Software interpretation is slow, especially during first startup; see
[PERFORMANCE.md](PERFORMANCE.md) for this release's measured CI wall times.

You can also run `linux open org.xfce.mousepad.desktop` from the native terminal.
Use `mnos-gui list` inside Linux to find other installed desktop IDs. This starts
an installed application; it does not install a package or convert its CPU ABI.

To install, use `linux convert PACKAGE` or `linux convert /root/app.deb`.
`linux inspect /root/app.deb` checks a DEB without installing it. Paths belong
to the Linux guest; first download the file inside Linux. The application
center's Install dialog also accepts package names and guest-local DEBs.
The C++ `mnos-convert` bridge checks architecture, installs with APT dependency
resolution and lists the installed desktop IDs. Local files keep a trust
confirmation and APT keeps its transaction confirmation. This is package import
into the guest, not machine-code or syscall translation to the original ABI.

In the Linux terminal:

```sh
mnos-gui list
mnos-gui show network
mnos-tools list
mnos-tools packages
mnos-tools check
mnos-tools help nmap
mnos-gui open firefox-esr.desktop
apt update
apt install PACKAGE
mnos-convert inspect ./app.deb
mnos-convert install ./app.deb
mnos-convert apps PACKAGE
apt list --installed
```

Tool icons open the real tool's help in Xterm. Full-screen programs such as
nano belong in Xterm. `help` is English; `help -cn` is Chinese.
`TOOLKIT-CHECK.tsv` and `DEBIAN-PACKAGES.tsv` record the exact bundled inventory.
`GUEST_BUILD.md` describes the build and tests. Necessary upstream dependencies,
including GDB's Python libraries, remain installed; mnOS additions use C/C++.

## Memory and saved data

Before starting the guest, `linux memory 768` requests 768 MiB; `linux memory
auto` uses up to 1 GiB, bounded by available host RAM. `linux status` shows its
state. Each user has a private sparse 8 GiB guest data file. Run `poweroff` in
Linux before `linux stop`; forced stop can lose unsaved guest changes.
`linux pause` and `linux resume` retain memory. Closing a window leaves jobs
running. Logging out stops the guest and clears its RAM, retaining its disk.

## Compatibility

Native `exec PATH` accepts static mnOS ELF64 files up to 64 KiB, with at most
127 image pages and one guarded stack page. The RX/read-only/RW segments have
separate permissions; this original ABI does not supply a dynamic linker or
Linux system calls. `ps` and `kill PID` manage the caller's native programs.

The guest is a single RV64GC software CPU with X11, not hardware virtualization
or a 3D accelerator. APT supports riscv64/all packages. Official AMD64/ARM64
VS Code DEBs cannot run in this guest; use the separate Linux Edition for them.
The interpreter runs as a bounded native kernel component, not a separate
native user process or a certified security boundary. This preview is not a
high-performance production server release. ARM64 QEMU virt/UEFI validation
does not establish support for Apple Virtualization.framework or every ARM board.

Password and optional authenticator setup are described in `AUTHENTICATION.md`.
Native camera preview does not provide face authentication. A secure random
source is required for account creation: CPU RNG, VirtIO RNG, or supported UEFI
RNG/TPM services. Actual physical hardware support depends on the device.

Use `support` or email report.mnos@proton.me / wrmfwv@163.com for bugs and
hardware compatibility reports. Include the ISO filename and relevant logs.
