// SPDX-License-Identifier: GPL-3.0-or-later
// Run against a temporary, networkless QEMU instance with no persistent disk.
#include <chrono>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <iostream>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
using namespace std::chrono_literals;

static void check(bool value,const char *error) {
    if(!value) throw std::runtime_error(error);
}
static void send_all(int fd,const std::string &data) {
    for(size_t off=0;off<data.size();) {
        ssize_t n=send(fd,data.data()+off,data.size()-off,MSG_NOSIGNAL);
        if(n<0&&errno==EINTR)continue;
        check(n>0,"console closed");off+=(size_t)n;
    }
}
struct Guest {
    int serial,monitor;
    pid_t pid;
    std::string output;
    size_t offset=0;
    explicit Guest(const char *iso) {
        int term[2],mon[2];
        check(!socketpair(AF_UNIX,SOCK_STREAM,0,term)&&!socketpair(AF_UNIX,SOCK_STREAM,0,mon),"socketpair");
        serial=term[0];monitor=mon[0];
        pid=fork();
        check(pid>=0,"fork");
        if(!pid) {
            close(serial);close(monitor);
            auto dupe=[](int a,int b){if(dup2(a,b)<0)_exit(127);};
            dupe(term[1],STDIN_FILENO);dupe(term[1],STDOUT_FILENO);
            close(term[1]);
            std::string channel="socket,id=control,fd="+std::to_string(mon[1]);
            execlp("qemu-system-x86_64","qemu-system-x86_64","-machine","q35","-cpu","max",
                   "-smp","2","-m","640","-accel","tcg","-nic","none","-display","none",
                   "-serial","stdio","-chardev",channel.c_str(),"-mon","chardev=control,mode=readline",
                   "-no-reboot","-cdrom",iso,(char *)nullptr);
            _exit(127);
        }
        close(term[1]);close(mon[1]);
    }
    ~Guest() {
        close(serial);close(monitor);
        kill(pid,SIGTERM);while(waitpid(pid,nullptr,0)<0&&errno==EINTR){}
    }
    void wait(const std::string &text,int seconds=35) {
        auto end=std::chrono::steady_clock::now()+std::chrono::seconds(seconds);
        while(true) {
            auto found=output.find(text,offset);
            if(found!=std::string::npos){offset=found+text.size();return;}
            if(std::chrono::steady_clock::now()>end) throw std::runtime_error("timeout waiting for "+text);
            pollfd p{serial,POLLIN,0};
            if(poll(&p,1,250)<=0)continue;
            char b[8192];ssize_t n=read(serial,b,sizeof b);
            check(n>0&&output.size()<1024*1024,"Unexpected console termination");
            output.append(b,(size_t)n);
        }
    }
    void sendline(const std::string &s){send_all(serial,s+"\r");}
    void type(const std::string &s,bool enter=true) {
        for(char c:s+(enter?"\n":"")) {
            std::string key=c=='\n'?"ret":c==' '?"spc":c=='-'?"minus":c=='/'?"slash":std::string(1,c);
            send_all(monitor,"sendkey "+key+" 25\n");
            std::this_thread::sleep_for(95ms);
            char ignored[4096];
            while(recv(monitor,ignored,sizeof ignored,MSG_DONTWAIT)>0){}
        }
    }
};

int main(int argc,char **argv) {
    if(argc!=3 || (strcmp(argv[2],"tty1")&&strcmp(argv[2],"tty1-desktop")&&strcmp(argv[2],"ttyS0")))return 2;
    Guest vm(argv[1]);
    const bool vga=strcmp(argv[2],"ttyS0")!=0;
    const bool desktop=!strcmp(argv[2],"tty1-desktop");
    const std::string password=vga?"fixture-passphrase-697":std::string(248,'w')+"z";
    try {
        if(vga) {
            vm.wait("Waiting for account setup on tty1.",100);
            std::this_thread::sleep_for(1s);
            vm.type(password);vm.type(password);
            vm.wait("login:");
            vm.type("user");std::this_thread::sleep_for(1s);
            vm.type(password);std::this_thread::sleep_for(4s);
            // Only a successful login can create this directory in the home.
            if(!desktop) vm.type("mkdir fromvga");
        } else {
            vm.wait("New password:",100);
            vm.sendline("short");vm.wait("New password:");
            vm.sendline(password);vm.wait("Confirm password:");
            vm.sendline("fixture-different-234");vm.wait("Passwords do not match.");
            vm.wait("New password:");vm.sendline(password);vm.wait("Confirm password:");
            vm.sendline(password);vm.wait("Password set.");vm.wait("login:");
        }
        check(vm.output.find("$ ")==std::string::npos,"shell before login");
        vm.sendline("root");vm.wait("Login incorrect");
        vm.wait("mnOS login: ");
        check(vm.output.find("# ")==std::string::npos&&vm.output.find("$ ")==std::string::npos,
              "locked account received a shell");
        std::string wrong=password;
        wrong.back()='a';
        vm.sendline("user");vm.wait("Password:");vm.sendline(wrong);
        vm.wait("Login incorrect");vm.wait("login:");
        vm.sendline("user");vm.wait("Password:");vm.sendline(password);vm.wait("$ ");
        vm.sendline("echo uid-$(id -u)-home-$HOME");
        vm.wait("uid-1000-home-/home/user");
        vm.sendline("test ! -r /etc/shadow && echo read-$(id -u)-denied");
        vm.wait("read-1000-denied");
        if(desktop) {
            vm.sendline("test -n \"$(pidof mnos-desktop)\" && echo desktop-$(id -u)-ok");
            vm.wait("desktop-1000-ok");
            vm.type("t",false);std::this_thread::sleep_for(1s);
            vm.type("mkdir fromvga");vm.type("exit");std::this_thread::sleep_for(1s);
            vm.type("py",false);std::this_thread::sleep_for(2s);
            vm.sendline("test -z \"$(pidof mnos-desktop)\" && echo closed-$(id -u)-ok");
            vm.wait("closed-1000-ok");
        }
        if(vga) {
            vm.sendline("test -d fromvga && echo vga-$(id -u)-ok");
            vm.wait("vga-1000-ok");
        }
        vm.sendline("exit");vm.wait("login:");
        check(vm.output.find(password)==std::string::npos&&
              vm.output.find(wrong)==std::string::npos&&
              vm.output.find("fixture-different-234")==std::string::npos,"password echoed");
        std::cout<<"LEGACY LOGIN PASS "<<argv[2]<<" enrollment, root locked, rejected wrong password, UID 1000, protected shadow, logout\n";
        return 0;
    } catch(const std::exception &e) {
        std::cerr<<e.what()<<"\n";
        // All inputs here belong to the disposable fixture. Mask even these.
        for(const auto &phrase:{password.substr(0,12),std::string("fixture-different-234")}) {
            auto pos=vm.output.find(phrase);
            while(pos!=std::string::npos){vm.output.replace(pos,phrase.size(),"<redacted>");pos=vm.output.find(phrase);}
        }
        std::cerr<<vm.output.substr(vm.output.size()>450?vm.output.size()-450:0)<<"\n";
        return 1;
    }
}
