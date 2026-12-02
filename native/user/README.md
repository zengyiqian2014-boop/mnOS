# Native C and C++ applications

These programs run on the original mnOS kernel, using `api.h`. They do not run
inside the Linux guest and do not use Linux system calls. `hello.cpp` is a small
freestanding C++17 example with a class and a template; `example.c` covers the
native process and file interfaces. The kernel accepts a static ELF for the
host architecture, starting at `_start`.

In the repository's native builder, from `native/`:

```sh
make user-programs host-tools
make -f arch/arm64/Makefile user-programs
```

The C++ examples are `build/user/cpphello.elf` and
`build/arm64/user/cpphello.elf`. The process CI copies the matching executable
into an MNFS disk, boots the original kernel, runs it with `exec`, checks its
output and exit status, and verifies memory reclamation. `tests/process_ci.sh`
reproduces that test; its generated disks are test files, not an installer.

Compile native C++ with the provided freestanding target: no exceptions, RTTI,
thread-local storage, stack protector runtime, floating-point/SIMD instructions
or host C/C++ standard library. There is no dynamic loader, `libstdc++`, global
constructor runner, allocator ABI, `argv` or Linux compatibility in this native
interface. Plain C++ language features that do not need those runtimes can be
used. `native_exit` terminates the process; `_start` must not return.

Current static loader limits are 64 KiB per input file, at most 16 program
headers, and at most 127 mapped image pages plus one guarded 4 KiB stack page.
RX, read-only and RW/NX segments have distinct page permissions; BSS starts
zeroed. `large.c` and `large-*.ld` deliberately exercise multi-page code/data,
BSS, file persistence and permission faults. Those linkers contain regression
layout assertions; adapt the layout for your own program instead of treating
the fault examples as normal applications.

The native file request and every transfer buffer must each fit in one mapped
4 KiB page. File access uses the application's launch owner and the current
authenticated session. Ordinary applications can access their own home; they
cannot use guest root privileges or another account's session to bypass that
policy. Check negative error returns and split larger transfers at page
boundaries. `ps` reports native processes, and `kill PID` stops an owned process.

This expanded loader and C++ example are newer than the published 0.11 ISO.
Use a release that explicitly includes them, or build and validate current
source. APT-installed Linux C++ development remains a separate guest workflow.
