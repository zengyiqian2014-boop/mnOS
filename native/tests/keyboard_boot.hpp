// SPDX-License-Identifier: GPL-3.0-or-later
// No UART and no log-based assertions. Install through firmware input, then
// type into the original kernel's account form with the installation ISO gone.
#pragma once
struct Frame {
    unsigned w = 0, h = 0;
    std::vector<unsigned char> bytes;
    bool read(const fs::path &file) {
        std::ifstream in(file, std::ios::binary);
        std::string magic;
        unsigned max = 0;
        in >> magic >> w >> h >> max;
        if (magic != "P6" || max != 255 || w < 800 || h < 600 || w > 4096 || h > 4096)
            return false;
        in.get();
        bytes.resize(w * h * 3);
        return bool(in.read(reinterpret_cast<char *>(bytes.data()), bytes.size()));
    }
    unsigned color(unsigned x, unsigned y) const {
        require(x < w && y < h, "pixel outside test frame");
        const auto *p = &bytes[(w*y+x)*3];
        return (p[0] << 16) | (p[1] << 8) | p[2];
    }
    unsigned matches(unsigned x, unsigned y, unsigned width, unsigned height, unsigned rgb) const {
        unsigned total = 0;
        for (unsigned row = y; row < y + height; ++row)
            for (unsigned col = x; col < x + width; ++col)
                total += color(col, row) == rgb;
        return total;
    }
    bool account_form() const {
        return color(w/2-310, h/2+48) == 0x101b25 &&
               matches(w/2-365,h/2-55,480,38,0x83d5bc) > 20;
    }
    bool has_name() const {
        return matches(w/2-350, h/2+3, 72, 44, 0xe2ebf0) > 10;
    }
    bool prompt_changed(const Frame &old) const {
        if (w != old.w || h != old.h) return false;
        unsigned changed = 0;
        for (unsigned y = h/2-55; y < h/2-18; ++y)
            for (unsigned x = w/2-365; x < w/2+115; ++x)
                changed += color(x, y) != old.color(x, y);
        return changed > 100;
    }
};
template<class Match>
static Frame wait_frame(VM &vm, const fs::path &file, Match match,
                        std::chrono::seconds timeout = 90s) {
    Frame f;
    auto deadline = Clock::now() + timeout;
    do {
        vm.screenshot(file);
        if (f.read(file) && match(f)) return f;
    } while (Clock::now() < deadline);
    throw std::runtime_error("expected GUI state missing: " + file.filename().string());
}
static void account_input(VM &vm, const fs::path &work) {
    auto first = wait_frame(vm, work/"account.ppm", [](const Frame &f) {
        return f.account_form() && !f.has_name();
    });
    for (const char *key : {"d","e","m","o"}) vm.key(key);
    wait_frame(vm, work/"username.ppm", [](const Frame &f) {
        return f.account_form() && f.has_name();
    });
    vm.key("ret");
    // The input must clear AND the username prompt must change. A missing
    // COM1 once produced an endless stream of phantom bytes on this page.
    wait_frame(vm, work/"next.ppm", [&](const Frame &f) {
        return f.account_form() && !f.has_name() && f.prompt_changed(first);
    });
}
// Only confirm the private disposable test disk after checking the review screen.
static void confirm_disk_install(VM &vm, const fs::path &work) {
    vm.key("ret");
    wait_frame(vm, work/"review.ppm", [](const Frame &f) {
        return f.color(f.w/2, f.h/2+24) == 0x1b3041 &&
               f.color(f.w/2, f.h/2+71) == 0x86e8cb;
    });
    for (const char *key : {"shift-e","shift-r","shift-a","shift-s","shift-e","ret"})
        vm.key(key);
    wait_frame(vm, work/"installed.ppm", [](const Frame &f) {
        return f.matches(f.w/2-380, f.h/2-218, 512, 45, 0x86e8cb) > 50;
    });
}
inline void keyboard_boot(const fs::path &work, const std::string &arch, const fs::path &iso,
                          const std::string &mode = "keyboard") {
    // Each caller creates this throwaway disk immediately before this test.
    require(fs::file_size(work/"disk.img") == (256ULL << 20), "expected a new fixture disk");
    {
        // FirmwareUSB uses only USB input during installation. The other ARM
        // tests keep the same MMIO keyboard across the entire boot process.
        auto input = mode == "keyboard-usb" ? VM::Input::FirmwareUSB : VM::Input::Local;
        VM vm(work, work, arch, 0, {}, iso, false, false, input);
        wait_frame(vm, work/"select.ppm", [](const Frame &f) {
            return f.matches(f.w/2+144, f.h/2+112, 236, 46, 0x86e8cb) > 8000;
        });
        if (mode == "keyboard-live") {
            vm.key("b");
            account_input(vm, work);
            return;
        }
        vm.key("l");
        confirm_disk_install(vm, work);
    }
    {
        VM vm(work, work, arch, 1, {}, iso, false, false, VM::Input::Local);
        account_input(vm, work);
    }
    std::cout << "NATIVE KEYBOARD PASS " << arch << " no serial, " << mode << " and account input\n";
}
