/* SPDX-License-Identifier: GPL-3.0-or-later
 * Install from ISO to a fresh disk, remove ISO, boot original GUI, save a file
 * and settings, reboot again. MNOS_TEST_LINUX_GUEST also tests bundled Linux
 * inside the original host kernel; the harness uses C++, not Python. */
#include <chrono>
#include <algorithm>
#include <csignal>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>
using namespace std::chrono_literals;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
static std::string firmware(const char *path) {
    const char *root = std::getenv("MNOS_FIRMWARE_ROOT");
    return std::string(root ? root : "") + path;
}
static void require(bool ok, const std::string &why) {
    if (!ok)
        throw std::runtime_error(why);
}
static void require_guest_frame(const fs::path &path,unsigned x,unsigned y,unsigned width,unsigned height) {
    std::ifstream image(path,std::ios::binary);std::string magic;unsigned w=0,h=0,max=0;
    image>>magic>>w>>h>>max;
    require(magic=="P6"&&w&&h&&w<=8192&&h<=8192&&max==255,"framebuffer PPM header");
    require(x+width<=w&&y+height<=h,"guest framebuffer rectangle");
    image.get();size_t green=0,dark=0,text=0;
    for(size_t i=0;i<(size_t)w*h;i++) {
        unsigned char rgb[3];image.read((char *)rgb,3);require((bool)image,"truncated framebuffer");
        unsigned px=i%w,py=i/w;
        if(px<x||px>=x+width||py<y||py>=y+height)continue;
        if(rgb[0]==0x24&&rgb[1]==0x8b&&rgb[2]==0x42)green++;
        if(rgb[0]<40&&rgb[1]<50&&rgb[2]<55)dark++;
        if(rgb[0]>110&&rgb[1]>110&&rgb[2]>110)text++;
    }
    require(green>100,"Linux X11 background was not rendered in the native framebuffer");
    require(dark>5000&&text>150,"Linux application window/text was not rendered inside the guest framebuffer");
}
static bool guest_frame_changed(const fs::path &before,const fs::path &after,unsigned x,unsigned y,unsigned width,unsigned height) {
    std::ifstream old_image(before,std::ios::binary),new_image(after,std::ios::binary);
    std::string old_magic,new_magic;unsigned ow=0,oh=0,om=0,nw=0,nh=0,nm=0;
    old_image>>old_magic>>ow>>oh>>om;new_image>>new_magic>>nw>>nh>>nm;
    require(old_magic=="P6"&&new_magic=="P6"&&ow&&oh&&ow==nw&&oh==nh&&ow<=8192&&oh<=8192&&om==255&&nm==255,
            "application framebuffer comparison headers");
    require(x+width<=ow&&y+height<=oh,"application framebuffer rectangle");
    old_image.get();new_image.get();size_t changed=0;
    for(size_t i=0;i<(size_t)ow*oh;i++) {
        unsigned char old_rgb[3],new_rgb[3];old_image.read(reinterpret_cast<char *>(old_rgb),3);new_image.read(reinterpret_cast<char *>(new_rgb),3);
        require((bool)old_image&&(bool)new_image,"truncated application framebuffer");
        unsigned px=i%ow,py=i/ow;if(px<x||px>=x+width||py<y||py>=y+height)continue;
        int delta=0;for(unsigned c=0;c<3;c++)delta+=std::abs(int(new_rgb[c])-int(old_rgb[c]));
        if(delta>24)changed++;
    }
    return changed>(size_t)width*height/20;
}
static bool browser_rendered(const fs::path &path,unsigned x,unsigned y,unsigned width,unsigned height) {
    std::ifstream image(path,std::ios::binary);std::string magic;unsigned w=0,h=0,max=0;
    image>>magic>>w>>h>>max;
    require(magic=="P6"&&w&&h&&w<=8192&&h<=8192&&max==255,"browser PPM header");
    require(x+width<=w&&y+height<=h,"browser framebuffer rectangle");
    image.get();size_t pink=0,cyan=0;
    for(size_t i=0;i<(size_t)w*h;i++) {
        unsigned char rgb[3];image.read((char *)rgb,3);require((bool)image,"truncated browser framebuffer");
        unsigned px=i%w,py=i/w;
        if(px<x||px>=x+width||py<y||py>=y+height)continue;
        if(rgb[0]==0xe3&&rgb[1]==0x43&&rgb[2]==0x97)pink++;
        if(rgb[0]==0x59&&rgb[1]==0xd6&&rgb[2]==0xea)cyan++;
    }
    // These blocks exist only after our page's JavaScript paints its canvas.
    // A running process, empty window or first-run page cannot satisfy this.
    return pink>200&&cyan>200;
}
static pid_t launch(const std::vector<std::string> &args) {
    pid_t p = fork();
    require(p >= 0, "fork");
    if (!p) {
        std::vector<char *> a;
        for (auto &s : args)
            a.push_back(const_cast<char *>(s.c_str()));
        a.push_back(nullptr);
        execvp(a[0], a.data());
        _exit(127);
    }
    return p;
}
static int connect_socket(const fs::path &path) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    require(fd >= 0, "socket");
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    require(path.string().size() < sizeof a.sun_path, "path size");
    strcpy(a.sun_path, path.c_str());
    auto end = Clock::now() + 15s;
    while (connect(fd, (sockaddr *)&a, sizeof a)) {
        require(Clock::now() < end, "socket connect " + path.string());
        std::this_thread::sleep_for(30ms);
    }
    return fd;
}
struct VM {
    pid_t pid = -1;
    int serial = -1, monitor = -1;
    std::string output;
    fs::path log;
    enum class Input { Serial, Local, FirmwareUSB };
    VM(const fs::path &build, const fs::path &work, const std::string &arch, unsigned phase,
       const std::vector<std::string> &extra = {}, const fs::path &verified_media = {},
       bool usb_install = false, bool fail_writes = false, Input input = Input::Serial)
        : log(build / ("desktop-" + arch + "-" + std::to_string(phase) + ".log")) {
        std::ofstream(log).close();
        auto disk = work / "disk.img", vars = work / "vars.fd",
             socket = work / ("serial" + std::to_string(phase)),
             qmp = work / ("qmp" + std::to_string(phase));
        std::vector<std::string> a;
        if (fail_writes) {
            // Fail guest writes to the disposable installation target only.
            const auto faults = work / "disk-errors.conf";
            std::ofstream(faults) << "[inject-error]\nevent = \"write_aio\"\nerrno = \"5\"\n"
                                     "once = \"off\"\nimmediately = \"on\"\n";
            disk = "blkdebug:" + faults.string() + ":" + disk.string();
        }
        const bool secure = !verified_media.empty();
        if (secure) require(fs::is_regular_file(vars), "test needs private UEFI variables");
        if (arch == "arm64") {
            a = {"qemu-system-aarch64", "-machine", "virt,gic-version=3,acpi=off"};
            if (secure)
                a.insert(a.end(), {"-drive", "if=pflash,format=raw,unit=0,readonly=on,file=" +
                                   firmware("/usr/share/AAVMF/AAVMF_CODE.secboot.fd"),
                                   "-drive", "if=pflash,format=raw,unit=1,file=" + vars.string()});
            else
                a.insert(a.end(), {"-bios", firmware("/usr/share/qemu-efi-aarch64/QEMU_EFI.fd")});
            a.insert(a.end(), {"-device",
                 "ramfb",
                 "-global",
                 "virtio-mmio.force-legacy=false",
                 "-device",
                 "virtio-rng-device"});
            if (input == Input::FirmwareUSB)
                a.insert(a.end(), {"-device", "qemu-xhci,id=installerusb",
                                   "-device", "usb-kbd,bus=installerusb.0"});
            else
                a.insert(a.end(), {"-device", "virtio-keyboard-device"});
            a.insert(a.end(), {"-device", "virtio-mouse-device", "-drive",
                 "file=" + disk.string() + ",format=raw,if=none,id=data",
                 "-device", "virtio-blk-device,drive=data"});
        } else {
            if (phase == 0 && !secure)
                fs::copy_file(firmware("/usr/share/OVMF/OVMF_VARS_4M.fd"), vars);
            a = {"qemu-system-x86_64"};
            if (secure) {
                // SMM-protected OVMF needs Q35. Keep the disk on a real PIIX
                // IDE device so the native ATA driver can still reach it.
                a.insert(a.end(), {"-machine", "q35,smm=on", "-global",
                    "driver=cfi.pflash01,property=secure,value=on", "-device", "piix3-ide,id=ata"});
            }
            a.insert(a.end(), {"-drive",
                 "if=pflash,format=raw,readonly=on,file=" + firmware(secure ?
                     "/usr/share/OVMF/OVMF_CODE_4M.secboot.fd" : "/usr/share/OVMF/OVMF_CODE_4M.fd"),
                 "-drive",
                 "if=pflash,format=raw,file=" + vars.string(),
                 "-vga",
                 "std",
                 "-device",
                 "virtio-rng-pci"});
            if (secure)
                a.insert(a.end(), {"-drive", "file=" + disk.string() + ",format=raw,if=none,id=systemdisk",
                                   "-device", "ide-hd,bus=ata.0,drive=systemdisk"});
            else
                a.insert(a.end(), {"-drive","file=" + disk.string() + ",format=raw,if=ide,index=0,id=systemdisk"});
        }
        if (const char *data = std::getenv("MNOS_QEMU_DATA")) {
            a.push_back("-L"); a.push_back(data);
        }
        if (phase == 0) {
            const auto iso = secure ? verified_media :
                build / (std::string("mnOS-0.4-desktop-installer") +
                         (std::getenv("MNOS_TEST_LITE") ? "-lite-" : "-") + arch + ".iso");
            if (usb_install) {
                // A raw write leaves space after the ISO. Only the USB device
                // has a boot index, so firmware can skip the internal disk.
                auto stick = work / "stick.img";
                require(fs::file_size(iso) < (8ULL << 30), "USB fixture size");
                fs::copy_file(iso, stick);
                fs::resize_file(stick, 8ULL << 30);
                a.insert(a.end(), {"-device", "qemu-xhci,id=fixtureusb", "-drive",
                    "file=" + stick.string() + ",format=raw,if=none,id=stick,snapshot=on",
                    "-device", "usb-storage,removable=on,bus=fixtureusb.0,drive=stick,bootindex=1"});
            } else {
                a.insert(a.end(), {"-cdrom", iso.string(), "-boot", "order=d"});
            }
        }
        // Accelerate the development VM when available. This executes the
        // original mnOS host on a CPU; its RV64 Linux guest still uses our
        // software interpreter. Cross-architecture and forced TCG stay emulated.
#if defined(__aarch64__)
        const bool native_arch=arch=="arm64";
#elif defined(__x86_64__)
        const bool native_arch=arch=="amd64";
#else
        const bool native_arch=false;
#endif
        bool kvm=native_arch&&!std::getenv("MNOS_TEST_TCG")&&access("/dev/kvm",R_OK|W_OK)==0;
        std::cout<<"OUTER QEMU "<<arch<<" phase "<<phase<<" accelerator "<<(kvm?"KVM":"TCG")<<std::endl;
        const std::vector<std::string> common = {"-accel",
                                                 kvm?"kvm":"tcg",
                                                 "-cpu",
                                                 kvm?"host":"max",
                                                 "-smp",
                                                 "2",
                                                 "-m",
                                                 std::getenv("MNOS_TEST_LINUX_GUEST") ? "4096" : "1024",
                                                 "-display",
                                                 "none",
                                                 "-nic",
                                                 "none",
                                                 "-no-reboot",
                                                 "-monitor",
                                                 "none",
                                                 "-qmp",
                                                 "unix:" + qmp.string() + ",server=on,wait=off",
                                                 "-serial",
                                                 input != Input::Serial ? "none" :
                                                     "unix:" + socket.string() + ",server=on,wait=on"};
        a.insert(a.end(), common.begin(), common.end());
        if (std::getenv("MNOS_TEST_LINUX_GUEST")) {
            a.insert(a.end(), {"-netdev", "user,id=guestnet", "-device",
                arch=="arm64" ? "virtio-net-device,netdev=guestnet" : "virtio-net-pci,disable-legacy=on,netdev=guestnet"});
        }
        a.insert(a.end(), extra.begin(), extra.end());
        pid = launch(a);
        if (input == Input::Serial) serial = connect_socket(socket);
        monitor = connect_socket(qmp);
        qmp_command("{\"execute\":\"qmp_capabilities\"}");
    }
    ~VM() {
        if (serial >= 0)
            close(serial);
        if (monitor >= 0)
            close(monitor);
        if (pid > 0) {
            kill(pid, SIGTERM);
            waitpid(pid, nullptr, 0);
        }
        std::ofstream(log) << output;
    }
    void poll_serial() {
        pollfd p{serial, POLLIN, 0};
        if (poll(&p, 1, 100) <= 0)
            return;
        char buf[8192];
        auto n = read(serial, buf, sizeof buf);
        require(n > 0, "serial closed\n" + output);
        output.append(buf, n);
        std::ofstream(log, std::ios::app).write(buf, n);
        require(output.find("PANIC") == std::string::npos, output);
        require(output.find("Buffer I/O error on device mnos1") == std::string::npos &&
                    output.find("EXT4-fs error (device mnos1)") == std::string::npos &&
                    output.find("I/O failed; remount required") == std::string::npos,
                "guest storage failure\n" + output);
    }
    void capture_guest_failure() {
        if(!std::getenv("MNOS_TEST_LINUX_GUEST"))return;
        // A host-console screenshot only shows periodic statistics. Preserve
        // the actual guest display before unwinding/terminating the VM.
        try {
            const auto mark=output.size();send("linux resume\n");
            const auto until=Clock::now()+5s;
            while(Clock::now()<until&&output.find("UI: page 7",mark)==std::string::npos)poll_serial();
            require(output.find("UI: page 7",mark)!=std::string::npos,"Cannot switch to the guest display");
            screenshot(log.parent_path()/(log.stem().string()+"-linux-guest-failure.ppm"));
        } catch(const std::exception &error) {
            std::cerr<<"Guest failure screenshot unavailable: "<<error.what()<<'\n';
        }
    }
    void wait(const std::string &s, size_t mark = 0, unsigned seconds = 0, bool host_stats = false) {
        auto end = Clock::now() + (seconds ? std::chrono::seconds(seconds) :
            std::getenv("MNOS_TEST_LINUX_GUEST") ? 900s : 150s), last = Clock::now(), stats = last;
        auto found=[&] {
            if(output.find(s,mark)!=std::string::npos)return true;
            // Native diagnostics use LF; Linux uses CRLF. A diagnostic line
            // directly before a guest marker must not hide a successful step.
            // Still require the complete marker line, never a command echo.
            if(s.size()>4&&s.compare(0,2,"\r\n")==0&&s.compare(s.size()-2,2,"\r\n")==0) {
                auto line=s.substr(2);size_t at=output.find(line,mark);
                while(at!=std::string::npos){if(!at||output[at-1]=='\n')return true;at=output.find(line,at+1);}
            }
            return false;
        };
        while (!found()) {
            if (Clock::now() - last > 5s) {
                qmp_command("{\"execute\":\"screendump\",\"arguments\":{\"filename\":\"" +
                            log.string() + ".ppm\"}}");
                last = Clock::now();
            }
            if(Clock::now()>=end) {
                if(host_stats)capture_guest_failure();
                throw std::runtime_error("timeout: "+s+"\n"+output);
            }
            poll_serial();
            if(host_stats) {
                // A refused host-to-guest command cannot produce its marker.
                // Report the transport error immediately instead of waiting
                // for a GUI timeout and mistaking it for an application fault.
                for(const char *error:{
                    "\nOUT: Linux input is too long; it was not sent.",
                    "\nOUT: Wait for the queued Linux app before sending another command.",
                    "\nOUT: Linux simulation is off or paused. Open a Linux app or resume first."}) {
                    if(output.find(error,mark)!=std::string::npos) {
                        capture_guest_failure();
                        throw std::runtime_error("guest command was not delivered\n"+output.substr(mark));
                    }
                }
            }
            if(output.find("\nMNOS_TEST_FAILURE_",mark)!=std::string::npos) {
                if(host_stats)capture_guest_failure();
                throw std::runtime_error("guest prerequisite failed\n"+output.substr(mark));
            }
            if(host_stats && (s.find("MNOS_APT_")!=std::string::npos || s.find("MNOS_DEB_IMPORT_PASS")!=std::string::npos))
                require(output.find("\nE: ",mark)==std::string::npos && output.find("mnos-convert: ",mark)==std::string::npos,
                        "Package transaction failed\n"+output.substr(mark));
            // Only commands sent from the host console may query host stats.
            // Never inject these keys into a guest console or a GUI window.
            if(host_stats&&Clock::now()-stats>30s) {send("linux stats\n");stats=Clock::now();}
        }
    }
    size_t send(const std::string &s) {
        auto m = output.size();
        for (char c : s) {
            require(::send(serial, &c, 1, MSG_NOSIGNAL) == 1, "send");
            std::this_thread::sleep_for(35ms);
        }
        return m;
    }
    void command(const std::string &s, const std::string &wanted, unsigned seconds = 0) {
        if(s.compare(0,11,"linux send ")==0)require(s.size()<256,"test command exceeds the native console buffer");
        auto m = send(s + "\n");
        wait(wanted, m, seconds, s.compare(0,11,"linux send ")==0);
    }
    void guest_command(const std::string &s,const std::string &wanted) {
        auto mark=send(s+"\n");wait(wanted,mark);
        wait("linux-guest# ",output.find(wanted,mark)+wanted.size());
    }
    void qmp_command(const std::string &s) {
        std::string cmd = s + "\n", reply;
        require(::send(monitor, cmd.data(), cmd.size(), MSG_NOSIGNAL) == (ssize_t)cmd.size(),
                "QMP send");
        auto end = Clock::now() + 10s;
        while (reply.find("\"return\"") == std::string::npos) {
            require(Clock::now() < end, "QMP response timeout: " + reply);
            /* Keep draining the guest UART while waiting for a screendump.
             * A burst of help output must not stall the emulated UART or QMP. */
            pollfd p[2]={{monitor, POLLIN, 0}, {serial, POLLIN, 0}};
            if (poll(p, 2, 100) <= 0)
                continue;
            if (p[1].revents & POLLIN) poll_serial();
            if (!(p[0].revents & POLLIN)) continue;
            char b[8192];
            auto n = read(monitor, b, sizeof b);
            require(n > 0, "QMP closed");
            reply.append(b, n);
            require(reply.find("\"error\"") == std::string::npos, "QMP error: " + reply);
        }
    }
    void screenshot(const fs::path &path) {
        std::this_thread::sleep_for(500ms);
        fs::remove(path);
        qmp_command("{\"execute\":\"screendump\",\"arguments\":{\"filename\":\"" + path.string() +
                    "\"}}");
        require(fs::exists(path), "screenshot");
    }
    void key(const std::string &name) {
        qmp_command(
            "{\"execute\":\"human-monitor-command\",\"arguments\":{\"command-line\":\"sendkey " +
            name + "\"}}");
        std::this_thread::sleep_for(200ms);
    }
    void page_key(const std::string &name,unsigned page) {
        auto mark=output.size();key(name);wait("UI: page "+std::to_string(page),mark);
    }
    void mouse_move(int dx, int dy, bool pace=true) {
        qmp_command("{\"execute\":\"input-send-event\",\"arguments\":{\"events\":[{\"type\":"
                    "\"rel\",\"data\":{\"axis\":\"x\",\"value\":" +
                    std::to_string(dx) +
                    "}},{\"type\":\"rel\",\"data\":{\"axis\":\"y\",\"value\":" +
                    std::to_string(dy) + "}}]}}");
        if(pace)std::this_thread::sleep_for(150ms);
    }
    // QEMU's VirtIO mouse can report a group of movements between two
    // timer polls. Missing even one 32-40 px step lands below the menu bar.
    void arm_pointer_burst(int height) {
        mouse_move(-32767, -32767);
        const int step = height >= 659 ? 40 : 32;
        mouse_move(60, 18 + 16 * step);
        auto mark=output.size();
        for(unsigned i=0;i<16;i++)
            mouse_move(0, -step, false);
        mouse_click();
        wait("DESKTOP: launcher opened by pointer",mark,20);
        key("esc");
    }
    void mouse_click() {
        for (bool down : {true, false}) {
            qmp_command("{\"execute\":\"input-send-event\",\"arguments\":{\"events\":[{\"type\":"
                        "\"btn\",\"data\":{\"down\":" +
                        std::string(down ? "true" : "false") + ",\"button\":\"left\"}}]}}");
            std::this_thread::sleep_for(150ms);
        }
    }
    void click_at(int x,int y) {
        for(unsigned i=0;i<20;i++)mouse_move(-100,-100);
        // PS/2 packets cannot carry a whole-screen relative displacement.
        // Move in bounded steps; VirtIO also accepts these same events.
        while(x||y){int dx=x>100?100:x,dy=y>100?100:y;mouse_move(dx,dy);x-=dx;y-=dy;}
        mouse_click();
    }
    void login(bool first,bool configure_factor=false) {
        wait(first ? "AUTH PROMPT: New username" : "AUTH PROMPT: Username:");
        command("demo", first ? "New password (12+ characters)" : "AUTH PROMPT: Password:");
        if (first) {
            command("ordinarytest491", "Confirm new password");
            command("ordinarytest491", "Set a separate password for root");
            command("rootadmintest785", "Confirm new password");
            command("rootadmintest785", "Accounts created. Signed in as the ordinary user.");
            if(!std::getenv("MNOS_TEST_LITE")) {
                if(configure_factor) {command("y","Enter your password to bind an authenticator");return;}
                command("n", "Password-only setup complete.");
            }
        } else
            command("ordinarytest491", "Signed in as an ordinary user.");
        wait("DESKTOP READY: original native GUI");
    }
};
static void select_native_file(VM &vm,const std::string &path) {
    // Use the public keyboard path, without assuming on-disk B-tree order.
    auto mark=vm.output.size();vm.key("ctrl-l");
    vm.wait("FILES: folder ",mark);
    for(unsigned row=0;row<64;row++) {
        mark=vm.output.size();vm.key("down");vm.wait("FILES: selected ",mark,15);
        const auto selected=vm.output.find("FILES: selected ",mark);
        vm.wait("\n",selected,15);
        if(vm.output.find("FILES: selected "+path+"\n",mark)!=std::string::npos)return;
    }
    throw std::runtime_error("Native file not found in current directory: "+path);
}
static void native_workspace(VM &vm,const fs::path &build,const std::string &arch) {
    const std::string home="/disk/home/demo", folder=home+"/workspace";
    vm.send("mkdir "+folder+"\n");
    vm.command("write \""+folder+"/source note.txt\" original-data","OUT: written and flushed");
    vm.send("mkdir "+folder+"/archive\n");
    auto mark=vm.send(std::string(1,(char)0x82));vm.wait("UI: page 1",mark);
    select_native_file(vm,folder);
    mark=vm.send("\n");vm.wait("FILES: folder "+folder+"\n",mark);
    select_native_file(vm,folder+"/source note.txt");
    mark=vm.send("\n");vm.wait("EDITOR: opened "+folder+"/source note.txt",mark);
    // Keep the text and focus change on the same ordered UART path. A PS/2
    // F2 can otherwise overtake the last 'd' and open a Files folder dialog.
    mark=vm.send("-edited"+std::string(1,(char)0x82));vm.wait("UI: page 1",mark);
    select_native_file(vm,folder+"/source note.txt");
    mark=vm.send("rrenamed note.txt\n");vm.wait("FILES: renamed "+folder+"/renamed note.txt",mark);
    vm.page_key("f3",2);mark=vm.send(std::string(1,'\x13'));
    vm.wait("EDITOR: saved "+folder+"/renamed note.txt",mark);
    vm.page_key("f2",1);select_native_file(vm,folder+"/renamed note.txt");
    vm.send(std::string(1,'\x03'));mark=vm.send(std::string(1,'\x16')+"copy note.txt\n");
    vm.wait("FILES: copied "+folder+"/copy note.txt",mark);
    select_native_file(vm,folder+"/copy note.txt");
    mark=vm.send(std::string(1,'\x18'));vm.wait("FILES: cut "+folder+"/copy note.txt\n",mark);
    select_native_file(vm,folder+"/archive");
    mark=vm.send("\n");vm.wait("FILES: folder "+folder+"/archive\n",mark);
    mark=vm.send(std::string(1,'\x16')+"\n");vm.wait("FILES: moved "+folder+"/archive/copy note.txt",mark);
    vm.screenshot(build/(arch+"-workspace-files.ppm"));
    vm.page_key("f5",4);
    vm.command("cat \""+folder+"/renamed note.txt\"","OUT: original-data-edited");
    vm.command("cat \""+folder+"/archive/copy note.txt\"","OUT: original-data-edited");
    vm.command("stat \""+folder+"/source note.txt\"","OUT: not found");
    vm.command("stat \""+folder+"/copy note.txt\"","OUT: not found");
    // A saved editor must not recreate a path that was moved from the shell.
    vm.send("mv \""+folder+"/renamed note.txt\" \""+folder+"/external note.txt\"\n");
    vm.command("cat \""+folder+"/external note.txt\"","OUT: original-data-edited");
    vm.page_key("f3",2);mark=vm.send(std::string(1,'\x13'));
    vm.wait("DESKTOP: The original file moved or changed. Save this document under a new name.",mark);
    vm.send("recovered note.txt\n");
    vm.wait("EDITOR: saved "+folder+"/archive/recovered note.txt",mark);
    vm.page_key("f5",4);
    vm.command("stat \""+folder+"/renamed note.txt\"","OUT: not found");
    vm.command("cat \""+folder+"/archive/recovered note.txt\"","OUT: original-data-edited");
    vm.send("mkdir "+folder+"/pages\n");
    for(unsigned i=0;i<65;i++)
        vm.command("write "+folder+"/pages/f"+std::to_string(i)+" PAGE-"+std::to_string(i),"OUT: written and flushed");
    vm.page_key("f2",1);mark=vm.send("\b");vm.wait("FILES: folder "+folder+"\n",mark);
    select_native_file(vm,folder+"/pages");mark=vm.send("\n");vm.wait("FILES: folder "+folder+"/pages\n",mark);
    mark=vm.send("]");vm.wait("FILES: page 2\n",mark);
    mark=vm.output.size();vm.key("down");vm.wait("FILES: selected ",mark);
    const auto name_start=vm.output.find("FILES: selected ",mark)+16;
    vm.wait("\n",name_start,15);
    const auto name_end=vm.output.find('\n',name_start);
    require(name_end!=std::string::npos,"Selected file diagnostic must be complete");
    const auto last_path=vm.output.substr(name_start,name_end-name_start);
    require(last_path.rfind(folder+"/pages/f",0)==0,"Second page must select the real 65th entry");
    const auto suffix=last_path.substr((folder+"/pages/f").size());
    require(!suffix.empty()&&std::all_of(suffix.begin(),suffix.end(),[](char c){return c>='0'&&c<='9';}),
            "Second-page filename must identify its exact content");
    vm.screenshot(build/(arch+"-workspace-page2.ppm"));
    mark=vm.send("\n");vm.wait("EDITOR: opened "+last_path,mark);
    vm.page_key("f5",4);vm.command("cat "+last_path,"OUT: PAGE-"+suffix+"\n");
    std::cout<<"NATIVE WORKSPACE PASS "<<arch<<": GUI rename/copy/move, editor identity, quoted paths and second-page access"<<std::endl;
}
int main(int argc, char **argv) {
    try {
        require(argc == 3, "usage: desktop-vm BUILD/DESKTOP amd64|arm64");
        auto build = fs::canonical(argv[1]);
        std::string arch = argv[2];
        require(arch == "amd64" || arch == "arm64", "arch");
        char tmp[] = "/tmp/mnos-desktop-XXXXXX";
        require(mkdtemp(tmp), "mkdtemp");
        fs::path work = tmp;
        std::ofstream(work / "disk.img").close();
        fs::resize_file(work / "disk.img", std::getenv("MNOS_TEST_LINUX_GUEST") ? (16ULL << 30) : (256ULL << 20));
        {
            VM vm(build, work, arch, 0, {}, {}, std::getenv("MNOS_TEST_USB_INSTALL") != nullptr);
            vm.wait("INSTALLER READY");
            vm.screenshot(build / (arch + "-installer.ppm"));
            vm.wait("INSTALLER READY", vm.send("r"));
            auto m = vm.send("\r");
            vm.wait("INSTALL CONFIRM", m);
            vm.wait("INSTALL REFUSED", vm.send("no\r"), 15);
            vm.wait("INSTALL REFUSED", vm.send("\b\bERASEX\r"), 15);
            m = vm.send("\033");
            vm.wait("INSTALL CANCELLED", m);
            require(vm.output.find("INSTALL BOOT:") == std::string::npos,
                    "cancelled operation reached firmware registration");
            std::ifstream empty(work / "disk.img", std::ios::binary);
            char block[65536];
            while (empty.read(block, sizeof block) || empty.gcount()) {
                require(std::all_of(block,block+empty.gcount(),[](char c){return c==0;}),
                        "cancelled install modified disk");
            }
            m = vm.send("\r");
            vm.wait("INSTALL CONFIRM", m);
            m = vm.send("ERASE\r");
            vm.wait("INSTALL PASS", m);
            // Only the AMD64 fixture uses persistent variable storage here.
            // tests/secure_boot.cpp also covers persistent AAVMF variables.
            if (arch == "amd64")
                require(vm.output.find("INSTALL BOOT: mnOS first, verified.", m)
                        != std::string::npos, "UEFI boot option not verified");
            vm.screenshot(build / (arch + "-installed.ppm"));
        }
        {
            VM vm(build, work, arch, 1);
            vm.wait("FILESYSTEM: installed GPT / MNFS partition found");
            vm.login(true);
            vm.screenshot(build / (arch + "-desktop.ppm"));
            auto m = vm.output.size();
            vm.key("f3");
            vm.wait("UI: page 2", m);
            vm.send("A first save must retain the untitled document.");
            // Keep text and its save shortcut on the same ordered input
            // channel. A PS/2 Ctrl-S can overtake the last UART character
            // under TCG and put that character into the filename dialog.
            vm.send(std::string(1, '\x13'));
            m = vm.send("untitled.txt\n");
            vm.wait("EDITOR: saved /disk/home/demo/untitled.txt", m);
            m = vm.output.size();
            vm.key("f2");
            vm.wait("UI: page 1", m);
            vm.send("n");
            vm.send("hello.txt\n");
            vm.wait("UI: page 2", m);
            vm.send("Hello from the original mnOS desktop.\nSaved by the native editor.\n\n"
                    "Letters stay together. Spaces belong between words.\n"
                    "The terminal uses a monospace font.\n\nTask\tState\nFont\tReady\nIcons\tReady");
            /* Place the caret with the real pointer, then exercise real arrow
             * and backspace keys. Verify the resulting bytes below and on reboot. */
            std::ifstream screen(build / (arch + "-desktop.ppm"));
            std::string magic;
            int screen_width = 0, screen_height = 0;
            screen >> magic >> screen_width >> screen_height;
            require(magic == "P6" && screen_width >= 800 && screen_height >= 600, "screen size");
            if (arch == "arm64") {
                vm.arm_pointer_burst(screen_height);
                std::cout << "ARM POINTER PASS arm64: burst movement and launcher click" << std::endl;
            }
            int text_left = (screen_width > 1100 ? (screen_width - 900) / 2 : 144) + 24 + 32;
            for (unsigned i = 0; i < 20; i++) vm.mouse_move(-100, -100);
            vm.mouse_move(text_left + 1, 225);
            vm.mouse_click();
            /* Keep this edit on one ordered keyboard channel. Serial input
             * can still be queued when a PS/2 arrow arrives on the x86 host. */
            for(const char *key:{"shift-n","o","t","e","shift-semicolon","spc"})vm.key(key);
            vm.key("left");
            vm.key("backspace");
            vm.key("shift-semicolon");
            vm.key("right");
            m = vm.output.size();
            vm.key("ctrl-s");
            vm.wait("EDITOR: saved /disk/home/demo/hello.txt", m);
            vm.screenshot(build / (arch + "-editor.ppm"));
            m = vm.send(std::string(1, (char)0x87));
            vm.wait("UI: page 6", m);
            vm.send("w");
            m = vm.send("s");
            vm.wait("SETTINGS: saved", m);
            m = vm.send("h");
            vm.wait("UI: page 4", m);
            vm.wait("report.mnos@proton.me", m);
            vm.command("support -cn", "如遇 Bug 或硬件兼容性问题");
            vm.screenshot(build / (arch + "-support.ppm"));
            m = vm.send(std::string(1, (char)0x85));
            vm.wait("UI: page 4", m);
            vm.command("cat /disk/home/demo/hello.txt", "Saved by the native editor.");
            vm.wait("Note: Hello from the original mnOS desktop.");
            vm.command("cat /disk/home/demo/untitled.txt", "A first save must retain the untitled document.");
            vm.command("exec /ram/bin/hello",
                       "HELLO: native user ELF; initialized data and BSS OK");
            vm.command("help -cn", "/ram 临时；/disk 持久。F7 打开显示设置。");
            vm.screenshot(build / (arch + "-terminal.ppm"));
            vm.command("kernel help -cn display", "kernel display 1600x900");
            vm.command("kernel fonts", "Supported Unicode scalars: 49776");
            vm.command("kernel unicode", "Symbols:");
            vm.screenshot(build / (arch + "-unicode.ppm"));
            vm.command("kernel disk status", "/disk writable");
            vm.command("kernel disk lock", "Permission denied: root required");
            vm.command("kernel display invalid", "Invalid display object");
            vm.command("kernel wallpaper 9", "Unknown instruction or invalid object");
            vm.command("kernel snapshot save /disk/invalid", "Volume must be /ram or /disk");
            m=vm.send("ker\tsec\t\n");
            vm.wait("OUT: Stack protector: randomized, read-only",m);
            vm.wait("OUT: Secure Boot: unverified boot path",m);
            vm.wait("Session privilege: ordinary user",m);
            // A real keyboard starts both lines. Finishing them on the UART
            // must not cause either the input or the MNFS result to be mirrored.
            m=vm.output.size();
            vm.key("w");
            vm.send("rite /ram/home/demo/local local-only-sample\n");
            // PS/2 or VirtIO input and the UART have independent queues. Wait
            // for a public command to finish before starting the next line,
            // otherwise its first keystroke can land before the previous LF.
            vm.command("whoami","CONSOLE: whoami\n");
            vm.key("c");
            vm.send("at /ram/home/demo/local\n");
            vm.command("whoami","CONSOLE: whoami\n");
            require(vm.output.find("local-only-sample",m)==std::string::npos &&
                    vm.output.find("/ram/home/demo/local",m)==std::string::npos,
                    "Local keyboard input or synchronous file output reached serial");
            vm.command("cat /ram/home/demo/local","OUT: local-only-sample\n");
            vm.command("clear","CONSOLE: clear");
            std::cout<<"NATIVE CONSOLE PRIVACY PASS "<<arch<<std::endl;
            vm.command("kernel tools", "No native network stack, APT");
            native_workspace(vm,build,arch);
            if(arch=="amd64" && std::getenv("MNOS_TEST_SLOW_ATA")) {
                // Delayed completions must not become false disk failures.
                // Throttle only writes so boot and metadata reads stay fast.
                vm.qmp_command("{\"execute\":\"block_set_io_throttle\",\"arguments\":{\"device\":\"systemdisk\",\"bps\":0,\"bps_rd\":0,\"bps_wr\":0,\"iops\":0,\"iops_rd\":0,\"iops_wr\":1}}");
                vm.command("write /disk/home/demo/ata-latency.txt delayed-completion", "OUT: written and flushed", 120);
                vm.qmp_command("{\"execute\":\"block_set_io_throttle\",\"arguments\":{\"device\":\"systemdisk\",\"bps\":0,\"bps_rd\":0,\"bps_wr\":0,\"iops\":0,\"iops_rd\":0,\"iops_wr\":0}}");
                vm.command("cat /disk/home/demo/ata-latency.txt", "OUT: delayed-completion");
                std::cout<<"ATA DELAYED COMPLETION PASS "<<arch<<std::endl;
            }
            if (!std::getenv("MNOS_TEST_LINUX_GUEST")) {
                const auto start = vm.output.size();
                const std::string missing = "Linux apps are not included in this image.";
                vm.command("system guest", missing);
                vm.command("tools linux", missing);
                vm.command("linux open applications", missing);
                vm.command("linux convert ./example.deb", missing);
                vm.click_at(60,18);
                vm.wait("DESKTOP: launcher opened by pointer", start);
                vm.send("linux\n");
                vm.screenshot(build / (arch + "-native-only-search.ppm"));
                vm.send("\033");
                vm.page_key("f7",6);
                vm.key("l");
                vm.screenshot(build / (arch + "-native-only-settings.ppm"));
                vm.page_key("f5",4);
                vm.command("linux status", missing);
                require(vm.output.find("LINUX SIMULATION: confirmation requested", start) == std::string::npos &&
                        vm.output.find("LINUX GUEST: start", start) == std::string::npos &&
                        vm.output.find("UI: page 7", start) == std::string::npos,
                        "guest-free ISO offered an unavailable action");
                std::cout << "NATIVE ONLY PASS " << arch << ": status, app search, settings and DEB request" << std::endl;
            } else {
                vm.command("linux status","Stopped / guest RAM cleared");
                require(vm.output.find("LINUX GUEST: start")==std::string::npos,"guest started without consent");
                vm.click_at(60,18);
                auto request=vm.send("linux\n");
                vm.wait("LINUX SIMULATION: confirmation requested",request);
                vm.screenshot(build/(arch+"-linux-guest-consent.ppm"));
                vm.click_at((screen_width-650)/2+460,(screen_height-280)/2+227);
                vm.wait("LINUX SIMULATION: cancelled",request);
                require(vm.output.find("LINUX GUEST: start")==std::string::npos,"cancel booted a guest");
                vm.page_key("f5",4);
                vm.command("linux memory 1024","Guest RAM limit set.");
                vm.command("linux open system","LINUX SIMULATION: confirmation requested");
                auto enabled=vm.output.size();
                vm.key("ret");
                vm.wait("LINUX GUEST: start",enabled);
                vm.wait("Linux Ethernet device ready",enabled);
                vm.wait("LINUX SIMULATION: app sent to guest shell",enabled);
                vm.wait("Swap:",enabled);
                vm.wait("linux-guest# ",vm.output.find("Swap:",enabled));
                vm.guest_command("test \"$(cat /sys/block/mnos1/queue/max_hw_sectors_kb)\" = 128 && echo MNOS_BULK_IO_PASS", "\r\nMNOS_BULK_IO_PASS\r\n");
                std::cout<<"LINUX BOOT PASS "<<arch<<": private disk mounted, 128 KiB transport negotiated"<<std::endl;
                // Fail before starting X11 if the packaged init omitted a
                // GUI prerequisite. A missing mount is not slow startup.
                vm.guest_command("if grep -q ' /dev/shm tmpfs ' /proc/mounts && test -w /dev/shm; then echo MNOS_SHARED_MEMORY_PASS; else echo MNOS_TEST_FAILURE_shared_memory; fi","\r\nMNOS_SHARED_MEMORY_PASS\r\n");
                vm.guest_command("uname -s", "\r\nLinux\r\n");
                vm.guest_command("dpkg --print-architecture", "\r\nriscv64\r\n");
                vm.guest_command("printf abc | sha256sum", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  -");
                vm.guest_command("test ! -e /disk && printf '%s%s\\n' NO_HOST_ DISK", "\r\nNO_HOST_DISK\r\n");
                // Large page-cache bios must split at the negotiated limit.
                // A checksum before reboot alone can just read cached data;
                // check this binary again after Linux powers off and boots.
                vm.guest_command("dd if=/dev/urandom of=/root/bulk-check bs=1M count=1 status=none && sha256sum /root/bulk-check > /root/bulk-check.sha256 && sync && echo MNOS_BULK_WRITE_PASS", "\r\nMNOS_BULK_WRITE_PASS\r\n");
                if(const char *proxy=std::getenv("MNOS_TEST_PROXY")) {
                    std::string p=proxy;
                    require(p.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:/.-")==std::string::npos,"test proxy URL");
                    vm.guest_command("export http_proxy="+p+"; echo MNOS_PROXY_READY","\r\nMNOS_PROXY_READY\r\n");
                }
                vm.command("printf '%s\\n' PERSISTED > /root/native-test; echo saved", "\r\nsaved\r\n");
                vm.page_key("f5",4);
                auto desktop=vm.output.size();
                vm.command("linux open desktop","UI: page 7");
                vm.wait("LINUX SIMULATION: app sent to guest shell",desktop);
                vm.wait("linux-guest# ", vm.output.find("LINUX SIMULATION: app sent to guest shell",desktop));
                vm.page_key("f5",4);
                vm.command("linux send for i in $(seq 1 120); do DISPLAY=:0 xsetroot -solid '#248b42' 2>/dev/null && { echo MNOS_X11_PASS; break; }; sleep 5; done","\r\nMNOS_X11_PASS\r\n");
                // Xorg accepting connections does not mean xterm has mapped
                // its window or started its shell. Do not type into the root
                // window while fonts and X clients are still initializing.
                vm.command("linux send for i in $(seq 1 300); do p=$(pgrep -x xterm); test -n \"$p\" && pgrep -P \"$p\" -x bash >/dev/null && { echo MNOS_XTERM_PASS; break; }; sleep 5; done","\r\nMNOS_XTERM_PASS\r\n");
                vm.command("linux send DISPLAY=:0 xsetroot -solid '#248b42'; echo MNOS_FRAME_READY", "\r\nMNOS_FRAME_READY\r\n");
                vm.command("linux resume","UI: page 7");
                // Move into the xterm client, then deliver real host keys through
                // mnOS -> SBI evdev -> Xorg -> the guest shell.
                int ww=screen_width>1100?900:screen_width-176;
                int wh=screen_height>740?590:screen_height-104;
                int area=wh-207,dw=ww-40,dh=dw*768/1024;
                if(dh>area){dh=area;dw=dh*1024/768;}
                int sx=(screen_width>1100?(screen_width-ww)/2:144)+12+20+(ww-40-dw)/2;
                int sy=74+52+115+(area-dh)/2;
                vm.click_at(sx+dw/2,sy+dh/3);
                for(const char *key:{"t","o","u","c","h","spc","slash","r","o","o","t","slash","g","u","i","i","n","p","u","t","ret"})vm.key(key);
                vm.page_key("f5",4);
                vm.command("linux send for i in $(seq 1 120); do test -f /root/guiinput && { echo MNOS_GUI_INPUT_PASS; break; }; sleep 1; done","\r\nMNOS_GUI_INPUT_PASS\r\n");
                vm.command("linux resume","UI: page 7");
                vm.screenshot(build/(arch+"-linux-guest-gui.ppm"));
                require_guest_frame(build/(arch+"-linux-guest-gui.ppm"),sx,sy,dw,dh);
                std::cout<<"LINUX GUI INPUT PASS "<<arch<<std::endl;
                vm.page_key("f5",4);
                // Inspect actual mapped windows, not just a launcher process.
                // This also exercises GTK, dynamically discovered desktop files
                // and a full browser without disabling its sandbox.
                vm.command("linux send mnos-gui list > /root/gui-apps; grep -q firefox-esr.desktop /root/gui-apps && echo MNOS_GUI_DISCOVERY_PASS","\r\nMNOS_GUI_DISCOVERY_PASS\r\n",600);
                // One X11 client waits in-process. Repeated dynamic linking of
                // xdotool on an interpreted CPU competes with the real app.
                // A prompt from the previous command can still be in transit.
                // Wait for an executed, unique marker before sending the next
                // definition so the bounded native input queue has drained.
                vm.command("linux send gui_diag() { DISPLAY=:0 xdotool search --onlyvisible --name . getwindowname %@; ps -eo pid,comm,stat,time; head -5 /proc/meminfo; tail -30 /run/mnos-gui/session.log; }; echo MNOS_DIAG_READY","\r\nMNOS_DIAG_READY\r\n");
                vm.command("linux send wait_gui() { DISPLAY=:0 mnos-window-wait \"$1\" \"${2:-1700}\" && echo MNOS_WINDOW_PASS || { gui_diag; echo MNOS_TEST_FAILURE_window; }; }; echo MNOS_WAITER_READY","\r\nMNOS_WAITER_READY\r\n");
                vm.command("linux open applications","LINUX SIMULATION: app sent to guest shell");
                vm.page_key("f5",4);
                vm.command("linux send DISPLAY=:0 mnos-window-wait 'mnOS Linux applications' 1700 --painted && echo MNOS_APP_PAINT_PASS || { gui_diag; echo MNOS_TEST_FAILURE_paint; }","\r\nMNOS_APP_PAINT_PASS\r\n",1800);
                vm.command("linux resume","UI: page 7");
                const auto apps_frame=build/(arch+"-linux-guest-applications.ppm");
                const auto apps_deadline=Clock::now()+180s;
                for(;;) {
                    vm.screenshot(apps_frame);
                    if(guest_frame_changed(build/(arch+"-linux-guest-gui.ppm"),apps_frame,sx,sy,dw,dh))break;
                    require(Clock::now()<apps_deadline,"painted application center did not reach the native framebuffer");
                    vm.poll_serial();std::this_thread::sleep_for(1s);
                }
                std::cout<<"LINUX APPLICATION CENTER PAINT PASS "<<arch<<std::endl;
                vm.page_key("f5",4);
                vm.command("linux open org.xfce.mousepad.desktop","LINUX SIMULATION: app sent to guest shell");
                vm.page_key("f5",4);
                vm.command("linux send wait_gui Mousepad","\r\nMNOS_WINDOW_PASS\r\n",1800);
                std::cout<<"LINUX DESKTOP ID LAUNCH PASS "<<arch<<std::endl;
                vm.command("linux send printf '%s\\n' '<!doctype html><title>mnOS browser verification</title><h1>Linux GUI on mnOS</h1><canvas id=\"p\" width=\"400\" height=\"140\"></canvas>' > /root/browser.html; echo MNOS_HTML_READY","\r\nMNOS_HTML_READY\r\n");
                vm.command("linux send printf '%s\\n' '<script>let c=document.getElementById(\"p\").getContext(\"2d\");c.fillStyle=\"#e34397\";c.fillRect(0,0,200,140);c.fillStyle=\"#59d6ea\";c.fillRect(200,0,200,140);</script>' >> /root/browser.html; echo MNOS_JS_READY","\r\nMNOS_JS_READY\r\n");
                // The prior ARM64/TCG pass needed 13.35 billion instructions
                // and 54 minutes of interpreter time for cold Firefox startup.
                // After a security update, a run about 3% slower exhausted the
                // old 3500-second limit with Firefox runnable and no disk errors.
                // Keep a finite margin; still require the real mapped window
                // and its JavaScript canvas, with no browser security downgrade.
                auto browser_started=Clock::now();
                std::cout<<"Firefox cold startup started "<<arch<<std::endl;
                vm.command("linux send mnos-gui run firefox-esr --no-remote file:///root/browser.html && wait_gui Firefox 4500","\r\nMNOS_WINDOW_PASS\r\n",4600);
                std::cout<<"Firefox window elapsed seconds "<<std::chrono::duration_cast<std::chrono::seconds>(Clock::now()-browser_started).count()<<std::endl;
                vm.command("linux resume","UI: page 7");
                auto browser_frame=build/(arch+"-linux-guest-firefox.ppm");
                auto render_deadline=Clock::now()+3600s;
                for(;;) {
                    vm.screenshot(browser_frame);
                    if(browser_rendered(browser_frame,sx,sy,dw,dh))break;
                    require(Clock::now()<render_deadline,"Firefox did not render the offline JavaScript canvas");
                    vm.poll_serial();std::this_thread::sleep_for(3s);
                }
                std::cout<<"Firefox startup and rendering elapsed seconds "<<std::chrono::duration_cast<std::chrono::seconds>(Clock::now()-browser_started).count()<<std::endl;
                std::cout<<"LINUX APPLICATIONS PASS "<<arch<<": real GTK application center, installed desktop entry, Mousepad and Firefox JavaScript canvas\n";
                vm.page_key("f5",4);
                vm.command("linux send pkill -TERM firefox-esr; pkill -TERM mousepad; mnos-gui hide; echo MNOS_GUI_CLOSED","\r\nMNOS_GUI_CLOSED\r\n");
                // Installed files are not proof that programs execute on the
                // original RV64 interpreter. Exercise real offline workloads.
                std::cout<<"LINUX TOOLKIT started "<<arch<<std::endl;
                vm.command("linux send mnos-tools check > /root/toolkit-check && echo MNOS_TOOLKIT_INVENTORY_PASS","\r\nMNOS_TOOLKIT_INVENTORY_PASS\r\n",600);
                vm.command("linux send printf '%s\\n' '#include <cstdio>' 'int main(){volatile int n=7;std::printf(\"MNOS_CPP_RESULT=%d\\n\",n*6);return 0;}' > /root/tool-probe.cpp; echo MNOS_CPP_SOURCE_READY","\r\nMNOS_CPP_SOURCE_READY\r\n");
                vm.command("linux send g++ -g -O0 /root/tool-probe.cpp -o /root/tool-probe && /root/tool-probe","\r\nMNOS_CPP_RESULT=42\r\n",1800);
                vm.command("linux send DEBUGINFOD_URLS= gdb -nx -nh -batch -ex 'set debuginfod enabled off' -ex 'break main' -ex run -ex continue /root/tool-probe > /root/gdb-check 2>&1 && echo MNOS_GDB_EXIT_PASS","\r\nMNOS_GDB_EXIT_PASS\r\n",1800);
                vm.command("linux send grep -q 'Breakpoint 1,' /root/gdb-check && grep -q MNOS_CPP_RESULT=42 /root/gdb-check && echo MNOS_GDB_PASS","\r\nMNOS_GDB_PASS\r\n");
                vm.command("linux send strace -o /root/trace-check /root/tool-probe && grep -q 'write(1,' /root/trace-check && echo MNOS_STRACE_PASS","\r\nMNOS_STRACE_PASS\r\n",600);
                vm.command("linux send socat TCP4-LISTEN:18080,bind=127.0.0.1,reuseaddr,fork EXEC:/bin/cat > /root/socat-check 2>&1 & echo $! > /root/socat.pid; echo MNOS_LOOPBACK_START","\r\nMNOS_LOOPBACK_START\r\n");
                vm.command("linux send for i in $(seq 1 60); do ss -lnt | grep -q '127.0.0.1:18080' && { echo MNOS_LOOPBACK_READY; break; }; sleep 1; done","\r\nMNOS_LOOPBACK_READY\r\n",180);
                vm.command("linux send nmap -sT -Pn -n --host-timeout 120s -p 18080 127.0.0.1 > /root/nmap-check && grep -Eq '^18080/tcp +open' /root/nmap-check && echo MNOS_NMAP_PASS","\r\nMNOS_NMAP_PASS\r\n",300);
                vm.command("linux send kill $(cat /root/socat.pid); mnos-gui show network && mnos-gui open mnos-tool-nmap.desktop && wait_gui 'mnOS tools - Nmap'","\r\nMNOS_WINDOW_PASS\r\n",1800);
                vm.command("linux resume","UI: page 7");
                vm.screenshot(build/(arch+"-linux-guest-toolkit.ppm"));
                vm.page_key("f5",4);
                vm.command("linux send DISPLAY=:0 xdotool search --name '^mnOS tools - Nmap$' windowclose; mnos-gui hide; echo MNOS_TOOLS_CLOSED","\r\nMNOS_TOOLS_CLOSED\r\n");
                std::cout<<"LINUX TOOLKIT PASS "<<arch<<": installed tools, compiled C++, GDB breakpoint, strace, loopback Nmap and graphical tool help"<<std::endl;
                // Check the bundled offline GUI before the network-dependent
                // package test. Full Debian index parsing takes billions of
                // interpreted instructions under an outer QEMU TCG instance.
                // Keep a bounded longer deadline only for package operations;
                // record the elapsed time rather than treating it as fast.
                constexpr unsigned apt_timeout_seconds=3600;
                auto apt_started=Clock::now();
                std::cout<<"APT update started "<<arch<<std::endl;
                vm.command("linux send export DEBIAN_FRONTEND=noninteractive; apt-get -q -o APT::Update::Error-Mode=any update && echo MNOS_APT_UPDATE_PASS", "\r\nMNOS_APT_UPDATE_PASS\r\n",apt_timeout_seconds);
                vm.wait("linux-guest# ", vm.output.rfind("MNOS_APT_UPDATE_PASS"));
                std::cout<<"APT update elapsed seconds "<<std::chrono::duration_cast<std::chrono::seconds>(Clock::now()-apt_started).count()<<std::endl;
                apt_started=Clock::now();
                std::cout<<"APT install started "<<arch<<std::endl;
                vm.command("linux send printf 'y\\n' | mnos-convert apt x11-utils && echo MNOS_APT_INSTALL_PASS", "\r\nMNOS_APT_INSTALL_PASS\r\n",apt_timeout_seconds);
                vm.wait("linux-guest# ", vm.output.rfind("MNOS_APT_INSTALL_PASS"));
                std::cout<<"APT install elapsed seconds "<<std::chrono::duration_cast<std::chrono::seconds>(Clock::now()-apt_started).count()<<std::endl;
                vm.command("linux send DISPLAY=:0 xdpyinfo > /root/x11-info && echo MNOS_INSTALLED_X11_PASS","\r\nMNOS_INSTALLED_X11_PASS\r\n");
                // Build an actual Debian archive inside the interpreted guest.
                // Its executable was compiled and executed above, not replaced
                // by a host fixture or a repackaged incompatible binary.
                vm.command("linux send mkdir -p /root/import-probe/DEBIAN /root/import-probe/usr/bin /root/import-probe/usr/share/applications && cp /root/tool-probe /root/import-probe/usr/bin/mnos-import-probe && echo MNOS_IMPORT_FILES_READY","\r\nMNOS_IMPORT_FILES_READY\r\n");
                vm.command("linux send printf '%s\\n' 'Package: mnos-import-probe' 'Version: 1.0' 'Architecture: riscv64' > /root/import-probe/DEBIAN/control && echo MNOS_IMPORT_CONTROL_BASE","\r\nMNOS_IMPORT_CONTROL_BASE\r\n");
                vm.command("linux send printf '%s\\n' 'Maintainer: mnOS tests <test@example.invalid>' 'Depends: libc6, xterm' 'Description: Linux import test' >> /root/import-probe/DEBIAN/control && echo MNOS_IMPORT_CONTROL_READY","\r\nMNOS_IMPORT_CONTROL_READY\r\n");
                // A held xterm can remain mapped after its command fails. This
                // test-only package launcher records success only after the
                // installed, guest-compiled executable actually returns zero.
                vm.command("linux send printf '%s\\n' '#!/bin/sh' '/usr/bin/mnos-import-probe && echo MNOS_IMPORT_GUI_EXECUTED > /root/import-gui-result' > /root/import-probe/usr/bin/mnos-import-launch && echo MNOS_IMPORT_LAUNCHER_WRITTEN","\r\nMNOS_IMPORT_LAUNCHER_WRITTEN\r\n");
                vm.command("linux send chmod 755 /root/import-probe/usr/bin/mnos-import-launch && echo MNOS_IMPORT_LAUNCHER_READY","\r\nMNOS_IMPORT_LAUNCHER_READY\r\n");
                vm.command("linux send printf '%s\\n' '[Desktop Entry]' 'Type=Application' 'Name=mnOS imported package' > /root/import-probe/usr/share/applications/mnos-import-probe.desktop && echo MNOS_IMPORT_DESKTOP_BASE","\r\nMNOS_IMPORT_DESKTOP_BASE\r\n");
                vm.command("linux send printf '%s\\n' 'Exec=xterm -hold -title mnOS-import-probe -e /usr/bin/mnos-import-launch' 'Terminal=false' 'Categories=Utility;' >> /root/import-probe/usr/share/applications/mnos-import-probe.desktop && echo MNOS_IMPORT_DESKTOP_READY","\r\nMNOS_IMPORT_DESKTOP_READY\r\n");
                vm.command("linux send dpkg-deb --build --root-owner-group /root/import-probe /root/import-probe.deb && echo MNOS_IMPORT_ARCHIVE_READY","\r\nMNOS_IMPORT_ARCHIVE_READY\r\n",600);
                vm.wait("linux-guest# ",vm.output.rfind("MNOS_IMPORT_ARCHIVE_READY"));
                const auto inspection=vm.output.size();
                vm.command("linux inspect /root/import-probe.deb","LINUX SIMULATION: app sent to guest shell");
                vm.wait("\r\nMNOS-CONVERT INSPECT PASS\r\n",inspection,600);
                vm.wait("linux-guest# ",vm.output.rfind("MNOS-CONVERT INSPECT PASS"));
                vm.page_key("f5",4);
                // Local archives still resolve the full package database and
                // run maintainer triggers. ARM64 TCG reached desktop-file-utils
                // triggers at the former 1800-second cutoff; keep the same
                // finite budget as the repository APT transaction above.
                const auto import_started=Clock::now();
                std::cout<<"Local DEB import started "<<arch<<std::endl;
                try {
                    vm.command("linux send printf 'y\\ny\\n' | mnos-convert install /root/import-probe.deb && echo MNOS_DEB_IMPORT_PASS || echo MNOS_TEST_FAILURE_deb_import",
                               "\r\nMNOS_DEB_IMPORT_PASS\r\n",apt_timeout_seconds);
                } catch(...) {
                    std::cerr<<"Local DEB import failed after seconds "<<std::chrono::duration_cast<std::chrono::seconds>(Clock::now()-import_started).count()<<std::endl;
                    throw;
                }
                std::cout<<"Local DEB import elapsed seconds "<<std::chrono::duration_cast<std::chrono::seconds>(Clock::now()-import_started).count()<<std::endl;
                const auto imported=vm.output.size();
                vm.command("linux send /usr/bin/mnos-import-probe && mnos-convert apps mnos-import-probe > /root/import-apps && grep -Fxq mnos-import-probe.desktop /root/import-apps && echo MNOS_IMPORTED_APP_READY","\r\nMNOS_CPP_RESULT=42\r\n",180);
                vm.wait("\r\nMNOS_IMPORTED_APP_READY\r\n",imported,180);
                vm.command("linux send rm -f /root/import-gui-result && echo MNOS_IMPORT_GUI_RESET","\r\nMNOS_IMPORT_GUI_RESET\r\n");
                vm.command("linux open mnos-import-probe.desktop","LINUX SIMULATION: app sent to guest shell");
                vm.page_key("f5",4);
                vm.command("linux send wait_gui mnOS-import-probe","\r\nMNOS_WINDOW_PASS\r\n",600);
                vm.command("linux send for i in $(seq 1 120); do grep -Fxq MNOS_IMPORT_GUI_EXECUTED /root/import-gui-result 2>/dev/null && { echo MNOS_IMPORT_GUI_EXEC_PASS; break; }; sleep 1; done","\r\nMNOS_IMPORT_GUI_EXEC_PASS\r\n",600);
                vm.command("linux resume","UI: page 7");
                vm.screenshot(build/(arch+"-linux-guest-import.ppm"));
                vm.page_key("f5",4);
                vm.command("linux send DISPLAY=:0 xdotool search --name '^mnOS-import-probe$' windowclose && echo MNOS_IMPORT_WINDOW_CLOSED","\r\nMNOS_IMPORT_WINDOW_CLOSED\r\n");
                std::cout<<"LINUX PACKAGE BRIDGE PASS "<<arch<<": APT transaction, DEB inspection/import, installed binary and desktop launch"<<std::endl;
                vm.command("linux stats","Counters cover this guest session");
                vm.command("linux pause","Paused / guest RAM retained");
                vm.command("system memory","Free physical pages");
                vm.command("linux resume","UI: page 7");
                vm.page_key("f5",4);
                vm.command("linux send poweroff","LINUX GUEST: stopped");
                vm.command("linux start","LINUX SIMULATION: confirmation requested");
                vm.key("ret");
                auto reboot=vm.output.size();vm.wait("linux-guest# ",reboot);
                vm.guest_command("sha256sum -c /root/bulk-check.sha256 && echo MNOS_BULK_REBOOT_PASS", "\r\nMNOS_BULK_REBOOT_PASS\r\n");
                vm.guest_command("cat /root/native-test", "\r\nPERSISTED\r\n");
                vm.guest_command("test \"$(dpkg-query -W -f='${db:Status-Status}' x11-utils)\" = installed && echo MNOS_PACKAGE_PERSISTENCE_PASS", "\r\nMNOS_PACKAGE_PERSISTENCE_PASS\r\n");
                const auto imported_reboot=vm.output.size();
                vm.guest_command("/usr/bin/mnos-import-probe && test \"$(dpkg-query -W -f='${db:Status-Status}' mnos-import-probe)\" = installed && echo MNOS_IMPORT_PERSISTENCE_PASS", "\r\nMNOS_IMPORT_PERSISTENCE_PASS\r\n");
                vm.wait("\r\nMNOS_CPP_RESULT=42\r\n",imported_reboot,180);
                std::cout<<"LINUX PACKAGE PERSISTENCE PASS "<<arch<<std::endl;
                vm.command("test -f /root/guiinput && echo MNOS_PERSISTENCE_PASS","\r\nMNOS_PERSISTENCE_PASS\r\n");
                vm.command("poweroff","LINUX GUEST: stopped");
                vm.page_key("f5",4);
                std::cout << "NATIVE LINUX GUEST PASS " << arch << ": actual Linux/LP64D, signed APT update/install via native VirtIO Ethernet, X11 GUI, real keyboard/pointer, private disk persistence, consent and pause/resume\n";
            }
            vm.command("kernel su", "Root password:");
            vm.command("rootadmintest785", "Root session:");
            vm.send(std::string(1,(char)0x85));
            vm.command("kernel disk lock", "/disk read-only");
            vm.command("kernel disk unlock extra", "Invalid arguments");
            vm.command("kernel disk status", "/disk read-only");
            vm.command("kernel disk unlock", "/disk writes enabled");
            vm.command("kernel exit", "Returned to ordinary user");
            vm.send("\033");
            for (unsigned i = 0; i < 20; i++)
                vm.mouse_move(-100, -100);
            vm.mouse_move(60, 18);
            m = vm.output.size();
            vm.mouse_click();
            vm.wait("DESKTOP: launcher opened by pointer", m);
            vm.screenshot(build / (arch + "-applications.ppm"));
            m = vm.send("files\n");
            vm.wait("UI: page 1", m);
            vm.screenshot(build / (arch + "-files.ppm"));
        }
        {
            VM vm(build, work, arch, 2);
            vm.login(false);
            vm.wait("SETTINGS: restored wallpaper=1");
            auto m = vm.send("t");
            vm.wait("UI: page 4", m);
            vm.command("cat /disk/home/demo/hello.txt", "Saved by the native editor.");
            vm.wait("Note: Hello from the original mnOS desktop.");
            vm.command("cat /disk/home/demo/untitled.txt", "A first save must retain the untitled document.");
            vm.command("write /disk/root/denied.txt blocked", "Permission denied");
            vm.command("cat \"/disk/home/demo/workspace/external note.txt\"", "OUT: original-data-edited");
            vm.command("cat \"/disk/home/demo/workspace/archive/copy note.txt\"", "OUT: original-data-edited");
            vm.command("cat \"/disk/home/demo/workspace/archive/recovered note.txt\"", "OUT: original-data-edited");
            vm.command("stat \"/disk/home/demo/workspace/source note.txt\"", "OUT: not found");
            vm.command("stat \"/disk/home/demo/workspace/renamed note.txt\"", "OUT: not found");
            vm.command("cat /disk/home/demo/workspace/pages/f64", "OUT: PAGE-64");
            std::cout<<"NATIVE WORKSPACE PERSISTENCE PASS "<<arch<<std::endl;
            if(arch=="amd64" && std::getenv("MNOS_TEST_SLOW_ATA"))
                vm.command("cat /disk/home/demo/ata-latency.txt", "OUT: delayed-completion");
            if(std::getenv("MNOS_TEST_LINUX_GUEST")) {
                vm.command("linux status","Stopped / guest RAM cleared");
                require(vm.output.find("LINUX GUEST: start")==std::string::npos,"guest enabled after reboot");
            }
            vm.screenshot(build / (arch + "-reboot.ppm"));
        }
        fs::remove_all(work);
        std::cout << "DESKTOP PASS " << arch
                  << ": ISO install, no-ISO disk boot, native GUI, account persistence, editor "
                     "save, pointer caret, arrow/backspace edits, settings restore, native ELF and access controls\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
