// SPDX-License-Identifier: GPL-3.0-or-later
// Actual Linux poweroff/restart against a disposable persistent MNFS disk.
// A diagnostic may set MNOS_TEST_PAYLOAD_BASELINE to identify an older payload;
// such a run validates current host lifecycle only, not current guest packages.
#define main desktop_install_vm_main
#include "desktop_vm.cpp"
#undef main
#include <cstdlib>

static void lifecycle_run(const std::vector<std::string> &args) {
    pid_t child=launch(args);int status=0;
    require(waitpid(child,&status,0)==child,"command wait");
    require(WIFEXITED(status)&&WEXITSTATUS(status)==0,"command failed: "+args[0]);
}
struct LifecycleFixture {
    fs::path work;
    LifecycleFixture(const fs::path &efi,const fs::path &mnfs) {
        char temp[]="/tmp/mnos-lifecycle-XXXXXX";
        require(mkdtemp(temp),"mkdtemp");work=temp;
        constexpr uint64_t mib=1024*1024;
        auto bytes=fs::file_size(efi);
        require(bytes&&bytes<1024*mib,"unexpected EFI payload size");
        auto size=std::max<uint64_t>(64*mib,((bytes+16*mib+mib-1)/mib)*mib);
        auto esp=work/"esp.img";
        std::ofstream(esp,std::ios::binary).close();fs::resize_file(esp,size);
        lifecycle_run({"mkfs.vfat","-F","32",esp.string()});
        lifecycle_run({"mmd","-i",esp.string(),"::/EFI","::/EFI/BOOT"});
        lifecycle_run({"mcopy","-i",esp.string(),efi.string(),"::/EFI/BOOT/BOOTX64.EFI"});
        lifecycle_run({mnfs.string(),"format",(work/"disk.img").string(),"16384"});
        fs::copy_file(firmware("/usr/share/OVMF/OVMF_VARS_4M.fd"),work/"vars.fd");
    }
    ~LifecycleFixture() {std::error_code error;fs::remove_all(work,error);}
};
static void host_guest(VM &vm,const std::string &command,const std::string &marker) {
    auto mark=vm.send("linux send "+command+"\n");
    const auto line="\r\n"+marker+"\r\n";
    vm.wait(line,mark,600);
    auto found=vm.output.find(marker+"\r\n",mark);
    require(found!=std::string::npos,"guest command marker");
    vm.wait("linux-guest# ",found+marker.size(),600);
}
static void fresh_guest(VM &vm) {
    vm.command("linux start","LINUX SIMULATION: confirmation requested");
    auto mark=vm.output.size();vm.key("ret");
    vm.wait("LINUX GUEST: start",mark,120);
    vm.wait("linux-guest# ",mark,900);
    vm.page_key("f5",4);
    vm.command("linux status","Persistent user-owned Linux data disk");
}
static void orderly_stop(VM &vm,const std::string &command) {
    auto mark=vm.send(command+"\n");
    vm.wait("LINUX SIMULATION: shutdown requested",mark,30);
    vm.wait("LINUX GUEST: stopped",mark,300);
    require(vm.output.find("LINUX SIMULATION: forced power cut",mark)==std::string::npos,
            "normal shutdown used a forced power cut");
    vm.command("linux status","Guest powered off / simulation off / RAM cleared");
}
int main(int argc,char **argv) {
    try {
        require(argc==4,"usage: linux-lifecycle-vm BOOTX64.EFI MNFS_TOOL OUTPUT");
        auto efi=fs::canonical(argv[1]),mnfs=fs::canonical(argv[2]),out=fs::absolute(argv[3]);
        fs::create_directories(out);
        setenv("MNOS_TEST_LINUX_GUEST","1",1);
        if(const char *baseline=std::getenv("MNOS_TEST_PAYLOAD_BASELINE"))
            std::cout<<"DIAGNOSTIC PAYLOAD BASELINE: "<<baseline
                     <<"; current host lifecycle only, not current guest packages"<<std::endl;
        LifecycleFixture fixture(efi,mnfs);
        {
            VM vm(out,fixture.work,"amd64",1,{"-drive","file="+(fixture.work/"esp.img").string()+",format=raw,readonly=on,if=virtio"});
            vm.wait("FILESYSTEM: /disk validated read-only");vm.login(true);vm.page_key("f5",4);
            fresh_guest(vm);
            vm.command("write /disk/home/demo/linux-data.img blocked", "file is in use; stop Linux first");
            vm.command("mv /disk/home/demo/linux-data.img /disk/home/demo/linux-data-moved.img", "file is in use; stop Linux first");
            auto power=vm.send("shutdown\ns");
            vm.wait("Linux is still running. Save its files and use linux stop before powering off this machine.",power,30);
            host_guest(vm,"echo MNOS_HOST_GUARDS_RETAINED_LINUX", "MNOS_HOST_GUARDS_RETAINED_LINUX");
            std::cout<<"LIFECYCLE PASS: native data-disk write and move refused; host power off retained Linux"<<std::endl;
            host_guest(vm,"printf 'normal-stop-data\\n' > /root/mnos-lifecycle.txt; echo MNOS_WRITE_STOP","MNOS_WRITE_STOP");
            auto busy=vm.send("linux send echo MNOS_BUSY_READY; read -r MNOS_BUSY_INPUT; echo MNOS_BUSY_RELEASED\n");
            vm.wait("\r\nMNOS_BUSY_READY\r\n",busy,120);
            vm.command("linux stop","Linux shell is busy; shutdown was not sent and guest RAM was retained.");
            require(vm.output.find("LINUX GUEST: stopped",busy)==std::string::npos,"busy refusal stopped Linux");
            vm.send("linux send continue\n");vm.wait("\r\nMNOS_BUSY_RELEASED\r\n",busy,120);
            vm.wait("linux-guest# ",vm.output.find("MNOS_BUSY_RELEASED\r\n",busy),120);
            vm.command("linux pause","Paused / guest RAM retained");
            orderly_stop(vm,"linux stop");
            std::cout<<"LIFECYCLE PASS: busy refusal retained running session; normal stop resumed paused Linux and waited for real poweroff"<<std::endl;

            fresh_guest(vm);
            host_guest(vm,"grep -Fxq normal-stop-data /root/mnos-lifecycle.txt && echo MNOS_STOP_PERSISTED","MNOS_STOP_PERSISTED");
            host_guest(vm,"printf 'normal-restart-data\\n' >> /root/mnos-lifecycle.txt; echo MNOS_WRITE_RESTART","MNOS_WRITE_RESTART");
            auto restart=vm.send("linux restart\n");
            vm.wait("LINUX SIMULATION: shutdown requested",restart,30);
            vm.wait("LINUX SIMULATION: restarting after guest poweroff",restart,300);
            auto stopped=vm.output.find("LINUX GUEST: stopped",restart);
            auto restarted=vm.output.find("LINUX SIMULATION: restarting after guest poweroff",restart);
            require(stopped!=std::string::npos&&stopped<restarted,"restart occurred before guest poweroff");
            vm.wait("LINUX GUEST: start",restarted,120);vm.wait("linux-guest# ",restarted,900);
            vm.page_key("f5",4);
            host_guest(vm,"grep -Fxq normal-restart-data /root/mnos-lifecycle.txt && echo MNOS_RESTART_PERSISTED","MNOS_RESTART_PERSISTED");
            host_guest(vm,"printf 'normal-disable-data\\n' >> /root/mnos-lifecycle.txt; echo MNOS_WRITE_DISABLE","MNOS_WRITE_DISABLE");
            orderly_stop(vm,"linux disable");
            std::cout<<"LIFECYCLE PASS: stop persisted guest writes; restart waited for poweroff and retained data; disable powered off Linux"<<std::endl;

            fresh_guest(vm);
            host_guest(vm,"grep -Fxq normal-disable-data /root/mnos-lifecycle.txt && echo MNOS_DISABLE_PERSISTED","MNOS_DISABLE_PERSISTED");
            auto forced=vm.send("linux send echo MNOS_FORCE_BUSY; read -r MNOS_FORCE_INPUT\n");
            vm.wait("\r\nMNOS_FORCE_BUSY\r\n",forced,120);
            vm.command("linux stop --force","WARNING: forced Linux power cut; unsaved files and package changes may be lost.");
            vm.wait("LINUX SIMULATION: forced power cut",forced,30);
            vm.command("linux status","Forced power cut / RAM cleared / disk consistency not guaranteed");
            require(vm.output.find("LINUX SIMULATION: shutdown requested",forced)==std::string::npos,
                    "explicit force unexpectedly queued an orderly shutdown");
            std::cout<<"LIFECYCLE PASS: disable persisted writes; explicit force cut a busy guest with data-loss warning"<<std::endl;
            vm.screenshot(out/"linux-lifecycle-final.ppm");
        }
        fs::rename(out/"desktop-amd64-1.log",out/"linux-lifecycle-amd64.log");
        std::cout<<(std::getenv("MNOS_TEST_PAYLOAD_BASELINE")?"DIAGNOSTIC ":"")<<"NATIVE LINUX LIFECYCLE PASS amd64: actual Linux boot, private MNFS persistence, busy refusal, normal stop/disable/restart, explicit force"<<std::endl;
        return 0;
    } catch(const std::exception &error) {
        std::cerr<<error.what()<<std::endl;return 1;
    }
}
