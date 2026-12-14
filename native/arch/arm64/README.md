# Original ARM64 kernel

This is a port of mnOS's freestanding C/assembly kernel. It runs at EL1 after
UEFI `ExitBootServices`, or boots directly from an AArch64 `Image`. Linux does
not run underneath it. The allocator, MNFS, accounts, password hashing, file
commands, fonts and GUI are shared with x86_64. The ARM exception, page-table,
GIC, PSCI, PL011, VirtIO and firmware code is original C/assembly.

## Authentication clock

The kernel reads an enabled PL031 RTC when provided by the device tree.
On systems where firmware owns the RTC, the UEFI loader pairs a UTC sample
with the Arm generic physical counter. Elapsed whole seconds come from
counter deltas at the sampled frequency. This keeps time through delayed or
coalesced scheduler interrupts, including the time spent leaving firmware.
A missing UTC source, a reset counter or a changed frequency makes this
fallback unavailable. An enrolled account can still use a one-use recovery
code with its password. The TOTP window and persisted replay checks apply
unchanged. Set the firmware clock to UTC if it provides no timezone. After
a VM pause, verify the guest clock if the hypervisor also paused the counter.

## Build and boot

Build and QA tools stay on the host. The default native images do not include
Linux. A Full desktop installer can also carry the optional [RV64 Linux
guest](../../guest/README.md), which runs inside mnOS after user confirmation.
The [Linux edition](../../../live/README.md) boots its own Linux kernel.

From the repository root on an x86_64 or ARM64 Docker host:

```sh
docker build -t mnos-arm-builder -f native/arch/arm64/Builder.Dockerfile .
mkdir -p native/build
docker run --rm --network none -v "$PWD/native:/native" -w /native mnos-arm-builder \
    sh -c 'make -f arch/arm64/Makefile -j4 all build/arm64/BOOTAA64-TEST.EFI &&
           make host-tools &&
           sh arch/arm64/pack.sh demo && sh arch/arm64/pack.sh test &&
           bash tests/arm64_boot.sh &&
           g++ -std=c++17 -O2 -Wall -Wextra -Werror tests/arm64_console.cpp -o build/arm64/console-test &&
           build/arm64/console-test /native/build/arm64'
```

The new ARM tests are **Shell and C++**. `BOOTAA64-TEST.EFI` uses an explicit test
entry point; it runs the same kernel and powers off after all cores pass. The
normal ISO remains interactive. It has no default account/password and never
formats an attached disk. Without an existing MNFS disk, files/accounts are
lost at power-off.

Interactive graphical boot, using QEMU and AAVMF/QEMU_EFI (firmware path varies
between distributions):

```sh
qemu-system-aarch64 -machine virt,gic-version=3,acpi=off -cpu max -smp 4 -m 1G -nic none \
  -bios /usr/share/qemu-efi-aarch64/QEMU_EFI.fd \
  -cdrom native/build/arm64/native-arm64-demo.iso \
  -global virtio-mmio.force-legacy=false \
  -device ramfb -device virtio-keyboard-device -device virtio-rng-device \
  -serial mon:stdio
```

Add an existing MNFS disk with `-drive if=none,id=data,format=raw,file=mnfs.img`
and `-device virtio-blk-device,drive=data`. The disk is mounted read-only for
validation; authenticated users can write their own homes. Write support
requires a VirtIO device with the FLUSH feature. F1–F7 switch GUI pages. Serial
input also works; after signing in, `t` opens the kernel terminal. `help` is
English, `help -cn` is Chinese. GOP keeps the firmware's boot resolution;
wallpaper changes work, but runtime ARM display-mode switching is not implemented.

For a serial-only direct boot replace `-bios` and `-cdrom` with
`-kernel native/build/arm64/Image`. This path accepts a standard FDT and can enter
at EL1 or EL2. Only CPUs enabled in the firmware description are started, via
PSCI. CPU contexts are allocated dynamically rather than indexed by MPIDR.

## Compatibility and test evidence

| Path | Tested configuration |
| --- | --- |
| Direct FDT | Cortex-A53, GICv2, 1 CPU, 256 MiB |
| Direct FDT | Cortex-A72, GICv2, 4 CPUs, 512 MiB |
| Direct FDT, EL2 handoff | QEMU `max`, GICv3, 8 CPUs, 1 GiB |
| Direct FDT, high memory | QEMU `max`, 2 CPUs, 8 GiB; actual read/write above 4 GiB |
| UEFI + FDT | 4 CPUs, GICv3, GOP framebuffer |
| UEFI + ACPI | 4 CPUs, XSDT/MADT/GTDT/SPCR/FADT discovery, GOP framebuffer |
| UEFI interactive | 2 CPUs; VirtIO MMIO keyboard/RNG/block, user/root login, English/Chinese help, protected credentials and homes, files crossing 4 GiB, abrupt power-off and remount |

Each core executes real EL0 probes: kernel-read denial, NX data, stack guard,
bad syscall pointer rejection, read-only code, privileged instruction denial,
and timer preemption of two independent user address spaces. The eighth check
covers page allocation and kernel setup. Every result must appear once per CPU;
exceptions at an unexpected address/class fail the boot.

Physical address handling is capped at the smaller of CPU PARange and 64 TiB.
The existing x86 33-TiB sparse-RAM test is **not** an ARM64 physical-RAM stress
test. Dynamic CPU allocation does not promise unlimited processors. Board RAM
maps, GIC redistributor ranges, PSCI, CPU features and available RAM still apply.

Hardware support requires a 4-KiB-capable AArch64 CPU, PSCI and GICv2/v3.
Output requires a usable UEFI GOP framebuffer or a PL011/SBSA-compatible UART.
Direct boot without UEFI requires serial. Firmware must expose FDT or the supported ACPI tables. ACPI
currently supports one GIC redistributor discovery range; FDT input is bounded
and malformed/oversized tables fail closed. These requirements cover useful
virtual and server-style platforms; **no physical board has been verified**.
Raspberry Pi, Rockchip and Apple Silicon are not claimed to work from this ISO
without their respective boot firmware and missing platform drivers.

The installer reads UEFI console input first. On QEMU `virt` with AAVMF it
can also drive an unclaimed modern VirtIO MMIO keyboard if the firmware has
the transport but no keyboard driver. This fallback expects the private EDK II
VirtioDevice layout tested with edk2-stable202502. It does not touch PCI
keyboards or replace a bound firmware driver. If the firmware differs, use a
firmware-supported USB keyboard during installation. Keep the modern MMIO
keyboard in the VM for the native desktop. The installed kernel uses its own
driver and does not call the firmware transport.

The desktop requests up to 64 event buffers per VirtIO input device. It
selects a supported power of two down to eight without enlarging the block
or entropy queues. It copies a bounded group in order and returns the slots
before dispatching events to the UI. A malformed completion stops that input
device. Like any finite ring, a queue can still fill if the device produces
events faster than the kernel can poll. The desktop VM test checks a burst
of relative movements and a click on the applications menu.

Native VirtIO drivers currently use modern **MMIO**, not PCI transports. FDT
enumerates them. Generic PCI ECAM from FDT or ACPI MCFG also supports the new
[native xHCI/UVC camera driver](../../USB.md), using firmware-assigned BARs.
ACPI-only platforms can boot and use GOP/serial, but do not yet have an AML
interpreter or native PCI block/input drivers. Before handoff, the UEFI loader
can take a 256-bit seed from firmware RNG or TPM GetRandom. It initializes a
rekeying ChaCha20 generator and erases the seed. The kernel tries VirtIO MMIO,
the seeded generator and then CPU RNDR. It rejects short completions, constant
samples and repeated words. With no trusted source it refuses to create
passwords and reports reduced stack protection. See [security notes](../../SECURITY.md).

The shared original process manager runs multiple static native C executables
from MNFS at EL0, each with private RX code, RW/NX data/stack and translation
tables. Timer preemption, deadline wakeup, owner-checked termination and deferred
page reclamation also apply to ARM64. Applications are pinned to the boot CPU;
this does not yet provide application scheduling across CPUs. See the
[native process ABI and validation](../../README.md#run-native-programs-from-mnfs).

The unsigned build requires Secure Boot off. See the separate
[verified native boot procedure](../../installer/SECURE-BOOT.md). Native network,
Wi-Fi, general USB hub/HID support, accelerated GPU, POSIX/Linux ABI, CPU hotplug, task migration, NUMA
policy and arbitrary-size/POSIX executable loading remain unimplemented. The Linux desktop
provides those applications/drivers separately. These boot tests are not a
security certification or a performance comparison with RHEL.
