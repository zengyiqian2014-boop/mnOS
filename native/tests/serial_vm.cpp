// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the normal native kernel without a GPU, guest OS or framebuffer.
#define main random_vm_main
#include "random_vm.cpp"
#undef main

static void exercise(Guest &vm) {
    vm.enrollment(true);
    vm.wait("SERIAL READY: native terminal");
    vm.enter("kernel security","Session privilege: ordinary user");
    vm.enter("write /ram/home/demo/session kept","written and flushed");
    vm.enter("cat /ram/root/private","Permission denied");
    vm.enter("useradd another","Permission denied");
    vm.enter("su","Root password:");
    vm.enter("rootadmintest785","Root session:");
    vm.enter("kernel security","Session privilege: root");
    vm.enter("write /ram/root/private protected","written and flushed");
    vm.enter("exit","Returned to ordinary user.");
    vm.enter("cat /ram/root/private","Permission denied");
    vm.enter("cat /ram/home/demo/session","OUT: kept");
    // Do not commit an incomplete write if a paste overflows the command buffer.
    vm.enter("write /ram/home/demo/session "+std::string(240,'x'),"Nothing was executed.");
    vm.enter("cat /ram/home/demo/session","OUT: kept");
    vm.enter("lock","AUTH PROMPT: Username:");
    vm.enter("demo","AUTH PROMPT: Password:");
    vm.enter("ordinarytest491","Signed in as an ordinary user.");
    vm.enter("whoami","OUT: demo");
    check(vm.output.find("ordinarytest491")==std::string::npos &&
          vm.output.find("rootadmintest785")==std::string::npos,"Credential in serial output");
    check(vm.output.find("DESKTOP READY:")==std::string::npos,"Unexpected framebuffer");
}
int main(int argc,char **argv) {
    try {
        check(argc==2,"Usage: serial-vm NATIVE_BUILD");
        auto build=fs::absolute(argv[1]);
        for (bool arm : {false,true}) {
            const std::string arch=arm?"arm64":"amd64";
            std::vector<std::string> args;
            if (arm) args={"qemu-system-aarch64","-machine","virt,gic-version=3","-cpu","max",
                           "-kernel",(build/"arm64/Image").string()};
            else args={"qemu-system-x86_64","-machine","q35","-cpu","max","-vga","none",
                       "-cdrom",(build/"native-demo.iso").string()};
            Guest vm(args,build/("process-serial-"+arch+".log"));
            exercise(vm);
            std::cout<<"SERIAL SESSION PASS "<<arch
                     <<": no GPU, MNFS homes, root transitions, oversized command rejection and lock\n";
        }
    } catch (const std::exception &e) {std::cerr<<e.what()<<'\n';return 1;}
}
