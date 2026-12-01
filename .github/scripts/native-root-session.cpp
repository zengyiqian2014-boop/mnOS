// SPDX-License-Identifier: GPL-3.0-or-later
// Repeat the root transition independently of the multi-hour Linux GUI test.
#define main full_desktop_main
#include "../../native/tests/desktop_vm.cpp"
#undef main

int main(int argc,char **argv) {
    try {
        require(argc==2,"native-root-session BUILD/DESKTOP");
        const auto build=fs::canonical(argv[1]);
        char tmp[]="/tmp/mnos-root-session-XXXXXX";
        require(mkdtemp(tmp),"mkdtemp");
        fs::path work=tmp;std::ofstream(work/"disk.img").close();
        fs::resize_file(work/"disk.img",16ULL<<30);
        // Use the full validation's 4 GiB VM and 16 GiB disk configuration.
        // This diagnostic boots the original host without a Linux payload.
        setenv("MNOS_TEST_LINUX_GUEST","1",1);
        {
            VM vm(build,work,"amd64",0);vm.wait("INSTALLER READY");
            auto mark=vm.send("\r");vm.wait("INSTALL CONFIRM",mark);
            vm.send("ERASE\r");vm.wait("INSTALL PASS");
        }
        {
            VM vm(build,work,"amd64",1);vm.login(true);
            for(unsigned round=0;round<12;++round) {
                vm.page_key("f5",4);
                auto start=Clock::now();
                vm.command("kernel su","Root password:",60);
                vm.command("rootadmintest785","Root session:",120);
                std::cout<<"ROOT READY "<<round<<" password elapsed ms "
                    <<std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count()<<std::endl;
                vm.send(std::string(1,(char)0x85));
                start=Clock::now();
                for(const auto &item:std::vector<std::pair<std::string,std::string>>{
                    {"kernel disk lock","/disk read-only"},
                    {"kernel disk unlock extra","Invalid arguments"},
                    {"kernel disk status","/disk read-only"},
                    {"kernel disk unlock","/disk writes enabled"},
                    {"kernel exit","Returned to ordinary user"}}) {
                    std::cout<<"ROOT SEND "<<round<<" "<<item.first<<std::endl;
                    // Preserve a failure before the five-minute expiry hides
                    // the terminal's input/focus state behind the login panel.
                    vm.command(item.first,item.second,30);
                    std::cout<<"ROOT STEP "<<round<<" "<<item.first<<" elapsed ms "
                        <<std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count()<<std::endl;
                }
                vm.wait("DESKTOP READY: original native GUI",vm.output.rfind("Returned to ordinary user"),60);
            }
        }
        std::cout<<"ROOT SESSION PASS: 12 authenticated round trips; disk permissions and logout"<<std::endl;
        fs::remove_all(work);
        return 0;
    } catch(const std::exception &error) {
        std::cerr<<error.what()<<std::endl;
        return 1;
    }
}
