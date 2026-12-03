// SPDX-License-Identifier: GPL-3.0-or-later
// Debian package adaptation inside the optional Linux guest. No native Linux
// ABI, instruction translation or host-kernel replacement is performed here.
#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <linux/magic.h>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>
#include "install-notice.hpp"

namespace {
using Words=std::vector<std::string>;
struct Result {int status;std::string output;};
bool control(const std::string &s) {return std::any_of(s.begin(),s.end(),[](unsigned char c){return c<32||c==127;});}
bool package_name(const std::string &s) {
    if(s.size()<2||s.size()>255||!((s[0]>='a'&&s[0]<='z')||(s[0]>='0'&&s[0]<='9')))return false;
    return std::all_of(s.begin(),s.end(),[](unsigned char c){return (c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='+'||c=='-'||c=='.';});
}
bool package_query(const std::string &s) {
    const auto at=s.find(':');
    const auto name=s.substr(0,at);
    return package_name(name)&&(at==std::string::npos||s.substr(at+1)=="riscv64"||s.substr(at+1)=="all");
}
bool package_target(const std::string &s) {
    return package_query(s)&&s.substr(0,s.find(':')).back()!='-';
}
bool desktop_id(const std::string &s) {
    if(s.size()<=8||s.size()>255||s.compare(s.size()-8,8,".desktop"))return false;
    for(size_t i=0;i<s.size();i++) {
        const unsigned char c=s[i];bool alnum=(c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9');
        if(!alnum&&(i==0||(c!='.'&&c!='-'&&c!='_')))return false;
    }
    return true;
}
Result execute(Words words,bool capture=false,size_t limit=65536,bool quiet_errors=false) {
    int pipes[2]={-1,-1};if(capture&&pipe2(pipes,O_CLOEXEC))throw std::runtime_error("Cannot create command pipe.");
    const pid_t child=fork();
    if(child<0){if(capture){close(pipes[0]);close(pipes[1]);}throw std::runtime_error("Cannot start package command.");}
    if(!child) {
        if(capture){close(pipes[0]);if(dup2(pipes[1],STDOUT_FILENO)<0)_exit(127);close(pipes[1]);}
        // dpkg-deb may echo hostile archive metadata in diagnostics. Its
        // success/metadata is checked separately and failures get a safe error.
        if(quiet_errors){const int null=open("/dev/null",O_WRONLY|O_CLOEXEC);if(null<0||dup2(null,STDERR_FILENO)<0)_exit(127);close(null);}
        if(setenv("PATH","/usr/sbin:/usr/bin:/sbin:/bin",1)||setenv("LC_ALL","C",1))_exit(127);
        std::vector<char *> args;for(auto &s:words)args.push_back(s.data());args.push_back(nullptr);
        execv(args[0],args.data());perror(args[0]);_exit(127);
    }
    Result result{0,{}};bool overflow=false,failed=false;
    if(capture) {
        close(pipes[1]);std::array<char,4096> bytes{};
        for(;;) {
            const auto n=read(pipes[0],bytes.data(),bytes.size());
            if(n<0&&errno==EINTR)continue;
            if(n<0){failed=true;break;}if(!n)break;
            if(size_t(n)>limit-result.output.size()){overflow=true;break;}
            result.output.append(bytes.data(),size_t(n));
        }
        close(pipes[0]);if(overflow||failed)kill(child,SIGKILL);
    }
    int status=0;pid_t waited;do{waited=waitpid(child,&status,0);}while(waited<0&&errno==EINTR);
    if(waited!=child)throw std::runtime_error("Cannot wait for package command.");
    if(overflow||failed)throw std::runtime_error("Package command output is too large or unreadable.");
    result.status=WIFEXITED(status)?WEXITSTATUS(status):128+(WIFSIGNALED(status)?WTERMSIG(status):0);return result;
}
std::string trimmed(std::string s) {
    while(!s.empty()&&(s.back()=='\n'||s.back()=='\r'||s.back()==' '||s.back()=='\t'))s.pop_back();
    return s;
}
void require_runtime() {
#ifdef MNOS_BRIDGE_TEST_NATIVE_ARCH
    const char *expected=MNOS_BRIDGE_TEST_NATIVE_ARCH; // Disposable host integration tests only.
#else
    const char *expected="riscv64";
#endif
    auto native=execute({"/usr/bin/dpkg","--print-architecture"},true);
    if(native.status||trimmed(native.output)!=expected)throw std::runtime_error(
        "This bridge installs only inside the mnOS Debian riscv64 Linux guest. It does not convert AMD64/ARM64 binaries.");
    auto foreign=execute({"/usr/bin/dpkg","--print-foreign-architectures"},true);
    if(foreign.status||!trimmed(foreign.output).empty())throw std::runtime_error(
        "Foreign package architectures are configured; this bridge cannot promise executable dependencies. Use the matching Linux environment.");
}
int open_regular(const std::string &path) {
    if(path.empty()||path.size()>4096||control(path))throw std::runtime_error("Invalid local package path.");
    int dir=open(path[0]=='/'?"/":".",O_RDONLY|O_DIRECTORY|O_CLOEXEC);if(dir<0)throw std::runtime_error("Cannot open package directory.");
    size_t offset=path[0]=='/'?1:0;
    for(;;) {
        const auto slash=path.find('/',offset);const auto part=path.substr(offset,slash==std::string::npos?slash:slash-offset);
        if(part.empty()){if(slash==std::string::npos){close(dir);throw std::runtime_error("A package file is required.");}offset=slash+1;continue;}
        const bool last=slash==std::string::npos;
        const int next=openat(dir,part.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK|(last?0:O_DIRECTORY));
        const int error=errno;close(dir);
        if(next<0)throw std::runtime_error(std::string("Cannot open package without following symlinks: ")+strerror(error));
        if(last) {
            struct stat st{};struct statfs fs{};
            if(fstat(next,&st)||!S_ISREG(st.st_mode)||st.st_size<8||fstatfs(next,&fs)||fs.f_type==PROC_SUPER_MAGIC||fs.f_type==SYSFS_MAGIC) {
                close(next);throw std::runtime_error("The package must be a nonempty regular file, not a device, pipe or virtual file.");
            }
            return next;
        }
        dir=next;offset=slash+1;
    }
}
struct Snapshot {
    std::string directory,path;
    explicit Snapshot(const std::string &source) {
        int input=open_regular(source),output=-1;struct stat before{},after{};
        try {
            if(fstat(input,&before))throw std::runtime_error("Cannot inspect package file.");
            // /tmp is RAM-backed in the guest. Installed systems keep /var/tmp
            // on the persistent root overlay so large archives do not fill it.
            char pattern[]="/var/tmp/mnos-convert.XXXXXX";const char *created=mkdtemp(pattern);
            if(!created)throw std::runtime_error("Cannot create private package snapshot in /var/tmp.");
            directory=created;path=directory+"/package.deb";
            output=open(path.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
            if(output<0)throw std::runtime_error("Cannot create package snapshot file.");
            std::array<char,65536> bytes{};off_t copied=0;
            while(copied<before.st_size) {
                const auto wanted=std::min<off_t>(off_t(bytes.size()),before.st_size-copied);
                ssize_t n;do{n=read(input,bytes.data(),size_t(wanted));}while(n<0&&errno==EINTR);
                if(n<=0)throw std::runtime_error("Package changed or became unreadable while being copied.");
                for(ssize_t at=0;at<n;) {
                    ssize_t written;do{written=write(output,bytes.data()+at,size_t(n-at));}while(written<0&&errno==EINTR);
                    if(written<=0)throw std::runtime_error("Not enough storage for the private package snapshot.");
                    at+=written;
                }
                copied+=n;
            }
            if(fstat(input,&after)||before.st_size!=after.st_size||before.st_mtim.tv_sec!=after.st_mtim.tv_sec||
               before.st_mtim.tv_nsec!=after.st_mtim.tv_nsec||before.st_ctim.tv_sec!=after.st_ctim.tv_sec||before.st_ctim.tv_nsec!=after.st_ctim.tv_nsec)
                throw std::runtime_error("Package changed during copying; retry with an unchanged file.");
            if(fsync(output))throw std::runtime_error("Cannot flush package snapshot.");
            close(input);close(output);
        }catch(...){close(input);if(output>=0)close(output);remove();throw;}
    }
    Snapshot(const Snapshot &)=delete;Snapshot &operator=(const Snapshot &)=delete;
    void remove(){if(!path.empty())unlink(path.c_str());if(!directory.empty())rmdir(directory.c_str());}
    ~Snapshot(){remove();}
};
struct Metadata {std::string name,version,arch,size,depends,predepends;};
Metadata inspect(const std::string &path) {
    const auto result=execute({"/usr/bin/dpkg-deb","--show","--showformat=${Package}\x1f${Version}\x1f${Architecture}\x1f${Installed-Size}\x1f${Depends}\x1f${Pre-Depends}","--",path},true,65536,true);
    if(result.status)throw std::runtime_error("dpkg-deb could not read this Debian archive.");
    Words fields;size_t start=0;
    for(;;){const auto end=result.output.find('\x1f',start);fields.push_back(result.output.substr(start,end==std::string::npos?end:end-start));if(end==std::string::npos)break;start=end+1;}
    if(fields.size()!=6)throw std::runtime_error("Invalid or ambiguous package metadata.");
    for(auto &field:fields){for(char &c:field)if(c=='\n'||c=='\r'||c=='\t')c=' ';if(control(field))throw std::runtime_error("Package metadata contains control characters.");field=trimmed(field);}
    Metadata info{fields[0],fields[1],fields[2],fields[3],fields[4],fields[5]};
    if(!package_name(info.name)||info.version.empty()||info.version.size()>256||info.version[0]<'0'||info.version[0]>'9')throw std::runtime_error("Invalid package name or version.");
    if(execute({"/usr/bin/dpkg","--validate-version",info.version},true).status)throw std::runtime_error("Invalid Debian version.");
    if(info.arch!="riscv64"&&info.arch!="all")throw std::runtime_error("Incompatible package architecture: "+info.arch+". This guest supports riscv64/all; metadata cannot translate machine instructions.");
    if(!info.size.empty()) {
        uint64_t amount=0;const auto parsed=std::from_chars(info.size.data(),info.size.data()+info.size.size(),amount);
        if(parsed.ec!=std::errc{}||parsed.ptr!=info.size.data()+info.size.size())throw std::runtime_error("Invalid Installed-Size metadata.");
    }
    return info;
}
void print(const Metadata &info) {
    std::cout<<"Package: "<<info.name<<"\nVersion: "<<info.version<<"\nArchitecture: "<<info.arch
             <<"\nInstalled-Size (KiB): "<<(info.size.empty()?"unspecified":info.size)
             <<"\nDepends: "<<(info.depends.empty()?"none":info.depends)<<"\nPre-Depends: "<<(info.predepends.empty()?"none":info.predepends)
             <<"\nRuntime: original mnOS host -> Linux guest -> Debian package. No binary translation.\n";
}
struct Installed {std::string name,version,arch,files;};
Installed query_installed(const std::string &package) {
    if(!package_query(package))throw std::runtime_error("Use one exact Debian package name.");
    // One database read supplies the identity and file inventory. In contrast
    // to --listfiles, db-fsys:Files prefixes each path with one formatting space.
    const auto result=execute({"/usr/bin/dpkg-query","--show","--showformat=${Package}\x1f${Status}\x1f${Version}\x1f${Architecture}\x1f${db-fsys:Files}","--",package},true,8*1024*1024);
    if(result.status)throw std::runtime_error("Package is not fully installed: "+package);
    Words fields;size_t start=0;
    for(unsigned i=0;i<4;i++) {
        const auto end=result.output.find('\x1f',start);
        if(end==std::string::npos)throw std::runtime_error("Incomplete installed package record.");
        fields.push_back(result.output.substr(start,end-start));start=end+1;
    }
    if(fields[0]!=package.substr(0,package.find(':'))||fields[1]!="install ok installed"||
       fields[2].empty()||control(fields[2])||fields[3].empty()||control(fields[3]))
        throw std::runtime_error("Package is not fully installed: "+package);
    return {fields[0],fields[2],fields[3],result.output.substr(start)};
}
int print_apps(const std::string &files) {
    unsigned found=0;size_t start=0;
    while(start<files.size()) {
        const auto end=files.find('\n',start);auto path=files.substr(start,end==std::string::npos?end:end-start);
        if(!path.empty()) {
            if(path[0]!=' ')throw std::runtime_error("Invalid installed package file inventory.");
            path.erase(0,1); // Preserve all filename bytes after the format prefix.
        }
        static const std::string prefix="/usr/share/applications/";
        if(path.compare(0,prefix.size(),prefix)==0) {
            auto id=path.substr(prefix.size());std::replace(id.begin(),id.end(),'/','-');
            if(desktop_id(id)){std::cout<<id<<"\n  Guest: mnos-convert open "<<id<<"\n  Native: linux open "<<id<<'\n';found++;}
        }
        if(end==std::string::npos)break;
        start=end+1;
    }
    if(!found)std::cout<<"No desktop entries in this package. Command-line programs can run in the Linux terminal.\n";
    else std::cout<<"Entries come from package files; hidden/unlaunchable entries are rejected by the graphical application service.\n";
    return 0;
}
int apps(const std::string &package){return print_apps(query_installed(package).files);}
void changes_allowed(){if(getuid()!=0||geteuid()!=0)throw std::runtime_error("Package changes require guest root: use sudo mnos-convert. Host privileges are unchanged.");require_runtime();}
void installed_apps(const std::string &name,const std::string &version,const std::string &arch) {
    const auto installed=query_installed(name+":"+arch);
    if(installed.version!=version||installed.arch!=arch)
        throw std::runtime_error("APT finished without the requested fully installed version/architecture: "+name+" "+version+" "+arch);
    std::cout<<"Installed: "<<name<<" "<<version<<" "<<arch<<'\n';
    print_apps(installed.files);
}
Words query_candidates(const Words &targets) {
    if(targets.empty()||targets.size()>64)throw std::runtime_error("Provide 1..64 package names.");
    Words argv{"/usr/bin/apt-cache","--no-all-versions","show","--"};argv.insert(argv.end(),targets.begin(),targets.end());
    // Preserve the former one-MiB limit per requested package, bounded by the
    // existing 64-target limit. No APT mutation begins unless all resolve.
    const auto result=execute(argv,true,targets.size()*1024*1024);
    if(result.status)throw std::runtime_error("No exact APT candidate for one or more targets; refresh indexes with apt update.");
    std::string name,version,arch;Words selected(targets.size());size_t offset=0;
    auto record=[&] {
        bool version_checked=false;
        for(size_t i=0;i<targets.size();i++) {
            const auto colon=targets[i].find(':');
            if(name!=targets[i].substr(0,colon))continue;
            if((arch!="riscv64"&&arch!="all")||(colon!=std::string::npos&&targets[i].substr(colon+1)=="all"&&arch!="all"))
                throw std::runtime_error("APT candidate architecture is not supported: "+arch);
            if(!version_checked&&(version.empty()||control(version)||version[0]<'0'||version[0]>'9'||execute({"/usr/bin/dpkg","--validate-version",version},true).status))
                throw std::runtime_error("Invalid APT candidate version.");
            version_checked=true;
            const auto pin=name+":"+arch+"="+version;
            if(!selected[i].empty()&&selected[i]!=pin)throw std::runtime_error("APT returned ambiguous exact candidates.");
            selected[i]=pin;
        }
        name.clear();version.clear();arch.clear();
    };
    while(offset<result.output.size()) {
        const auto end=result.output.find('\n',offset);auto line=result.output.substr(offset,end==std::string::npos?end:end-offset);
        if(line.empty())record();
        else if(line.compare(0,9,"Package: ")==0)name=line.substr(9);
        else if(line.compare(0,9,"Version: ")==0)version=line.substr(9);
        else if(line.compare(0,14,"Architecture: ")==0)arch=line.substr(14);
        if(end==std::string::npos)break;
        offset=end+1;
    }
    record();
    for(size_t i=0;i<targets.size();i++)if(selected[i].empty())
        throw std::runtime_error("No exact package named "+targets[i]+"; APT regex or action selectors are not accepted.");
    return selected;
}
Words exact_candidates(const Words &targets) {
    Words unique,batch;std::vector<size_t> positions,batched;
    for(const auto &target:targets) {
        const auto found=std::find(unique.begin(),unique.end(),target);
        positions.push_back(size_t(found-unique.begin()));
        if(found==unique.end())unique.push_back(target);
    }
    Words selected(unique.size());
    for(size_t i=0;i<unique.size();i++) {
        const auto name=unique[i].substr(0,unique[i].find(':'));
        bool overlap=false;
        for(size_t j=0;j<unique.size();j++)if(i!=j&&name==unique[j].substr(0,unique[j].find(':')))overlap=true;
        // apt-cache does not label records with the originating selector. Keep
        // overlapping foo/foo:all/foo:riscv64 requests separate so combining
        // them cannot change which candidate an unqualified name selects.
        if(overlap)selected[i]=query_candidates({unique[i]}).front();
        else {batch.push_back(unique[i]);batched.push_back(i);}
    }
    if(!batch.empty()) {
        const auto pins=query_candidates(batch);
        for(size_t i=0;i<pins.size();i++)selected[batched[i]]=pins[i];
    }
    Words pins;for(const auto position:positions)pins.push_back(selected[position]);return pins;
}
int apt_install(const Words &packages) {
    if(packages.empty()||packages.size()>64)throw std::runtime_error("Provide 1..64 package names.");
    for(const auto &name:packages)if(!package_target(name))throw std::runtime_error("Use exact Debian package names, optionally :riscv64 or :all; options, URLs and version expressions are not accepted.");
    changes_allowed();Words argv{"/usr/bin/apt-get","--no-remove","install","--"};
    const auto pins=exact_candidates(packages);argv.insert(argv.end(),pins.begin(),pins.end());
    if(!mnos::confirm_install(argv))return 1;
    const int status=execute(argv).status;if(status)return status;
    for(size_t i=4;i<argv.size();i++) {
        const auto colon=argv[i].find(':'),equal=argv[i].find('=');
        const auto name=argv[i].substr(0,colon),arch=argv[i].substr(colon+1,equal-colon-1),version=argv[i].substr(equal+1);
        installed_apps(name,version,arch);
    }
    return 0;
}
int local_install(const std::string &path) {
    changes_allowed();Snapshot snapshot(path);const auto info=inspect(snapshot.path);print(info);
    std::cerr<<mnos_text("A local DEB has not been authenticated by an APT repository signature. Its scripts run as guest root. Trust and install this file? [y/N] ",
                        "本地 DEB 未经 APT 仓库签名认证，其脚本会以客体 root 运行。信任并安装此文件？[y/N] ");
    std::cerr.flush();if(!mnos::read_install_confirmation(STDIN_FILENO)){std::cerr<<"Installation cancelled; no package changes were started.\n";return 1;}
    if(!mnos::confirm_install({"/usr/bin/apt-get","install","--",info.name}))return 1;
    // The private validated snapshot, never the original mutable pathname, is
    // given to APT. Dependencies and normal APT confirmation remain intact.
    const int status=execute({"/usr/bin/apt-get","--no-remove","install","--",snapshot.path}).status;
    if(status)return status;
    installed_apps(info.name,info.version,info.arch);
    return 0;
}
void usage() {
    std::cout<<"mnos-convert inspect FILE.deb\n"
                 "mnos-convert install FILE.deb | PACKAGE\n"
                 "mnos-convert apt PACKAGE...\n"
                 "mnos-convert apps PACKAGE\n"
                 "mnos-convert open DESKTOP_ID\n"
                 "Inspect and adapt Debian packages for the optional mnOS Linux guest.\n"
                 "Only riscv64/all packages; no machine-code conversion or native Linux ABI.\n"
                 "Queries need no root. Installation requires guest root and preserves APT dependency confirmation.\n"
                 "Local files are privately snapshotted; symlinks, devices and pipes are rejected.\n"
                 "APT uses configured signed repositories; downloads require networking.\n"
                 "Installed desktop IDs can be launched through mnos-gui or native linux open.\n";
}
}
int main(int argc,char **argv) {
    try {
        if(argc==1||(argc==2&&!strcmp(argv[1],"--help"))){usage();return 0;}
        const std::string action=argv[1];
        if(action=="inspect"&&argc==3){Snapshot snapshot(argv[2]);print(inspect(snapshot.path));std::cout<<"MNOS-CONVERT INSPECT PASS\n";return 0;}
        if(action=="apps"&&argc==3)return apps(argv[2]);
        if(action=="open"&&argc==3) {
            if(!desktop_id(argv[2]))throw std::runtime_error("Use an installed desktop ID, not a file path or shell command.");
            return execute({"/usr/local/bin/mnos-gui","open",argv[2]}).status;
        }
        if(action=="apt"&&argc>=3)return apt_install(Words(argv+2,argv+argc));
        if(action=="install"&&argc==3) {
            const std::string target=argv[2];
            if(target.find('/')!=std::string::npos||(target.size()>=4&&target.compare(target.size()-4,4,".deb")==0))return local_install(target);
            return apt_install({target});
        }
        usage();return 2;
    }catch(const std::exception &error){std::cerr<<"mnos-convert: "<<error.what()<<'\n';return 1;}
}
