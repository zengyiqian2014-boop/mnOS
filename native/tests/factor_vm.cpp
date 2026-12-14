/* SPDX-License-Identifier: GPL-3.0-or-later
 * Real ISO/disk GUI, decoded screenshot QR, independent OpenSSL authenticator.
 * All credentials here belong only to the disposable test machine. */
#define main desktop_regression_main
#include "desktop_vm.cpp"
#undef main
#include "factor_oracle.hpp"
int main(int argc,char **argv) {
    try {
        require(argc==3,"usage: factor-vm BUILD/DESKTOP amd64|arm64");auto build=fs::canonical(argv[1]);std::string arch=argv[2];
        require(arch=="amd64"||arch=="arm64","arch");char directory[]="/tmp/mnos-factor-XXXXXX";require(mkdtemp(directory),"temporary disk");fs::path work=directory;
        std::ofstream(work/"disk.img").close();fs::resize_file(work/"disk.img",256ULL<<20);
        {
            VM vm(build,work,arch,0);vm.wait("INSTALLER READY");vm.send("\r");vm.wait("INSTALL CONFIRM");vm.send("ERASE\r");vm.wait("INSTALL PASS");
        }
        std::array<uint8_t,32> secret{};uint64_t last=0;
        {
            VM vm(build,work,arch,1);vm.login(true,true);
            vm.command("ordinarytest491","AUTH PROMPT: Enter the authenticator");
            auto screenshot=build/("factor-"+arch+"-qr.ppm");vm.screenshot(screenshot);std::string uri=scan(screenshot);secret=seed(uri);
            require(vm.output.find("secret=")==std::string::npos,"Enrollment key leaked to UART");
            vm.command(otp(secret,last),"2FA enabled. Store all 8 one-use recovery codes");vm.send(std::string(8,'\n'));vm.wait("Recovery codes acknowledged");
            vm.page_key("f5",4);vm.command("2fa status","Password + TOTP enabled.");
            OPENSSL_cleanse(uri.data(),uri.size());fs::remove(screenshot);
        }
        {
            VM vm(build,work,arch,2);vm.wait("AUTH PROMPT: Username:");vm.command("demo","AUTH PROMPT: Password:");vm.command("ordinarytest491","Authenticator code or an unused recovery code:");
            require(vm.output.find("DESKTOP READY")==std::string::npos,"Password alone opened 2FA desktop");
            vm.screenshot(build/("factor-"+arch+"-login.ppm"));
            vm.command("xxxxxx","Authentication failed");require(vm.output.find("DESKTOP READY")==std::string::npos,"Invalid code opened desktop");
            std::this_thread::sleep_for(3s);
            vm.command("demo","AUTH PROMPT: Password:");vm.command("ordinarytest491","Authenticator code or an unused recovery code:");
            vm.command(otp(secret,last),"Signed in as an ordinary user.");vm.wait("DESKTOP READY");
            vm.page_key("f5",4);vm.command("2fa status","Password + TOTP enabled.");
            vm.command("2fa disable","AUTH PROMPT: Password:");vm.command("ordinarytest491","Authenticator code or an unused recovery code:");
            vm.command(otp(secret,last),"Two-factor authentication disabled.");
        }
        OPENSSL_cleanse(secret.data(),secret.size());fs::remove_all(work);
        std::cout<<"2FA VM PASS "<<arch<<": real install, QR scan, independent TOTP, reboot persistence, password-only denial, wrong-code denial, login and authenticated disable\n";return 0;
    } catch(const std::exception &error) {std::cerr<<error.what()<<'\n';return 1;}
}
