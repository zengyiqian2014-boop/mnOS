// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise only throwaway QEMU disks created under the test directory.
#define main native_desktop_suite
#include "desktop_vm.cpp"
#undef main
#include "keyboard_boot.hpp"

int main(int argc, char **argv) {
    try {
        require(argc == 6, "usage: verify-boot ARCH ISO VARS TEST-DIR CASE");
        const std::string arch = argv[1], scenario = argv[5];
        require(arch == "amd64" || arch == "arm64", "invalid test architecture");
        const auto iso = fs::canonical(argv[2]), vars = fs::canonical(argv[3]);
        const auto base = fs::canonical(argv[4]);
        const auto work = base / scenario;
        const bool usb = scenario == "usb-install";
        const bool io_error = scenario == "write-failed";
        const bool keyboard = scenario == "keyboard" || scenario == "keyboard-live" ||
                              (scenario == "keyboard-usb" && arch == "arm64");
        require(scenario == "install" || usb || io_error || keyboard ||
                scenario == "installer-off" || scenario == "system-off" ||
                scenario == "installer-rejected" || scenario == "system-rejected", "unknown case");
        require(fs::create_directory(work), "test directory exists");
        const bool installed = scenario.rfind("system-", 0) == 0;
        const auto disk = work / "disk.img";
        if (installed) {
            fs::copy_file(base / "install" / "disk.img", disk);
        } else {
            std::ofstream(disk).close();
            fs::resize_file(disk, 256ULL << 20);
        }
        fs::copy_file(vars, work / "vars.fd");
        if (keyboard) {
            keyboard_boot(work, arch, iso, scenario);
        } else if (io_error) {
            VM vm(work, work, arch, 0, {}, iso, false, true);
            vm.wait("mnOS: Secure Boot enforced.");
            vm.wait("INSTALLER READY");
            vm.wait("INSTALL CONFIRM", vm.send("\r"));
            vm.wait("INSTALL FAIL: disk write/readback.", vm.send("ERASE\r"));
            require(vm.output.find("INSTALL BOOT:") == std::string::npos &&
                    vm.output.find("INSTALL PASS") == std::string::npos,
                    "failed operation reported installation or touched boot policy");
        } else if (scenario == "install" || usb) {
            {
                VM vm(work, work, arch, 0, {}, iso, usb);
                vm.wait("mnOS: Secure Boot enforced.");
                vm.wait("INSTALLER READY");
                if (usb) {
                    vm.screenshot(base / "usb-installer.ppm");
                    vm.wait("INSTALL LANGUAGE zh-CN", vm.send("l"));
                    vm.screenshot(base / "usb-installer-zh.ppm");
                    vm.wait("INSTALL CONFIRM", vm.send("\r"));
                    vm.screenshot(base / "usb-review-zh.ppm");
                    vm.wait("INSTALL REFUSED", vm.send("ERASEX\r"), 15);
                    vm.wait("INSTALL CANCELLED", vm.send("\033"));
                    require(vm.output.find("INSTALL BOOT:") == std::string::npos,
                            "cancelled operation reached firmware registration");
                    vm.wait("INSTALL LANGUAGE en", vm.send("l"));
                    vm.wait("UEFI: keep boot order.", vm.send("u"));
                    vm.wait("UEFI: mnOS first after installation.", vm.send("u"));
                    vm.wait("INSTALLER READY", vm.send("r"));
                } else {
                    vm.wait("UEFI: keep boot order.", vm.send("u"));
                }
                vm.wait("INSTALL CONFIRM", vm.send("\r"));
                auto start = vm.send("ERASE\r");
                vm.wait("INSTALL PASS", start);
                require(vm.output.find(usb ? "INSTALL BOOT: mnOS first, verified." :
                                             "INSTALL BOOT: order preserved by request.", start)
                        != std::string::npos, "unexpected UEFI boot policy");
            }
            {
                VM vm(work, work, arch, 1, {}, iso);
                vm.wait("mnOS: Secure Boot enforced.");
                vm.wait("FILESYSTEM: installed GPT / MNFS partition found");
                vm.login(true);
                vm.screenshot(base / (usb ? "usb-desktop.ppm" : "verified-desktop.ppm"));
                vm.page_key("f5", 4);
                auto mark = vm.send("kernel security\n");
                vm.wait("Session privilege: ordinary user", mark);
                vm.wait("OUT: Stack protector: randomized, read-only", mark);
                vm.wait("OUT: Secure Boot: enforced by UEFI at launch", mark);
            }
        } else {
            VM vm(work, work, arch, installed ? 1 : 0, {}, iso);
            if (scenario.find("-off") != std::string::npos) {
                vm.wait("mnOS: Secure Boot required. Boot stopped.", 0, 60);
            } else {
                vm.wait(": Access Denied", 0, 60);
                require(vm.output.find("BdsDxe: failed to load Boot") != std::string::npos,
                        "missing firmware rejection");
                require(vm.output.find("mnOS: Secure Boot enforced.") == std::string::npos,
                        "untrusted EFI image received control");
            }
            require(vm.output.find("INSTALLER READY") == std::string::npos &&
                    vm.output.find("AUTH PROMPT:") == std::string::npos,
                    "a protected interface opened after refusal");
        }
        std::cout << "NATIVE VERIFIED BOOT PASS " << arch << " " << scenario << '\n';
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
