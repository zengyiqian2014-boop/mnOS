// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise host authentication after sustained work in the RV64 interpreter.
// The synthetic payload is deliberately not a Linux compatibility test.
#define main full_desktop_main
#include "../../native/tests/desktop_vm.cpp"
#undef main

static uint64_t uptime(VM &vm) {
    const auto mark=vm.output.size();
    vm.command("kernel uptime","CONSOLE: kernel uptime",30);
    const std::string label="OUT: Uptime (seconds): ";
    const auto at=vm.output.find(label,mark);
    require(at!=std::string::npos,"Missing host uptime");
    return std::stoull(vm.output.substr(at+label.size()));
}

int main(int argc,char **argv) {
    try {
        require(argc==2||argc==3,"native-timer-session BUILD/DESKTOP [LOAD_SECONDS]");
        unsigned seconds=600;
        if(argc==3) {
            size_t end=0;const std::string argument=argv[2];
            auto value=std::stoul(argument,&end);
            require(end==argument.size()&&value>=5&&value<=900,"Load duration must be 5..900 seconds");
            seconds=static_cast<unsigned>(value);
        }
        const auto build=fs::canonical(argv[1]);
        char tmp[]="/tmp/mnos-timer-session-XXXXXX";
        require(mkdtemp(tmp),"mkdtemp");
        fs::path work=tmp;std::ofstream(work/"disk.img").close();
        fs::resize_file(work/"disk.img",16ULL<<30);
        setenv("MNOS_TEST_LINUX_GUEST","1",1);
        {
            VM vm(build,work,"amd64",0);vm.wait("INSTALLER READY");
            auto mark=vm.send("\r");vm.wait("INSTALL CONFIRM",mark);
            vm.send("ERASE\r");vm.wait("INSTALL PASS");
        }
        {
            VM vm(build,work,"amd64",1);vm.login(true);
            vm.page_key("f5",4);
            vm.command("linux start","LINUX SIMULATION: confirmation requested",30);
            const auto mark=vm.output.size();vm.key("ret");
            vm.wait("MNOS_TIMER_LOAD_READY",mark,60);
            vm.page_key("f5",4);
            const auto before=uptime(vm);
            const auto start=Clock::now(),deadline=start+std::chrono::seconds(seconds);
            auto report=start;
            while(Clock::now()<deadline) {
                vm.poll_serial();
                require(vm.output.find("LINUX GUEST: stopped",mark)==std::string::npos,"Synthetic load stopped unexpectedly");
                if(Clock::now()-report>=30s) {
                    const auto wall=static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(Clock::now()-start).count());
                    const auto elapsed=uptime(vm)-before;
                    std::cout<<"LOAD elapsed seconds "<<wall<<" host uptime delta "<<elapsed<<std::endl;
                    require(elapsed+5>=wall*9/10 && elapsed<=wall*11/10+5,
                            "Host elapsed time diverged during interpreter load");
                    report=Clock::now();
                }
            }
            const auto stats_mark=vm.output.size();
            vm.command("linux stats","Counters cover this guest session",30);
            const std::string counter="OUT: Retired guest instructions:\nOUT: ";
            const auto at=vm.output.find(counter,stats_mark);
            require(at!=std::string::npos&&std::stoull(vm.output.substr(at+counter.size()))>100000,
                    "Synthetic load did not execute enough guest instructions");
            const std::string busy="OUT: Interpreter time, including I/O (ms):\nOUT: ";
            const auto busy_at=vm.output.find(busy,stats_mark);
            require(busy_at!=std::string::npos&&
                    std::stoull(vm.output.substr(busy_at+busy.size()))>=static_cast<uint64_t>(seconds)*500,
                    "Synthetic load did not keep the interpreter busy");
            // The diagnostic executes a never-ending RV64 loop. It has no
            // shell to receive poweroff and no filesystem to flush. Normal
            // stop must still protect this busy session. Only this disposable
            // fixture may explicitly force a power cut to end the load.
            const auto stop_mark=vm.output.size();
            vm.command("linux stop","Linux shell is busy; shutdown was not sent and guest RAM was retained.",30);
            vm.command("linux stats","Counters cover this guest session",30);
            const auto after_stop=vm.output.find(counter,stop_mark);
            require(after_stop!=std::string::npos&&
                    std::stoull(vm.output.substr(after_stop+counter.size()))>
                    std::stoull(vm.output.substr(at+counter.size())),
                    "Ordinary stop interrupted the synthetic load");
            const auto forced=vm.send("linux stop --force\n");
            vm.wait("WARNING: forced Linux power cut",forced,30);
            vm.wait("LINUX SIMULATION: forced power cut",forced,30);
            vm.command("linux status","Forced power cut / RAM cleared / disk consistency not guaranteed",30);
            vm.wait("OUT: Host pages currently used in MiB:\nOUT: 0\n",forced,30);
            std::cout<<"TIMER TEARDOWN PASS: busy refusal, continued execution and explicit force"<<std::endl;
            for(unsigned round=0;round<4;++round) {
                vm.page_key("f5",4);
                vm.command("kernel su","Root password:",30);
                vm.command("rootadmintest785","Root session:",120);
                vm.send(std::string(1,(char)0x85));
                const auto wall=Clock::now();const auto root_time=uptime(vm);
                for(const auto &item:std::vector<std::pair<std::string,std::string>>{
                    {"kernel disk lock","/disk read-only"},
                    {"kernel disk unlock extra","Invalid arguments"},
                    {"kernel disk status","/disk read-only"},
                    {"kernel disk unlock","/disk writes enabled"}}) {
                    std::cout<<"POST LOAD ROOT SEND "<<round<<" "<<item.first<<std::endl;
                    vm.command(item.first,item.second,30);
                }
                const auto elapsed=std::chrono::duration_cast<std::chrono::seconds>(Clock::now()-wall).count();
                const auto delta=uptime(vm)-root_time;
                std::cout<<"POST LOAD ROOT CLOCK "<<round<<" host seconds "<<delta
                    <<" wall seconds "<<elapsed<<std::endl;
                require(delta<=static_cast<uint64_t>(elapsed)*2+10,"Root clock advanced too quickly after interpreter load");
                vm.command("kernel exit","Returned to ordinary user",30);
            }
            vm.screenshot(build/"timer-session-final.ppm");
        }
        std::cout<<"TIMER SESSION PASS: "<<seconds
            <<" seconds of synthetic interpreter load, four root transitions and bounded authentication clock"<<std::endl;
        fs::remove_all(work);return 0;
    } catch(const std::exception &error) {
        std::cerr<<error.what()<<std::endl;return 1;
    }
}
