// SPDX-License-Identifier: GPL-3.0-or-later
#include "toolkit.hpp"
#include <cerrno>
#include <cstring>
#include <iostream>
#include <set>
#include <utility>
#include <vector>
#ifdef MNOS_TOOLKIT_BUILDER
#include <filesystem>
#include <fstream>
#else
#include "mnos-locale.h"
#endif
#ifndef MNOS_TOOLS_PROGRAM
#define MNOS_TOOLS_PROGRAM "/usr/local/bin/mnos-tools"
#endif
using namespace mnos_tools;
static void packages() {
    std::set<std::string> names;
    for (const auto &t : tools) names.insert(t.package);
    for (const auto &name : names) std::cout << name << '\n';
}
#ifdef MNOS_TOOLKIT_BUILDER
int main(int argc, char **argv) {
    if (argc == 2 && std::string(argv[1]) == "--packages") { packages(); return 0; }
    if (argc != 3 || std::string(argv[1]) != "--desktop-dir") return 2;
    std::filesystem::create_directories(argv[2]);
    for (const auto &t : tools) {
        const auto *c = category(t.category);
        if (!c) return 1;
        std::ofstream out(std::filesystem::path(argv[2]) / (std::string("mnos-tool-") + t.id + ".desktop"));
        out << "[Desktop Entry]\nType=Application\nName=" << t.name
            << "\nComment=" << t.en << "\nComment[zh_CN]=" << t.cn
            << "\nExec=" MNOS_TOOLS_PROGRAM " open " << t.id
            << "\nTryExec=" << t.executable << "\nTerminal=false\nIcon=" << c->icon
            << "\nCategories=Utility;X-mnOS-" << c->id << ";\nKeywords=" << t.id << ';' << c->en << ";CTF;"
            << "\nKeywords[zh_CN]=" << t.id << ';' << c->cn << ";CTF;\n";
        out.close(); if (!out) return 1;
    }
}
#else
static void usage(bool cn) {
    if (cn) std::cout <<
        "mnOS Linux 工具箱\n"
        "  mnos-tools list [类别]     列出工具、类别、软件包和安装状态。\n"
        "  mnos-tools categories      列出可用类别。\n"
        "  mnos-tools packages        列出随附工具对应的 Debian 软件包。\n"
        "  mnos-tools help 工具ID     显示用途、示例及该程序自己的帮助。\n"
        "  mnos-tools open 工具ID     在图形终端中打开帮助，保留窗口。\n"
        "  mnos-tools run 工具ID 参数 直接执行程序，参数不经过 shell 展开。\n"
        "  mnos-tools check           检查所有工具；缺少程序时返回非零状态。\n"
        "  mnos-tools help -cn        本页中文帮助；--help 默认英文。\n\n"
        "工具也可直接用自己的命令运行。更多 Linux 软件使用 apt install 包名；\n"
        "apt list --installed 列出客体全部软件包。GDB 需要的 Python 库作为依赖保留。\n"
        "应用中心可按类别搜索工具；点击工具会打开其帮助，不会自动扫描或修改设备。\n"
        "网络与系统命令只作用于 Linux 客体及其网络，权限遵守客体账号。\n"
        "当前客体为 riscv64；GCC 默认生成 riscv64 程序，NASM 生成的 x86 程序不能直接运行。\n";
    else std::cout <<
        "mnOS Linux toolkit\n"
        "  mnos-tools list [CATEGORY] List tool IDs, categories, packages and availability.\n"
        "  mnos-tools categories      List available categories.\n"
        "  mnos-tools packages        List Debian packages used by the bundled tools.\n"
        "  mnos-tools help TOOL       Show purpose, an example and the program's own help.\n"
        "  mnos-tools open TOOL       Open help in an X terminal and keep its window.\n"
        "  mnos-tools run TOOL [ARG]  Execute the program; arguments have no shell expansion.\n"
        "  mnos-tools check           Check every executable; missing tools return failure.\n"
        "  mnos-tools help -cn        Chinese help; --help defaults to English.\n\n"
        "Commands also run directly. Use apt install PACKAGE for more Linux software,\n"
        "and apt list --installed for every guest package. GDB's required Python\n"
        "libraries remain as dependencies. The application center groups tools by\n"
        "category; clicking one opens help without starting scans or device changes.\n"
        "Network/system commands operate on the guest and follow its account privileges.\n"
        "The guest is riscv64: GCC targets riscv64, while NASM's x86 output cannot run here.\n";
}
static int execute(const std::string &path, std::vector<std::string> args) {
    std::vector<char *> pointers;
    for (auto &arg : args) pointers.push_back(arg.data());
    pointers.push_back(nullptr); std::cout.flush(); std::cerr.flush();
    execv(path.c_str(), pointers.data());
    const int error = errno;
    std::cerr << path << ": " << std::strerror(error) << '\n'; return error == ENOENT ? 127 : 126;
}
int main(int argc, char **argv) {
    const std::string action = argc > 1 ? argv[1] : "--help";
    if (argc <= 2 && (action == "--help" || action == "help")) { usage(false); return 0; }
    if (argc == 3 && action == "help" && std::string(argv[2]) == "-cn") { usage(true); return 0; }
    if (argc == 2 && action == "packages") { packages(); return 0; }
    if (argc == 2 && action == "categories") {
        for (const auto &c : categories) std::cout << c.id << '\t' << mnos_text(c.en,c.cn) << '\n';
        return 0;
    }
    if ((action == "list" && argc <= 3) || (action == "check" && argc == 2)) {
        const std::string selected = argc == 3 ? argv[2] : "";
        if (!selected.empty() && !category(selected)) { std::cerr << "Unknown category. Use mnos-tools categories.\n"; return 2; }
        bool missing = false;
        for (const auto &t : tools) if (selected.empty() || selected == t.category) {
            bool found = !executable(t).empty(); missing |= !found;
            std::cout << t.id << '\t' << t.category << '\t' << t.package << '\t'
                << (found ? mnos_text("installed","已安装") : mnos_text("missing","未安装")) << '\t'
                << mnos_text(t.en,t.cn) << '\n';
        }
        return action == "check" && missing ? 1 : 0;
    }
    if (argc < 3 || (action != "run" && action != "help" && action != "open") ||
        (action != "run" && argc != 3)) { usage(false); return 2; }
    const auto *t = find(argv[2]);
    if (!t) { std::cerr << "Unknown tool. Use mnos-tools list.\n"; return 2; }
    const auto program = executable(*t);
    if (program.empty()) { std::cerr << t->name << ": " << mnos_text("not installed; use apt install ","尚未安装；请使用 apt install ") << t->package << '\n'; return 127; }
    if (action == "open") return execute("/usr/bin/xterm", {"xterm","-hold","-T",std::string("mnOS tools - ")+t->name,"-e",MNOS_TOOLS_PROGRAM,"help",t->id});
    std::vector<std::string> args{program};
    if (action == "help") {
        std::cout << t->name << " — " << mnos_text(t->en,t->cn) << '\n'
            << mnos_text("Example: ","示例：") << t->example << "\n\n";
        args.push_back(t->help);
    } else for (int i = 3; i < argc; ++i) args.emplace_back(argv[i]);
    return execute(program, std::move(args));
}
#endif
