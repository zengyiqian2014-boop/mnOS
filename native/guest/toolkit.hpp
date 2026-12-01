// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <unistd.h>
namespace mnos_tools {
struct Category { const char *id, *en, *cn, *icon; };
inline constexpr Category categories[] = {
    {"network", "Network", "网络", "network-workgroup"},
    {"reverse", "Reverse engineering", "逆向分析", "applications-development"},
    {"crypto", "Cryptography", "密码与校验", "dialog-password"},
    {"development", "Development", "编译开发", "applications-development"},
    {"system", "System", "系统工具", "utilities-system-monitor"}
};
struct Tool { const char *id, *name, *category, *package, *executable, *help, *en, *cn, *example; };
inline constexpr Tool tools[] = {
    {"nmap","Nmap","network","nmap","nmap","--help","Discover hosts and services on authorized networks","在已获授权的网络中发现主机和服务","nmap -sT -n -p 8080 127.0.0.1"},
    {"nc","Netcat","network","netcat-openbsd","nc","-h","Send and receive data over TCP or UDP","通过 TCP 或 UDP 收发数据","nc 127.0.0.1 8080"},
    {"socat","Socat","network","socat","socat","-h","Connect streams, sockets and terminals","连接数据流、套接字和终端","socat - TCP:127.0.0.1:8080"},
    {"tcpdump","Tcpdump","network","tcpdump","tcpdump","--help","Capture packets on guest interfaces","捕获 Linux 客体网卡的数据包","tcpdump -i lo -c 10"},
    {"curl","Curl","network","curl","curl","--help","Transfer data using URLs","使用 URL 传输数据","curl -I http://127.0.0.1:8080/"},
    {"dig","Dig","network","bind9-dnsutils","dig","-h","Inspect DNS records and responses","查看 DNS 记录与响应","dig example.com"},
    {"traceroute","Traceroute","network","traceroute","traceroute","--help","Inspect the route to a host","查看到目标主机的路由","traceroute -n 127.0.0.1"},
    {"ssh","OpenSSH client","network","openssh-client","ssh","-h","Connect to an authorized SSH server","连接已获授权的 SSH 服务器","ssh user@server"},
    {"ip","IP routes and links","network","iproute2","ip","help","Inspect or configure guest links, addresses and routes","查看或配置客体网卡、地址和路由","ip address show"},
    {"ss","Socket statistics","network","iproute2","ss","--help","Inspect guest network sockets","查看客体网络套接字","ss -lnt"},
    {"gdb","GDB","reverse","gdb","gdb","--help","Debug guest programs and inspect memory","调试客体程序并检查内存","gdb ./program"},
    {"strace","Strace","reverse","strace","strace","--help","Trace Linux system calls and signals","跟踪 Linux 系统调用和信号","strace -o trace.txt ./program"},
    {"objdump","Objdump","reverse","binutils","objdump","--help","Inspect object files and disassemble code","检查目标文件并反汇编代码","objdump -d ./program"},
    {"readelf","Readelf","reverse","binutils","readelf","--help","Inspect ELF headers, sections and symbols","查看 ELF 头、节区和符号","readelf -h ./program"},
    {"strings","Strings","reverse","binutils","strings","--help","Find printable strings in binary files","查找二进制文件中的可打印字符串","strings -a ./program"},
    {"file","File type","reverse","file","file","--help","Identify a file format and executable architecture","识别文件格式和可执行文件架构","file ./program"},
    {"xxd","Hex dump","reverse","xxd","xxd","-h","Inspect and reconstruct hexadecimal data","查看十六进制数据并还原文件","xxd ./program"},
    {"openssl","OpenSSL","crypto","openssl","openssl","help","Inspect certificates and use cryptographic utilities","检查证书并使用密码学工具","openssl dgst -sha256 file"},
    {"sha256sum","SHA-256","crypto","coreutils","sha256sum","--help","Compute and verify SHA-256 checksums","计算并核对 SHA-256 校验值","sha256sum file"},
    {"gcc","C compiler","development","gcc","gcc","--help","Compile C programs for the Linux guest","为 Linux 客体编译 C 程序","gcc -g main.c -o program"},
    {"g++","C++ compiler","development","g++","g++","--help","Compile C++ programs for the Linux guest","为 Linux 客体编译 C++ 程序","g++ -g main.cpp -o program"},
    {"as","GNU assembler","development","binutils","as","--help","Assemble code for the guest architecture","汇编客体架构的代码","as source.s -o source.o"},
    {"nasm","NASM","development","nasm","nasm","-h","Assemble x86 files; their output does not run on RV64","汇编 x86 文件；生成文件不能在 RV64 中直接执行","nasm -f elf64 source.asm -o source.o"},
    {"make","Make","development","make","make","--help","Build projects described by a Makefile","构建使用 Makefile 的项目","make -j2"},
    {"cmake","CMake","development","cmake","cmake","--help","Configure and build C or C++ projects","配置并构建 C 或 C++ 项目","cmake -S . -B build"},
    {"ninja","Ninja","development","ninja-build","ninja","--help","Run Ninja project builds","运行 Ninja 项目构建","ninja -C build"},
    {"pkg-config","Pkg-config","development","pkg-config","pkg-config","--help","Find installed development library flags","查询已安装开发库的编译与链接参数","pkg-config --list-all"},
    {"git","Git","development","git","git","--help","Manage source code repositories","管理源代码仓库","git status"},
    {"htop","Htop","system","htop","htop","--help","Inspect guest processes and resource use","查看客体进程和资源使用","htop"},
    {"lsof","Open files","system","lsof","lsof","-h","List files and sockets opened by processes","列出进程打开的文件和套接字","lsof -p PID"},
    {"lsblk","Block devices","system","util-linux","lsblk","--help","Inspect guest block devices and mountpoints","查看客体块设备与挂载点","lsblk -f"},
    {"unzip","Unzip","system","unzip","unzip","-h","Inspect and extract ZIP archives","查看并解压 ZIP 归档","unzip -l archive.zip"}
};
inline const Category *category(const std::string &id) {
    for (const auto &c : categories) if (id == c.id) return &c;
    return nullptr;
}
inline const Tool *find(const std::string &id) {
    for (const auto &t : tools) if (id == t.id) return &t;
    return nullptr;
}
inline std::string executable(const Tool &t) {
    // Keep caller-controlled PATH out of the tool registry; no elevation occurs.
    for (const char *dir : {"/usr/bin/", "/usr/sbin/", "/bin/", "/sbin/"}) {
        const std::string path = std::string(dir) + t.executable;
        if (access(path.c_str(), X_OK) == 0) return path;
    }
    return {};
}
}
