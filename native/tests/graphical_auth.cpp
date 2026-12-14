/* SPDX-License-Identifier: GPL-3.0-or-later
 * Graphical authentication check for the native Full edition. No UART and no test
 * endpoints. The input is the real Full ISO, and the disk is disposable.
 * Reuse the project's QEMU harness, fonts and independent host QR/OTP oracle.
 */
#define main mnos_included_desktop_test
#include "desktop_vm.cpp"
#undef main
#include "keyboard_boot.hpp"
extern "C" {
#include "font.h"
}
#include "factor_oracle.hpp"
#include <openssl/rand.h>
#include <sys/resource.h>
#include <sys/stat.h>

struct TempMachine {
    fs::path dir;
    TempMachine() {
        char pattern[] = "/dev/shm/mnos-gui-login-XXXXXX";
        require(mkdtemp(pattern), "Use a private Linux guest test environment with /dev/shm");
        dir = pattern;
    }
    ~TempMachine() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};

static constexpr unsigned panel = 0x1c2b38, ink = 0xe2ebf0, mint = 0x83d5bc, dim = 0x9aacba;
static unsigned mix(unsigned fg, unsigned bg, unsigned alpha) {
    unsigned result = 0;
    for (unsigned offset = 0; offset <= 16; offset += 8) {
        const auto a = (fg >> offset) & 255, b = (bg >> offset) & 255;
        result |= ((a * alpha + b * (255 - alpha)) / 255) << offset;
    }
    return result;
}
// Compare an expected label to the RGB output from QEMU. Decode the project's
// font on the host, independently of the kernel runtime and keyboard handler.
static bool label(const Frame &f, int x, int y, const std::string &s, unsigned fg,
                  unsigned bg = panel, unsigned size = 18) {
    if (x < 0 || y < 0 || x + int(text_width(s.c_str(), size)) > int(f.w) || y + 36 > int(f.h))
        return false;
    size_t i = 0;
    int advance = 0;
    unsigned matches = 0, wrong = 0;
    unsigned char bitmap[64 * 64];
    while (i < s.size()) {
        auto code = font_decode(s.c_str(), s.size(), &i);
        auto g = font_find(code, size);
        if (!g || g->code != code || !font_unpack(g, bitmap, sizeof bitmap))
            return false;
        const int w = font_scale(g->width, g, size), h = font_scale(g->height, g, size);
        const int left = x + (advance + 32) / 64 + font_scale(g->left, g, size);
        const int top = y + font_scale(g->top, g, size);
        if (left < 0 || top < 0 || left + w > int(f.w) || top + h > int(f.h))
            return false;
        for (int row = 0; row < h; ++row)
            for (int col = 0; col < w; ++col) {
                unsigned a = bitmap[(row * g->height / h) * g->width + col * g->width / w];
                if (!a)
                    continue;
                if (f.color(left + col, top + row) == mix(fg, bg, a))
                    ++matches;
                else
                    ++wrong;
            }
        advance += font_advance(g, size);
    }
    return matches > 15 && wrong == 0;
}
static int left(const Frame &f) {
    return int(f.w) / 2 - 390;
}
static int top(const Frame &f, int height) {
    return (int(f.h) - height) / 2;
}
static bool prompt(const Frame &f, const std::string &s, int h = 370) {
    return label(f, left(f) + 28, top(f, h) + 131, s, mint);
}
static bool status_line(const Frame &f, const std::string &s, int h = 370) {
    return label(f, left(f) + 28, top(f, h) + 75, s, dim);
}
static bool desktop(const Frame &f) {
    return label(f, 45, 4, "Applications", ink, 0x101923, 16) &&
           label(f, int(f.w) - 171, 4, "demo", dim, 0x101923, 16);
}
static std::string password() {
    std::array<unsigned char, 16> r{};
    require(RAND_bytes(r.data(), r.size()) == 1, "OpenSSL random generator");
    std::string s = "t9";
    for (unsigned char n : r)
        s += "abcdefghijklmnopqrstuvwxyz0123456789"[n % 36];
    OPENSSL_cleanse(r.data(), r.size());
    return s;
}
struct Keys {
    VM &vm;
    fs::path frame;
    std::string arch;
    template <class Fn> Frame expect(const std::string &note, Fn match) {
        std::cerr << "CHECK " << arch << " " << note << std::endl;
        return wait_frame(vm, frame, match, 160s);
    }
    void type(const std::string &s) {
        for (auto c : s) {
            require(('a' <= c && c <= 'z') || ('0' <= c && c <= '9'), "keyboard fixture");
            vm.key(std::string(1, c));
        }
    }
    void enter(const std::string &s) {
        type(s);
        vm.key("ret");
    }
    void masked(const std::string &s, int h = 370) {
        type(s);
        expect("masked input", [&](const Frame &f) {
            return label(f, left(f) + 42, top(f, h) + 194, std::string(s.size(), '*'), ink,
                         0x101b25);
        });
        vm.key("ret");
    }
    Frame field(const std::string &s, int h = 370) {
        return expect("form prompt", [&](const Frame &f) { return prompt(f, s, h); });
    }
    void login(const std::string &pw) {
        field("Username:");
        enter("demo");
        field("Password:");
        masked(pw);
        auto f = field("Authenticator code or an unused recovery code:");
        require(!desktop(f), "password alone opened the desktop");
    }
};
int main(int argc, char **argv) {
    try {
        require(argc == 3, "usage: graphical-auth amd64|arm64 FULL-ISO");
        require(!getenv("MNOS_TEST_LITE") && !getenv("MNOS_TEST_LINUX_GUEST"),
                "Full standalone only");
        std::string arch = argv[1];
        require(arch == "amd64" || arch == "arm64", "architecture");
        auto iso = fs::canonical(argv[2]);
        require(fs::is_regular_file(iso), "test only a regular ISO");
        umask(0077);
        rlimit no_core = {0, 0};
        require(!setrlimit(RLIMIT_CORE, &no_core), "disable core dumps");
        TempMachine tmp;
        const auto &dir = tmp.dir;
        auto screen = dir / "current.ppm";
        fs::create_symlink(iso, dir / ("mnOS-0.4-desktop-installer-" + arch + ".iso"));
        std::ofstream(dir / "disk.img").close();
        fs::resize_file(dir / "disk.img", 256ULL << 20);
        {
            VM vm(dir, dir, arch, 0, {}, {}, false, false, VM::Input::Local);
            Keys k{vm, screen, arch};
            require(vm.serial == -1, "serial device present");
            k.expect("supported target", [](const Frame &f) {
                return f.matches(f.w / 2 + 144, f.h / 2 + 112, 236, 46, 0x86e8cb) > 8000;
            });
            confirm_disk_install(vm, dir);
        }
        auto pw = password(), admin = password();
        require(pw != admin, "fixture credentials");
        uint64_t last = 0;
        std::array<uint8_t, 32> secret{};
        std::string previous;
        {
            VM vm(dir, dir, arch, 1, {}, {}, false, false, VM::Input::Local);
            Keys k{vm, screen, arch};
            require(vm.serial == -1, "serial device present");
            const std::string user = "New username (a-z, 0-9, _ or -):";
            k.field(user);
            k.enter("root");
            k.expect("reserved name in Chinese", [&](const Frame &f) {
                return prompt(f, user) && status_line(f, "此用户名已被系统占用，请填写一个其他的");
            });
            std::cout << "GUI NAME PASS " << arch
                      << " reserved root shows the required Chinese message" << std::endl;
            k.enter("demo");
            k.field("New password (12+ characters):");
            k.masked(pw);
            k.field("Confirm new password:");
            k.masked(pw);
            k.field("Create root password (12+ characters):");
            k.masked(admin);
            k.field("Confirm new password:");
            k.masked(admin);
            k.field("Enable an authenticator now? Y: set up / N: use password only");
            k.enter("y");
            k.field("Password:");
            k.masked(pw);
            const auto qr = k.field("Enter the authenticator's 6-digit code to enable 2FA:", 560);
            auto uri = scan(screen);
            secret = seed(uri);
            auto manual = uri.substr(uri.find("secret=") + 7, 52);
            require(label(qr, left(qr) + 28, top(qr, 560) + 518, manual, ink, panel, FONT_MONO18),
                    "QR and displayed manual key differ");
            OPENSSL_cleanse(manual.data(), manual.size());
            OPENSSL_cleanse(uri.data(), uri.size());
            fs::remove(screen);
            std::cout
                << "GUI FACTOR PASS " << arch
                << " ISO detached, masks verified, QR and all 52 manual Base32 characters agree"
                << std::endl;
            previous = otp(secret, last);
            k.masked(previous, 560);
            for (int n = 0; n < 8; n++) {
                k.field("Save this recovery code; Enter shows the next (8 total):", 450);
                vm.key("ret");
            }
            k.expect("signed in after enrollment", desktop);
        }
        {
            VM vm(dir, dir, arch, 2, {}, {}, false, false, VM::Input::Local);
            Keys k{vm, screen, arch};
            require(vm.serial == -1, "serial device present");
            const Frame initial = k.field("Username:");
            k.login(pw);
            k.masked(previous);
            k.expect("previous code refused", [](const Frame &f) {
                return prompt(f, "Username:") &&
                       status_line(f, "Authentication failed. Wait before retrying.") &&
                       !desktop(f);
            });
            std::this_thread::sleep_for(3s);
            k.login(pw);
            const std::string fresh = otp(secret, last);
            k.masked(fresh);
            k.expect("password and new code open desktop", desktop);
            std::cout << "GUI RELOGIN PASS " << arch
                      << " two disk boots, no serial, no password-only access, previous code "
                         "rejected, fresh code accepted"
                      << std::endl;
            vm.key("f5");
            k.enter("lock");
            const Frame locked = k.field("Username:");
            require(initial.w == locked.w && initial.h == locked.h, "login geometry");
            // Compare against a fresh sign-in, without saving another user's
            // panel or any pixels from the enrollment and recovery screens.
            const size_t strip = size_t(initial.w) * 36 * 3;
            if (!std::equal(initial.bytes.begin(), initial.bytes.begin() + strip,
                            locked.bytes.begin())) {
                std::cerr << "Top panel was not cleared on lock" << std::endl;
                return 1;
            }
            std::cout << "GUI LOCK PASS " << arch << " entire title bar matches clean login"
                      << std::endl;
        }
        OPENSSL_cleanse(pw.data(), pw.length());
        OPENSSL_cleanse(admin.data(), admin.length());
        OPENSSL_cleanse(secret.data(), secret.size());
        return 0;
    } catch (const std::exception &) {
        std::cerr << "Graphical authentication check failed (sensitive output suppressed)"
                  << std::endl;
        return 1;
    }
}
