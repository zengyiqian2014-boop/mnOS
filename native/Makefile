.DEFAULT_GOAL := all
CC ?= gcc
LD ?= ld
FLAVOR ?= full
ifneq ($(filter $(FLAVOR),full lite),$(FLAVOR))
$(error FLAVOR must be full or lite)
endif
# A freestanding kernel has no glibc __*_chk runtime. Hosted tests retain the
# compiler's fortification and sanitizers; only native objects undefine it.
CFLAGS = -std=c11 -O2 -g -ffreestanding -U_FORTIFY_SOURCE -fno-builtin -fno-pie -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables -m64 -mno-red-zone -mgeneral-regs-only -Wall -Wextra -Werror -Wno-misleading-indentation -Iinclude
# The installer embeds kernel and user ELFs. Keep their debug data independent
# of the checkout path, including directory names on the signing workstation.
CFLAGS += -ffile-prefix-map="$(CURDIR)"=.
CFLAGS += -DMNOS_LITE=$(if $(filter lite,$(FLAVOR)),1,0)
# Freestanding user ELFs have a different ABI. The kernel supplies its own
# global guard because there is no host C library or TLS to initialize one.
KERNEL_CFLAGS = $(filter-out -fno-stack-protector,$(CFLAGS)) -fstack-protector-strong -mstack-protector-guard=global
KERNEL_CFLAGS += -ffunction-sections -fdata-sections
.PHONY: FORCE_FLAVOR
FORCE_FLAVOR:
build/flavor-config: FORCE_FLAVOR
	@mkdir -p build
	@printf '%s\n' '$(FLAVOR)' > $@.tmp
	@cmp -s $@.tmp $@ || cp $@.tmp $@
SOURCES = src/core.c src/string.c src/phys.c src/memory.c src/smp.c src/interrupts.c src/devices.c src/rng.c src/block.c src/mnfs.c src/files.c src/password.c src/auth.c src/ui.c src/exec.c assets/font.c
SOURCES += src/process.c src/usercopy.c src/file_api.c src/disk_layout.c src/text.c src/commands.c assets/icons.c src/guest.c src/guest_float.c src/guest_devices.c src/net.c src/guest_memory.c src/guest_dtb.c src/linux_guest.c
SOURCES += src/factor.c src/clock.c src/rtc.c src/csprng.c src/stack_guard.c vendor/monocypher/monocypher.c
SOURCES += vendor/qrcodegen/qrcodegen.c
SOURCES += src/uvc.c src/usb_platform.c src/usb_xhci.c src/history.c
GUEST ?= 0
ifneq ($(GUEST),0)
ifneq ($(GUEST),1)
$(error GUEST must be 0 or 1)
endif
endif
.PHONY: FORCE_GUEST
FORCE_GUEST:
build/guest-config: FORCE_GUEST
	@mkdir -p build
	@printf '%s\n' '$(GUEST)' > $@.tmp
	@cmp -s $@.tmp $@ || cp $@.tmp $@
OBJECTS = $(patsubst %.c,build/%.o,$(SOURCES)) build/boot.o build/ap.o build/interrupts.o build/user.o build/exec-image.o
OBJECTS += build/guest-image-$(GUEST).o
build/guest-image-$(GUEST).o: src/guest-image.S $(if $(filter 1,$(GUEST)),build/guest/Image build/guest/machine.dtb build/guest/rootfs.squashfs)
	mkdir -p build
	$(CC) -m64 -DMNOS_LINUX_GUEST=$(GUEST) -c $< -o $@

build/user.elf: user/x86.S user/x86.ld
	mkdir -p build
	$(CC) -m64 -c user/x86.S -o build/user-exec.o
	$(LD) -nostdlib -z max-page-size=0x1000 -T user/x86.ld -o $@ build/user-exec.o
build/exec-image.o: build/user.elf
build/exec-image.o: build/user/hello.elf build/user/spin.elf
build/user/%.elf: user/example.c user/api.h include/file_api.h user/app-x86.ld Makefile
	mkdir -p build/user
	$(CC) $(CFLAGS) -mcmodel=large -DPROGRAM_$* -c user/example.c -o build/user/$*.o
	$(LD) -nostdlib -z max-page-size=0x1000 -T user/app-x86.ld -o $@ build/user/$*.o
.PHONY: user-programs
user-programs: $(addprefix build/user/,$(addsuffix .elf,hello spin fault badptr isolate fpstate simdstate tlsstate filetest))
user-programs: $(addprefix build/user/,$(addsuffix .elf,large largefaultro largenx cpphello))
build/user/cpphello.elf: user/hello.cpp user/api.h include/file_api.h user/app-x86.ld
	mkdir -p build/user
	$(CXX) $(filter-out -std=c11,$(CFLAGS)) -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -mcmodel=large -c user/hello.cpp -o build/user/cpphello.o
	$(LD) -nostdlib -z max-page-size=0x1000 -T user/app-x86.ld -o $@ build/user/cpphello.o
$(addprefix build/user/,$(addsuffix .elf,large largefaultro largenx)): build/user/%.elf: user/large.c user/api.h include/file_api.h user/large-x86.ld
	mkdir -p build/user
	$(CC) $(filter-out -g,$(CFLAGS)) -mcmodel=large -DPROGRAM_$* -c user/large.c -o build/user/$*.o
	$(LD) -nostdlib -z max-page-size=0x1000 -T user/large-x86.ld -o $@ build/user/$*.o

.PHONY: all host-tools host-tests
all: build/mnos.elf

host-tools: build/mnfs
build/mnfs: tools/mnfs.c src/mnfs.c include/mnfs.h
	mkdir -p build
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation -Iinclude tools/mnfs.c src/mnfs.c -o $@

# Compile the same dependency once with both sanitizers for all five tests.
# Never reuse a freestanding object in a hosted test or vice versa.
build/host/monocypher.o: vendor/monocypher/monocypher.c vendor/monocypher/monocypher.h Makefile
	mkdir -p build/host
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -c $< -o $@

# Prefix kernel implementations in the hosted test so libc remains an
# independent reference and the sanitizers retain their own interceptors.
build/host/string.o: src/string.c include/kernel.h Makefile
	mkdir -p build/host
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -Wno-misleading-indentation -ffreestanding -fno-builtin -fsanitize=address,undefined -Iinclude \
	    $(foreach fn,abs labs strchr memset memcpy memmove memcmp strlen strncmp strcmp,-D$(fn)=native_$(fn)) -c $< -o $@

.PHONY: memory-tests
memory-tests: build/host/string.o
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined tests/memory_ops.c $< -o build/memory-ops-test
	./build/memory-ops-test

.PHONY: installer-storage-test
installer-storage-test:
	mkdir -p build
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Iinstaller tests/installer_storage.c installer/storage.c -o build/installer-storage-test
	./build/installer-storage-test
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined tests/installer_keyboard.c -o build/installer-keyboard-test
	./build/installer-keyboard-test
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/boot_option.c -o build/boot-option-test
	./build/boot-option-test
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined -ffunction-sections -fdata-sections -Wl,--gc-sections -Iinclude tests/installer_ui.c src/text.c assets/installer-font.c -o build/installer-ui-test
	./build/installer-ui-test

.PHONY: display-test
display-test:
	mkdir -p build
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined -ffunction-sections -fdata-sections -Wl,--gc-sections -Iinclude tests/display.c -o build/display-test
	./build/display-test

.PHONY: arm-input-test
arm-input-test:
	mkdir -p build
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined tests/arm_input.c -o build/arm-input-test
	./build/arm-input-test

GUEST_TEST_FLAGS := -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -DMNOS_HOST_PROCESS_TEST -Iinclude
GUEST_TEST_FILES := tests/linux_guest.c src/linux_guest.c src/guest_memory.c src/guest_dtb.c src/guest_devices.c
GUEST_TEST_OBJECTS := $(patsubst %.c,build/host/session/%.o,$(GUEST_TEST_FILES))

$(GUEST_TEST_OBJECTS): build/host/session/%.o: %.c $(wildcard include/*.h) Makefile
	mkdir -p $(@D)
	$(CC) $(GUEST_TEST_FLAGS) -c $< -o $@

.PHONY: guest-session-test
guest-session-test: $(GUEST_TEST_OBJECTS)
	$(CC) $(GUEST_TEST_FLAGS) $^ tests/linux_guest_image.S -o build/linux-guest-test
	./build/linux-guest-test
	$(CC) $(GUEST_TEST_FLAGS) $^ -DMNOS_LINUX_GUEST=0 src/guest-image.S -o build/linux-guest-absent
	./build/linux-guest-absent --absent
	$(CC) $(GUEST_TEST_FLAGS) $^ -DMNOS_TEST_MISSING_ROOT tests/linux_guest_image.S -o build/linux-guest-incomplete
	./build/linux-guest-incomplete --absent

.PHONY: browser-frame-test
browser-frame-test:
	mkdir -p build
	$(CXX) -std=c++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined tests/browser_frame.cpp -o build/browser-frame-test
	./build/browser-frame-test

host-tests: uvc-tests memory-tests installer-storage-test display-test arm-input-test guest-session-test browser-frame-test build/host/monocypher.o
	mkdir -p build
	sh vendor/verify.sh
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -ffreestanding -fno-stack-protector -Iinclude -D_WIN32 -c src/stack_guard.c -o build/host/cookie.o
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -Iinclude tests/stack_guard.c src/password.c build/host/cookie.o -o build/guard-test
	./build/guard-test seeded
	./build/guard-test unavailable
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/history.c src/history.c src/password.c -o build/history-test
	./build/history-test
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/passphrase.c src/password.c -lcrypto -o build/passphrase-test
	./build/passphrase-test
	bash tests/source_parts.sh
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/efi_reclaim.c -o build/efi-reclaim-test
	./build/efi-reclaim-test
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -DMNOS_HOST_BLOCK_TEST -Iinclude tests/block.c src/block.c -o build/block-test
	./build/block-test
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/firmware_rng.c src/csprng.c build/host/monocypher.o -lcrypto -o build/firmware-rng-test
	./build/firmware-rng-test
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-misleading-indentation -frounding-math -fno-fast-math -fsanitize=address,undefined -Iinclude tests/guest_float.c src/guest_float.c -lm -o build/guest-float-test
	./build/guest-float-test
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -Iinclude tests/guest.c src/guest.c src/guest_float.c -o build/guest-test
	./build/guest-test
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -Iinclude tests/guest_devices.c src/guest_devices.c src/guest.c src/guest_float.c -o build/guest-devices-test
	./build/guest-devices-test
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -Iinclude tests/guest_memory.c tests/linux_guest_image.S src/guest_memory.c src/guest_dtb.c src/guest.c src/guest_float.c -o build/guest-memory-test
	./build/guest-memory-test
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/commands.c src/commands.c -o build/commands-test
	./build/commands-test
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/text.c src/text.c assets/font.c -o build/text-test
	./build/text-test
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -Iinclude tests/disk_layout.c src/disk_layout.c -o build/disk-layout-test
	./build/disk-layout-test
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/exec.c src/exec.c -o build/exec-test
	./build/exec-test
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -DMNOS_HOST_PROCESS_TEST -Iinclude tests/process.c src/process.c src/exec.c src/usercopy.c -o build/process-test
	./build/process-test
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -Iinclude tests/file_api.c src/file_api.c src/disk_layout.c src/usercopy.c src/files.c src/mnfs.c src/auth.c src/password.c src/factor.c build/host/monocypher.o -o build/file-api-test
	./build/file-api-test
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/phys.c src/phys.c -o build/phys-test
	./build/phys-test
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -Iinclude tests/mnfs.c src/mnfs.c -o build/mnfs-test
	./build/mnfs-test
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -Iinclude tests/auth.c src/auth.c src/password.c src/factor.c build/host/monocypher.o -o build/auth-test
	./build/auth-test
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -Iinclude tests/factor.c src/auth.c src/password.c src/factor.c src/clock.c build/host/monocypher.o -lcrypto -o build/factor-test
	./build/factor-test
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -DMNOS_LITE=1 -Iinclude tests/lite_auth.c src/auth.c src/password.c src/factor.c src/clock.c build/host/monocypher.o -lcrypto -o build/lite-auth-test
	./build/lite-auth-test

build/mnos.elf: $(OBJECTS) linker.ld build/guest-config
	$(LD) -nostdlib --gc-sections -z max-page-size=0x1000 -T linker.ld -o $@ $(OBJECTS)

build/%.o: %.c build/flavor-config include/kernel.h include/boot_layout.h include/phys.h include/mnfs.h include/block.h include/auth.h include/factor.h include/clock.h include/exec.h include/process.h include/file_api.h include/usercopy.h include/user_mapping.h include/font.h include/icons.h include/commands.h include/guest.h include/guest_float.h include/guest_devices.h include/net.h include/guest_memory.h include/linux_guest.h include/uvc.h include/usb.h include/usb_platform.h
	mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -c $< -o $@

$(patsubst %.c,build/%.o,$(SOURCES)): Makefile
build/src/ui.o build/src/history.o: include/history.h
build/src/linux_guest.o: include/guest_slice.h
build/src/csprng.o build/src/devices.o build/src/rng.o: include/csprng.h include/entropy.h

.PHONY: uvc-tests
uvc-tests:
	mkdir -p build
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -Iinclude -c src/uvc.c -o build/uvc-test.o
	$(CXX) -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Iinclude tests/uvc.cpp build/uvc-test.o -o build/uvc-test
	./build/uvc-test

build/vendor/qrcodegen/qrcodegen.o: vendor/qrcodegen/qrcodegen.c vendor/qrcodegen/qrcodegen.h
	mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -Iinclude/freestanding -c $< -o $@

build/%.o: src/%.S
	mkdir -p $(dir $@)
	$(CC) -m64 -ffreestanding -fno-pie -c $< -o $@

build/desktop/kernel-x86_64.elf: $(OBJECTS) linker.ld build/guest-config
	mkdir -p build/desktop
	$(LD) -nostdlib --gc-sections -z max-page-size=0x1000 --defsym=native_efi_link=1 -e efi_kernel_entry -T linker.ld -o $@ $(OBJECTS)
