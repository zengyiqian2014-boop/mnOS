/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "commands.h"
#include <string.h>
struct manual {
    const char *name, *usage, *en, *cn, *detail_en, *detail_cn, *example;
};
/* This table is also the completion registry. Entries describe real handlers. */
static const struct manual guide[] = {
{"support", "support [-cn]", "System support and feedback", "系统支持与反馈",
 "Report bugs and hardware compatibility issues at any time:\nreport.mnos@proton.me\nwrmfwv@163.com\nInclude version/edition, CPU architecture, hardware or VM model,\nexpected result and reproduction steps. Screenshots and relevant logs help.\nReview attachments; never send passwords, tokens or recovery codes.\nSettings > Support / H opens this information. No root required.\nUse your email service on another device; no report is sent automatically.",
 "如遇 Bug 或硬件兼容性问题，可随时反馈：\nreport.mnos@proton.me\nwrmfwv@163.com\n请说明版本、发行版、处理器架构、设备或虚拟机型号、\n预期结果与复现步骤，可附截图及相关日志。\n发送前检查附件；不要发送密码、令牌或恢复码。\n系统设置中的 Support / H 打开此说明，无需 root。\n请使用其他设备上的邮件服务发送；系统不会自动提交。", "help -cn support"},
{"linux", "[kernel] linux memory auto|MIB; linux apps|open APP|convert TARGET|inspect FILE.deb|start|status|stats|pause|resume|enable|send COMMAND; linux stop|restart|disable [--force]", "Manage Linux simulation", "管理 Linux 模拟",
 "Requires the native image with Linux apps. Check with linux status.\nOff by default. Opening an app asks permission. Enter accepts; Esc cancels.\nApproval lasts for the current host login. No host root is needed.\napps lists applications, browser, file-manager, editor, desktop, terminal,\nfiles, processes, system, commands and packages. open applications shows\nthe searchable GTK center; open desktop shows Xterm. open terminal returns\nto the Linux console. Inside Linux: mnos-gui list; mnos-gui open DESKTOP_ID;\nmnos-gui run PROGRAM [ARG...]. Install accepts a package name or DEB file.\nFrom the native terminal: linux open DESKTOP_ID.desktop launches any\ninstalled desktop entry, for example org.xfce.mousepad.desktop. Find IDs\nwith mnos-gui list inside Linux. IDs use ASCII letters/digits, dot, dash,\nor underscore (up to 127 bytes); the guest reports missing entries.\nFor installation: linux convert PACKAGE or linux convert /root/app.deb.\nlinux inspect /root/app.deb checks a guest-local DEB without installing.\nFirst use asks to enable Linux; APT keeps its dependency confirmation.\nThe path belongs to Linux, not host MNFS. Download the DEB in Linux first.\nThe bridge imports compatible packages; it does not translate machine code\nor Linux syscalls to the native ABI. Missing dependencies require network.\nDebian riscv64 provides real APT, DEB dependencies and graphical X11 apps.\nInside Linux: apt update; apt install PACKAGE; apt list --installed.\nUse riscv64/all DEBs. Official AMD64/ARM64 VS Code packages do not run here.\nOne original RV64GC/Sv39 software CPU, including integer-only F/D emulation.\nNo hardware virtualization, vector ISA or accelerated 3D GPU.\nA supported VirtIO Ethernet device supplies network access via DHCP.\nThe installed host keeps an 8 GiB sparse data image per user; packages and\nfiles survive shutdown. A trial without an installed disk is temporary.\nGuest root does not grant host root. No host directory or raw disk sharing.\nSave app documents and finish package operations before stopping.\nstop/disable request guest poweroff only from an idle, empty shell prompt.\nA busy shell is refused without cutting power. Paused Linux resumes to stop.\nRAM remains until Linux actually exits; restart boots again after a clean exit.\nThe guest poweroff helper syncs its disk, but is not a full service shutdown.\nBackground writers and unsaved app documents still need your attention.\nstop --force, disable --force or restart --force cut power immediately.\nUse force only for recovery: unfinished writes can be lost. There is no\nautomatic force timeout. RAM is wiped after exit; the disk image is retained.\npause/resume retain RAM. Idle execution yields; timers still wake Linux.\nWhen stopped, memory auto or memory MIB selects the RAM limit.\nAutomatic: up to 1 GiB. Explicit: 128..524288 MiB, subject to host free RAM.\nAPT/X11: use at least 768 MiB guest RAM; a 4 GiB host is recommended.\nstats reports guest instructions and private-disk I/O counters.\nF5 opens the host terminal; F7 Settings toggles Linux simulation.\nClosing a window leaves guest jobs running. Logout disables the guest.\nsend COMMAND sends input only to the guest. Use its help or help -cn.\nThe serial console is line-oriented; run nano and full-screen apps in Xterm.",
 "需要含 Linux 应用的自研版。用 linux status 查看本机是否包含客户机。\n默认关闭，打开程序时询问；Enter 确认，Esc 取消。无需宿主 root。\n授权仅限当前宿主登录。apps 列出 terminal、files、processes、system、\ncommands、desktop、packages、applications、browser、file-manager、editor。\nopen applications 打开可搜索的 GTK 应用中心；open desktop 打开图形终端。\nopen terminal 回控制台。客体中：mnos-gui list 列应用；open 桌面ID 启动应用，\nrun 程序 [参数] 启动其他图形程序。安装按钮可输入包名或选择 DEB。\n原生终端可直接执行 linux open DESKTOP_ID.desktop 启动已安装的应用，\n例如 linux open org.xfce.mousepad.desktop；客体 mnos-gui list 列出 ID。\nID 限 ASCII 字母、数字、点、短横线或下划线，最长 127 字节；\n客体报告未安装的条目。安装用 linux convert 包名 或 linux convert /root/app.deb。\nlinux inspect /root/app.deb 只检查包；首次使用先询问是否开启 Linux。\nAPT 保留依赖及磁盘用量确认，缺失依赖需要网络。\n路径属于 Linux 环境，不是宿主 MNFS；先在 Linux 环境下载 DEB。\n转换器导入兼容包，不改写机器指令或把 Linux 系统调用转换成原生 ABI。\n内置 Debian riscv64，支持真实 APT、DEB 依赖和 X11 图形程序。\n客体内：apt update；apt install 包名；apt list --installed。\nDEB 请选择 riscv64/all。官方 AMD64/ARM64 VS Code 包不能直接执行。\n自研 RV64GC/Sv39 软件 CPU，F/D 浮点由整数算法实现。\n尚无硬件虚拟化、向量指令或 3D 加速；联网需要受支持的 VirtIO 网卡。\n安装后的宿主为每个用户保存一个 8 GiB 稀疏数据文件，软件和文件可持久化。\n没有安装磁盘的试用环境为临时存储。客体 root 不等于宿主 root；\n不共享宿主目录或原始磁盘。关闭前保存文档并完成软件包操作。\nstop/disable 仅在客体终端空闲且没有待输入内容时请求 poweroff；\n终端忙碌时拒绝请求，保留内存。暂停的客体会恢复以执行关机。\n收到 Linux 真正退出后才回收内存；restart 在正常退出后重新启动。\n客体关机脚本会同步磁盘，但尚不是完整的服务关闭管理器；\n请自行结束后台写入并保存应用文档。stop --force、disable --force、\nrestart --force 会立即断电，可能丢失尚未完成的写入，仅用于恢复。\n不会超时后自动强制关闭。退出后擦除内存，保留数据文件。\npause/resume 保留内存；空闲时让出 CPU，定时器仍会唤醒 Linux。\n停止时 memory auto 或 memory MIB 调整内存上限。自动至多 1 GiB；\n指定范围 128..524288 MiB，受宿主可用内存限制。APT/X11 建议至少\n768 MiB 客体内存、4 GiB 宿主内存。F5 回宿主终端，F7 设置随时关闭。\nstats 查看客体指令数及私有磁盘读写计数。\n关窗口不会停止后台任务；退出登录会关闭客体。\nsend COMMAND 只发给客体。客体 help / help -cn 查看详细说明。\n行式控制台不支持完整 ANSI；nano 等全屏程序请在图形终端 Xterm 中运行。", "linux open desktop"},
{"system", "system [status|cpu|memory|processes|storage|security|display|guest]", "Unified native system management", "统一原生系统管理入口",
 "Read-only status queries use native services; processes lists native\napplications, storage reports MNFS, guest reports the emulated Linux\nmachine. Use Settings for personal display and wallpaper, ps/kill for\nowned processes, passwd for your password. su authenticates account\nand volume administration. Linux services/packages are managed inside\nthe Linux environment, not by pretending native drivers exist.",
 "只读状态调用真实原生服务：processes 列原生进程，storage 查 MNFS，\nguest 查 Linux 模拟机。设置窗口管理个人显示与壁纸；ps/kill 管理\n自己的进程；passwd 改自己的密码。账号和卷管理需要 su 验证。\nLinux 的服务和软件包由 Linux 环境管理，不冒充原生驱动能力。", "system status"},
{"help", "help [-cn] [COMMAND|all]", "Read the command manual", "阅读命令手册",
 "Default language: English. -cn selects Chinese. Use all for every entry.\nUse Up/Down to scroll output; Tab completes command names.\nExamples use USER as a placeholder for your own account name.",
 "默认使用英文；-cn 指定中文；all 展开全部条目。\n上下方向键翻阅输出，Tab 补全命令。\n示例中的 USER 要替换为你自己的账号名。", "help -cn kernel display"},
{"kernel", "kernel INSTRUCTION [OBJECT]", "Control the native kernel", "控制原生内核",
 "Calls actual mnOS services. Queries and personal display settings need\nno root. Volume administration requires su authentication.\nFile/process/account commands below also accept the kernel prefix.\nThis kernel has no Linux ABI, loadable driver modules or network stack.",
 "调用实际的 mnOS 服务。查询和个人显示设置无需 root。\n卷管理操作需要先用 su 验证管理员身份。\n下列文件、进程和账号命令也可以加 kernel 前缀。\n当前没有 Linux ABI、动态驱动模块或网络协议栈。", "kernel info"},
{"info", "kernel info", "Kernel and architecture", "查看内核及架构",
 "Read-only: reports the original C/assembly kernel, CPU name and online\nCPU count. uname is an alias. Does not claim Linux compatibility.",
 "只读：显示自研 C/汇编内核、CPU 名称和在线核心数。\nuname 是此命令的别名，不代表兼容 Linux 应用。", "kernel info"},
{"cpu", "kernel cpu", "Processor discovery", "处理器识别状态",
 "Read-only: firmware-discovered and successfully started CPU counts.\nA discovered CPU is not necessarily online. Hotplug is not implemented.",
 "只读：显示固件发现的核心数和成功启动的核心数。\n发现核心不代表核心已经在线；尚未实现热插拔。", "kernel cpu"},
{"memory", "kernel memory", "Physical memory accounting", "物理内存统计",
 "Read-only: free/usable 4096-byte pages and physical address limit.\nMultiply page counts by 4096 for bytes. The address limit is not RAM\ncapacity. mem is an alias; no memory is allocated by this query.",
 "只读：空闲与可用的 4096 字节页数，以及物理地址上限。\n页数乘以 4096 为字节数。地址上限不等于实际内存容量。\nmem 是别名；查询本身不会分配物理页。", "kernel memory"},
{"uptime", "kernel uptime", "Time since this boot", "本次启动的运行时间",
 "Read-only: elapsed seconds from the monotonic hardware counter, independent\nof delayed timer interrupts. This is uptime, not calendar time or a benchmark.",
 "只读：根据单调硬件计数器计算运行秒数，不受定时中断积压影响。\n这是运行时长，不是日历时间，也不是性能测试。", "uptime"},
{"tasks", "kernel tasks", "Kernel worker scheduling", "内核工作任务调度",
 "Read-only: context-switch counters for the boot CPU test workers.\nUse ps for native user applications. These are different schedulers.",
 "只读：启动核心测试工作任务的上下文切换计数。\n原生用户应用使用 ps 查看；两者不是同一组任务。", "kernel tasks"},
{"gpu", "kernel gpu", "Active display driver", "当前显示驱动",
 "Read-only: names the active native framebuffer/display driver.\nA framebuffer does not imply GPU acceleration or arbitrary mode changes.",
 "只读：查看当前帧缓冲或显示驱动。\n帧缓冲可显示画面，并不代表已支持 GPU 加速或任意分辨率。", "kernel gpu"},
{"usb", "[kernel] usb", "Native USB devices", "原生 USB 设备",
 "Lists the native xHCI controllers and enumerated root-port USB devices.\nNo Linux kernel, guest, V4L2 or libusb is used. USB hubs and USB HID\ninput are not implemented by this camera driver.",
 "列出原生 xHCI 控制器与根端口上的 USB 设备。\n驱动直接接入自研内核，不依赖 Linux 或模拟环境。\n当前摄像头驱动尚不支持 USB 集线器或 USB 键鼠输入。", "kernel usb"},
{"camera", "[kernel] camera [status|start|stop]", "Native USB camera preview", "原生 USB 摄像头预览",
 "status reports capture state, completed and discarded frames. start\nnegotiates USB high-speed UVC YUY2 video (up to 640x480) and opens the\nnative Devices window. stop cancels DMA and clears the preview. Camera\nis off at boot and stops on session lock. No recording or face login.",
 "status 查看采集状态和帧计数。start 协商 USB 高速 UVC 的\nYUY2 视频（最大 640x480），打开原生设备窗口。stop 停止采集\n并清除预览。默认不开启，锁屏时停止；不录像，也不进行人脸登录。", "camera start"},
{"devices", "kernel devices", "Enumerated PCI devices", "已枚举的 PCI 设备",
 "Read-only PCI enumeration. A listed device can have no native driver.\nUse Up/Down for long output. pci is an alias.",
 "只读 PCI 枚举。列出设备不代表已有原生驱动。\n输出较长时用上下键翻阅；pci 是别名。", "kernel devices"},
{"test", "kernel test", "Boot isolation results", "启动隔离测试结果",
 "Read-only: shows completed boot isolation checks. It does not re-run\ntests or certify system security. Individual results are in serial logs.",
 "只读：显示本次启动已经完成的隔离检查，不会重新执行测试。\n逐项结果在串口日志中；通过检查不等于安全认证。", "kernel test"},
{"security", "kernel security", "Session and protection status", "会话与保护状态",
 "Shows your UID, privilege and page protections. The kernel stack guard\nis read-only after boot. 'terminator only' means no secure random seed\nwas available. Check your CPU, firmware TPM/RNG or VirtIO RNG.\nSecure Boot reports whether the enforcing EFI entry ran.\nThe desktop runs in the kernel. The disk is unencrypted.",
 "显示当前 UID、权限和内存保护。栈保护值在启动后只读。\n如果显示 terminator only，说明没有获得安全随机种子，\n请检查 CPU、固件 TPM/RNG 或虚拟随机数设备。\nSecure Boot 显示本次是否经过强制验签启动入口。\n桌面在内核中运行，磁盘尚未加密。", "kernel security"},
{"display", "kernel display [modes|WIDTHxHEIGHT]", "Query or change resolution", "查询或调整分辨率",
 "No root: without arguments shows the current mode; modes lists candidate\nsizes. Applying a mode succeeds only if the driver and VRAM support it.\nA firmware-only framebuffer keeps its boot mode. Save with save-settings.",
 "无需 root：不带参数显示当前模式；modes 列出候选分辨率。\n仅在驱动及显存支持时才会应用；固件帧缓冲保留启动分辨率。\n用 save-settings 保存，下次登录时自动恢复。", "kernel display 1600x900"},
{"wallpaper", "kernel wallpaper [0|1|2]", "Query or change wallpaper", "查询或切换壁纸",
 "No root: 0 contours, 1 grid, 2 solid. Omit the object to query the ID.\nChanges affect this session; save-settings persists your own preference.\nCustom image-file wallpapers are not implemented.",
 "无需 root：0 流线、1 网格、2 纯色；省略参数查看当前编号。\n先改变本次会话，用 save-settings 保存个人偏好。\n尚未支持把任意图片文件设为壁纸。", "kernel wallpaper 1"},
{"save-settings", "kernel save-settings", "Save personal display preferences", "保存个人显示设置",
 "No root for your own home. Writes display.cfg on /disk. The disk must be\nmounted and writable. RAM-only sessions cannot save persistent settings.\nA root-imposed disk lock blocks writes until root unlocks it.",
 "个人设置无需 root。写入 /disk 上个人目录的 display.cfg。\n磁盘必须已挂载且可写；只有内存卷时无法持久保存。\nroot 锁定磁盘后，需要 root 解锁才可写入。", "kernel save-settings"},
{"fonts", "kernel fonts", "Font library status", "字库状态",
 "Read-only: counts supported Unicode scalars and raster metrics.\nASCII printable characters, CJK, Latin, Kana, Hangul and many symbols\nare embedded. Missing glyphs use U+FFFD. No IME, bidi or shaping yet.",
 "只读：显示支持的 Unicode 码位及字形度量数量。\n内置可打印 ASCII、中日韩文字、拉丁字母和大量符号。\n缺字使用 U+FFFD；尚无输入法、双向排版或复杂文字塑形。", "kernel fonts"},
{"unicode", "kernel unicode", "Render multilingual samples", "显示多语言样例",
 "Read-only visual check for ASCII and two/three/four-byte UTF-8.\nThe editor can render UTF-8 files; keyboard entry is currently ASCII.\nThis displays actual glyphs; it does not install an input method.",
 "只读显示 ASCII 与二、三、四字节 UTF-8 样例。\n编辑器可以显示 UTF-8 文件；当前键盘文字输入仍是 ASCII。\n该命令用于检查实际字形，不会安装输入法。", "kernel unicode"},
{"fs", "[kernel] fs", "Mounted filesystem status", "已挂载文件系统状态",
 "Read-only: RAM/disk presence, free 4096-byte blocks and writable state.\n/ram is temporary. /disk persists on an existing installed MNFS volume.\nThis command never formats, repairs or mounts arbitrary disks.",
 "只读：查看内存卷和磁盘卷、空闲 4096 字节块及可写状态。\n/ram 重启清空；已安装的 MNFS 分区挂载在 /disk。\n此命令不会格式化、修复或挂载任意磁盘。", "kernel fs"},
{"ls", "[kernel] ls [PATH]", "List a directory", "列出目录",
 "Signed-in users can list permitted paths. Omitted PATH selects /ram.\nEntries report file/directory and byte size. Absolute volume prefixes\nselect /ram or /disk. No shell globs or wildcard expansion.",
 "登录后列出有权访问的目录；省略路径时使用 /ram。\n输出目录或文件类型与字节数。路径前缀选择 /ram 或 /disk。\n当前不支持通配符展开。", "ls /disk/home/USER"},
{"stat", "[kernel] stat PATH", "Inspect a file", "查看文件信息",
 "Read-only subject to path permissions. Reports byte size and inode.\nMissing paths, denied access and unavailable volumes return errors.",
 "只读，遵循路径权限；显示字节数和 inode。\n路径不存在、权限不足或未挂载对应卷时会报错。", "stat /disk/home/USER/note.txt"},
{"cat", "[kernel] cat PATH [OFFSET]", "Read a file segment", "读取文件片段",
 "Read-only subject to path permissions. Reads at most 512 bytes starting\nat decimal byte OFFSET (default 0). Empty output reports end-of-file.\nControl/non-ASCII bytes in this diagnostic reader are shown as dots;\nopen the file in Text editor to render its UTF-8 content.",
 "只读，遵循路径权限；从十进制字节偏移处读取最多 512 字节。\n偏移默认 0，空内容显示文件结束。此诊断读取器把控制字符\n和非 ASCII 字节显示为点；UTF-8 文字请用文本编辑器打开。", "cat /disk/home/USER/note.txt 512"},
{"write", "[kernel] write PATH TEXT", "Replace a text file", "替换文本文件内容",
 "Own-home writes need no root. Creates a missing file, writes TEXT and\ntruncates old contents to the new length. Parent directory must exist.\nTEXT is the rest of the line; quotes are literal, not shell syntax.\nErrors include read-only disk, no space and permission denied.",
 "写入个人目录无需 root。文件不存在时创建，写入后截断旧尾部。\n父目录必须存在；TEXT 为本行剩余内容，引号按普通字符保存。\n只读磁盘、空间不足、权限不足等均会返回错误。", "write /disk/home/USER/note.txt Hello world"},
{"writeat", "[kernel] writeat PATH OFFSET TEXT", "Write at a byte offset", "按字节偏移写入",
 "Own-home writes need no root. Decimal OFFSET; keeps bytes after the\nwritten region. Sparse gaps read as zero. Checks 64-bit offset overflow.\nCreates a missing file if its parent exists. Path operands accept quotes and backslash escapes; no expansion.",
 "个人目录无需 root。OFFSET 为十进制字节偏移，保留写入范围后的\n原有内容；稀疏空洞读取为零，检测 64 位偏移溢出。\n父目录存在时可创建新文件；路径参数支持引号和反斜杠转义，不展开变量或通配符。", "writeat /disk/home/USER/note.txt 6 mnOS"},
{"mkdir", "[kernel] mkdir PATH", "Create one directory", "创建一个目录",
 "Own-home writes need no root. Creates one directory; parent must exist.\nReturns an error for existing paths. There is no recursive -p flag.",
 "在个人目录创建子目录无需 root，父目录必须已存在。\n路径已存在时返回错误；尚无递归 -p 参数。", "mkdir /disk/home/USER/project"},
{"rm", "[kernel] rm PATH", "Remove a file or empty directory", "删除文件或空目录",
 "Own-home writes need no root. Deletes one path; nonempty directories\nare rejected. No -r, -f or wildcard recursion. Removal is permanent\nunless recoverable from an existing MNFS snapshot.",
 "删除个人目录中的文件无需 root。一次删除一个路径，拒绝非空\n目录；没有 -r、-f 或通配符递归。删除不可撤销，除非有现成快照。", "rm /disk/home/USER/old.txt"},
{"cp", "[kernel] cp SOURCE DESTINATION", "Copy a file within one volume", "在同一卷内复制文件",
 "Copies one regular file, including sparse gaps, in one MNFS transaction.\nChecks source read and destination write access; your own files need no\nroot. Both paths must use the same volume and the destination parent must\nexist. Existing destinations are never overwritten. No recursive copy or\ncross-volume copy. Quoted paths may contain spaces; no wildcard expansion.\nThe active Linux data disk and its parent directories are busy.\nFile manager: Ctrl-C copies, Ctrl-V pastes; choose a different name if needed.",
 "使用一次 MNFS 事务复制一个普通文件，保留稀疏空洞。\n检查源文件读取权限和目标写入权限；个人文件无需 root。\n两条路径必须属于同一个卷，目标父目录必须存在，不覆盖已有文件。\n暂不支持递归或跨卷复制。带空格的路径可加引号，不展开通配符。\n运行中的 Linux 数据盘及其上级目录被标为忙碌。\n文件管理器中 Ctrl-C 复制、Ctrl-V 粘贴；必要时填写不同的名称。",
 "cp \"/disk/home/USER/my note.txt\" \"/disk/home/USER/note copy.txt\""},
{"mv", "[kernel] mv SOURCE DESTINATION", "Rename or move within one volume", "在同一卷内重命名或移动",
 "Checks source and destination permissions. Both paths must refer to the\nsame volume; cross-volume moves are rejected. Parent must exist. Existing\ndestinations are never overwritten. Quote paths containing spaces.\nProtected paths and the active Linux disk cannot be moved. In Files,\nuse Rename, or Ctrl-X then Ctrl-V to move into another folder.",
 "同时检查源和目标权限，两者必须位于同一个卷。\n拒绝跨卷移动；目标父目录必须存在，不覆盖已有目标。带空格路径可加引号。\n受保护的路径和运行中的 Linux 数据盘不能移动。\n文件管理器中可点 Rename 重命名，或 Ctrl-X、Ctrl-V 移到其他目录。",
 "mv /disk/home/USER/a.txt /disk/home/USER/b.txt"},
{"truncate", "[kernel] truncate PATH SIZE", "Set logical file length", "设置文件逻辑长度",
 "SIZE is a decimal byte count. Own-home writes need no root. Shrinking\ndiscards the tail; extending creates a sparse zero-filled gap.\n64-bit sizes do not imply infinite storage or support in FAT.",
 "SIZE 为十进制字节数，个人目录无需 root。缩短会删除尾部，\n扩展形成读取为零的稀疏空洞。64 位大小不代表无限存储，\n也不代表 FAT 文件系统具备同样能力。", "truncate /disk/home/USER/data.bin 4096"},
{"disk", "kernel disk [status|lock|unlock]", "Control persistent-volume writes", "控制持久卷写入",
 "status (also no object) is read-only and available to normal users.\nlock/unlock require root via su. Lock affects all writers, not just\nthe terminal. Unlock never formats a disk or bypasses file ownership.",
 "status 或省略参数为只读查询，普通用户可用。\nlock/unlock 需要先 su 认证 root。锁定影响所有写入路径。\n解锁不会格式化磁盘，也不会绕过文件归属权限。", "kernel disk status"},
{"snapshot", "[kernel] snapshot save|restore|drop [/ram|/disk]", "Manage the single MNFS snapshot", "管理 MNFS 单个快照",
 "Root required; omitted volume selects /ram. save replaces the saved\nsnapshot; restore replaces current contents with saved contents; drop\nremoves the recovery point. Restore of /disk locks the session because\naccounts are restored too. Back up data before restoring.",
 "需要 root，省略卷名时选择 /ram。save 替换现有快照，restore\n将当前卷恢复为快照状态，drop 删除恢复点。\n恢复 /disk 也会恢复账号记录并锁定会话，需要重新登录。\n恢复前请备份之后新增的数据。", "kernel snapshot save /disk"},
{"gc", "[kernel] gc [/ram|/disk]", "Collect unreferenced MNFS blocks", "回收 MNFS 无引用块",
 "Root required. Omitted volume selects /ram. Reclaims blocks no longer\nreferenced by live metadata or the saved snapshot. Needs writable volume.\nThis is collection, not corruption repair or disk defragmentation.",
 "需要 root。省略卷名时为 /ram，卷必须可写。\n回收不再被当前元数据或已保存快照引用的块。\n这是空间回收，不是损坏修复或磁盘碎片整理。", "kernel gc /disk"},
{"exec", "[kernel] exec PATH", "Launch a native ELF application", "启动原生 ELF 应用",
 "No root: executable must be readable through your path policy. Only\nstatic mnOS ELF64 for the current architecture is accepted. Input files\nare limited to 64 KiB, with up to 127 image pages plus a guarded stack.\nRX, read-only and RW/NX segments may span pages; BSS starts zeroed.\nNo argv, dynamic linking, TLS or Linux syscalls. Invalid executables,\noverlapping pages and writable executable mappings are rejected.\nUse ps and kill PID to inspect/stop your applications.",
 "无需 root，但必须有读取目标文件的权限。\n仅接收当前架构的静态 mnOS ELF64，文件最大 64 KiB，\n映像最多 127 页，另有带保护页的栈。RX、只读和 RW/NX 段\n可跨多页，BSS 清零。尚无参数、动态链接、TLS 或 Linux 系统调用。\n拒绝无效文件、重叠页及可写可执行映射。\n用 ps、kill PID 查询或停止自己的程序。", "exec /ram/bin/hello"},
{"ps", "[kernel] ps", "List native processes", "列出原生进程",
 "Normal users see their own processes; root sees all. Reports PID, UID,\nrun ticks, context switches, syscall count, state and executable path.\nThe built-in graphical apps are kernel services, not these user processes.",
 "普通用户查看自己的进程，root 查看全部。\n输出 PID、UID、运行 tick、切换次数、系统调用数、状态和路径。\n内置图形应用属于内核服务，不在该用户进程列表中。", "kernel ps"},
{"kill", "[kernel] kill PID", "Stop a native user process", "停止原生用户进程",
 "PID is a decimal process ID from ps. Users may stop their own process;\nroot may stop any native user process. Invalid/missing IDs are errors.\nNo signal-number options yet. Kernel services cannot be killed here.",
 "PID 为 ps 显示的十进制进程号。普通用户可停止自己的进程，\nroot 可停止所有原生用户进程；无效或不存在的编号会报错。\n尚无信号编号选项，也不能用它终止内核服务。", "kernel kill 2"},
{"2fa", "[kernel] 2fa status|enable|disable", "Password and authenticator", "密码与验证器",
 "status shows whether your own account uses 2FA. enable verifies the\ncurrent password, shows a local QR code and Base32 manual key, and requires\na correct six-digit TOTP before saving. Use a time-based authenticator\n(SHA1, 6 digits, 30 seconds). Save all eight one-use recovery codes.\ndisable requires your password and a current code or recovery code.\nSecrets are password-encrypted with PBKDF2 and XChaCha20-Poly1305;\nplain text appears only during enrollment. Root cannot reset another\n2FA user's password through this account API. Hardware memory isolation\nand protection against a compromised kernel are not provided.",
 "status 查询本账号的双重验证状态。enable 先验证当前密码，\n然后扫码或手动输入 Base32 密钥；输入有效的六位验证码才启用。\n验证器选择基于时间、SHA1、六位、30 秒。请保存八条一次性恢复码。\ndisable 必须再次输入密码和验证码或恢复码。\n密钥由密码经 PBKDF2 派生的独立密钥加密，使用 XChaCha20-Poly1305。\n不使用 Base64 充当加密；明文仅在绑定时展示。\n已启用 2FA 的账号不能由其他 root 会话重置密码。\n当前版本没有硬件隔离，不能抵抗已被攻破的内核。", "2fa enable"},
{"whoami", "[kernel] whoami", "Current account name", "当前账号名",
 "Read-only query. Displays the authenticated session name.\nUse kernel security to also see the numeric UID and root status.",
 "只读查询，显示当前已认证会话的账号名。\n用 kernel security 同时查看数字 UID 和管理员状态。", "whoami"},
{"su", "[kernel] su", "Authenticate as root", "认证并切换至 root",
 "Requires the separate root password, not the ordinary user's password.\nInput is masked and omitted from command history/serial output.\nFailed attempts are delayed; root sessions expire after five minutes.\nUse exit to return to the previous ordinary account.",
 "输入独立的 root 密码，不能用普通用户密码代替。\n密码输入被遮挡，不进入命令历史或串口输出。\n失败后有重试延迟，root 会话五分钟后到期；exit 返回原账号。", "su"},
{"exit", "[kernel] exit", "Leave an elevated session", "退出管理员会话",
 "When root was entered through su, returns to the original ordinary\naccount. Otherwise reports that no elevated session can be left.\nThis does not shut down the computer or delete a user account.",
 "通过 su 进入 root 后返回之前的普通账号。\n没有可退出的提权会话时显示提示；不会关机或删除账号。", "exit"},
{"passwd", "[kernel] passwd [NAME]", "Change an account password", "修改账号密码",
 "Verify your current password and finish the change within 3 minutes.\nRoot can select an existing account unless it has 2FA enabled.\nEnter the new password twice at the prompts. Use at least 12 printable\nASCII characters and two character types. All characters count, even\npast 128. Backspacing beyond the editable tail requires re-entry.\nThe password is never a command argument.",
 "普通用户验证当前密码后，须在 3 分钟内完成修改。\nroot 可指定其他未启用双重验证的账号。\n按提示输入两次新密码，至少 12 个可打印 ASCII 字符，含两类字符。\n超过 128 个字符的部分也会参与校验。退格超过可编辑的末尾部分时，\n系统会提示重新输入。不要把密码写在命令中。", "passwd"},
{"useradd", "[kernel] useradd NAME", "Create a local account", "创建本地账号",
 "Root required. Prompts twice for the new password, then persists the\naccount. Existing/reserved names are rejected. Native account storage\ncurrently has 16 slots including root; full storage is reported.",
 "需要 root。交互输入两次新密码后持久保存账号。\n拒绝已存在或系统保留的名字。当前原生存储含 root 最多 16 个\n账号，容量用完会明确报错。", "useradd developer"},
{"lock", "[kernel] lock", "Lock the current session", "锁定当前会话",
 "No root required. Locks desktop and terminal immediately. Further input\ngoes to account authentication. logout is an alias. Unsaved documents\nremain in memory but are not a persistent backup.",
 "无需 root，立即锁定桌面和终端，后续输入进入账号认证。\nlogout 为别名。未保存文档仍在内存中，但不属于持久备份。", "lock"},
{"clear", "[kernel] clear", "Clear terminal output", "清空终端输出",
 "Wipes terminal scrollback in memory. Session changes do this as well.\nFiles and data already sent to a serial console are unaffected.",
 "擦除内存中的终端历史。切换账号、锁屏时也会擦除。\n不删除文件，已经发送到串口的内容无法撤回。", "clear"},
{"reboot", "[kernel] reboot", "Restart this machine", "重新启动机器",
 "Available to this signed-in local-console user. Opens the power\nconfirmation: R reboot, S power off, Escape cancel. Save documents first.\nRAM files and unsaved preferences disappear after restarting.",
 "本地已登录用户可用，打开电源确认：R 重启，S 关机，Esc 取消。\n请先保存文档；重启会丢失内存卷文件及未保存的偏好。", "kernel reboot"},
{"shutdown", "[kernel] shutdown", "Power confirmation", "关机确认",
 "Available to the signed-in local-console user. Opens the confirmation\ndialog; S powers off, R restarts, Escape cancels. Firmware support is\nrequired for power-off. No automatic shutdown timer is implemented.",
 "本地已登录用户可用，打开电源确认：S 关机，R 重启，Esc 取消。\n关机依赖固件支持，尚未实现自动关机定时器。", "kernel shutdown"},
{"tools", "tools [native|linux]", "Application environment and availability", "工具环境与可用状态",
 "native lists original tools and static ELF support. linux explains the\nDebian riscv64 guest: APT, X11 applications, private disk and VirtIO network.\nUse linux open applications for installed GUI apps, desktop for Xterm,\nor linux start for a console. mnos-gui run launches programs inside Linux.\nPackages must match riscv64/all. Linux Edition runs native AMD64/ARM64\npackages, including official VS Code and Firefox; see EDITIONS.md.",
 "native 列原生工具和静态 ELF 支持；linux 说明 Debian riscv64 客体。\n客体支持 APT、X11 图形程序、私有持久磁盘和 VirtIO 网络。\nlinux open applications 打开应用中心，open desktop 打开图形终端。\nlinux start 打开行式控制台；客体中 mnos-gui run 启动其他程序。\n客体软件包须为 riscv64/all。独立 Linux 版运行本机 AMD64/ARM64\n软件，包括官方 VS Code 和 Firefox，详见 EDITIONS.zh.md。", "tools linux"}
};
static void lines(const char *s, command_output output) {
    char line[256];
    while (*s) {
        size_t n=0;
        while (*s && *s!='\n' && n<sizeof line-1) line[n++]=*s++;
        line[n]=0; output(line); if (*s=='\n') s++;
    }
}
unsigned command_count(void) { return sizeof guide/sizeof *guide; }
const char *command_name(unsigned i) { return i<command_count()?guide[i].name:NULL; }
static const char *alias(const char *s) {
    if (!strcmp(s,"uname")) return "info";
    if (!strcmp(s,"mem")) return "memory";
    if (!strcmp(s,"pci")) return "devices";
    if (!strcmp(s,"logout")) return "lock";
    return s;
}
void command_help(const char *args, command_output output) {
    bool cn=false; const char *topic=args;
    while (*topic==' ')topic++;
    if (!strncmp(topic,"-cn",3) && (!topic[3] || topic[3]==' ')) {cn=true;topic+=3;while(*topic==' ')topic++;}
    if (!strncmp(topic,"kernel ",7)) topic+=7;
    topic=alias(topic);
    if (!*topic) {
        output(cn?"mnOS 中文帮助：help -cn 命令；help -cn all 查看全部":"mnOS command manual: help COMMAND; help all for all entries");
        output(cn?"上下键翻阅；Tab 补全。个人操作无需 root，卷管理需要 root。":"Up/Down scroll; Tab completes. Own-home work needs no root.");
        for(unsigned i=0;i<command_count();i++) {
            output(guide[i].usage); output(cn?guide[i].cn:guide[i].en);
        }
        output(cn?"/ram 临时；/disk 持久。F7 打开显示设置。":"/ram is temporary; /disk is persistent. F7 opens display settings.");
        return;
    }
    bool all=!strcmp(topic,"all"),found=false;
    for(unsigned i=0;i<command_count();i++) if(all || !strcmp(topic,guide[i].name)) {
        found=true; output(guide[i].usage); output(cn?guide[i].cn:guide[i].en);
        lines(cn?guide[i].detail_cn:guide[i].detail_en,output);
        output(cn?"示例：":"Example:"); output(guide[i].example); output("");
    }
    if(!found) output(cn?"没有此命令的帮助。输入 help -cn 查看命令目录。":"Unknown help topic. Use help for the command index.");
}
bool command_complete(char *line, size_t cap, command_output output) {
    size_t length=strlen(line),start=0;
    if (!cap || length>=cap) return false;
    if(!strncmp(line,"kernel ",7)) start=7;
    if(!strncmp(line+start,"help ",5)) {start+=5;if(!strncmp(line+start,"-cn ",4))start+=4;if(!strncmp(line+start,"kernel ",7))start+=7;}
    const char *choices[64]; unsigned n=0;
    const char *prefix=line+start;
    if(!strncmp(prefix,"display ",8)){ start+=8;choices[n++]="modes";choices[n++]="1024x768";choices[n++]="1280x720";choices[n++]="1600x900";choices[n++]="1920x1080";choices[n++]="2560x1440"; }
    else if(!strncmp(prefix,"disk ",5)){start+=5;choices[n++]="status";choices[n++]="lock";choices[n++]="unlock";}
    else if(!strncmp(prefix,"snapshot ",9)){start+=9;choices[n++]="save";choices[n++]="restore";choices[n++]="drop";}
    else if(!strncmp(prefix,"wallpaper ",10)){start+=10;choices[n++]="0";choices[n++]="1";choices[n++]="2";}
    else if(!strncmp(prefix,"tools ",6)){start+=6;choices[n++]="native";choices[n++]="linux";}
    else if(!strncmp(prefix,"linux open ",11)){start+=11;choices[n++]="terminal";choices[n++]="files";choices[n++]="processes";choices[n++]="system";choices[n++]="commands";choices[n++]="desktop";choices[n++]="packages";}
    else if(!strncmp(prefix,"linux stop ",11)){start+=11;choices[n++]="--force";}
    else if(!strncmp(prefix,"linux disable ",14)){start+=14;choices[n++]="--force";}
    else if(!strncmp(prefix,"linux restart ",14)){start+=14;choices[n++]="--force";}
    else if(!strncmp(prefix,"linux memory ",13)){start+=13;choices[n++]="auto";}
    else if(!strncmp(prefix,"linux ",6)){start+=6;choices[n++]="memory";choices[n++]="apps";choices[n++]="open";choices[n++]="convert";choices[n++]="inspect";choices[n++]="start";choices[n++]="status";choices[n++]="stats";choices[n++]="pause";choices[n++]="resume";choices[n++]="stop";choices[n++]="restart";choices[n++]="enable";choices[n++]="disable";choices[n++]="send";}
    else if(!strncmp(prefix,"system ",7)){start+=7;choices[n++]="status";choices[n++]="cpu";choices[n++]="memory";choices[n++]="processes";choices[n++]="storage";choices[n++]="security";choices[n++]="display";choices[n++]="guest";}
    else { for(unsigned i=0;i<command_count();i++) choices[n++]=guide[i].name; choices[n++]="uname";choices[n++]="mem";choices[n++]="pci";choices[n++]="logout"; }
    size_t typed=length-start,common=0;const char *first=NULL;unsigned matches=0;
    for(unsigned i=0;i<n;i++)if(!strncmp(choices[i],line+start,typed)) {
        if(!matches++){first=choices[i];common=strlen(first);}else{size_t j=0;while(j<common && first[j]==choices[i][j])j++;common=j;}
    }
    if(!matches) return false;
    if(common>typed && start+common<cap) {memcpy(line+start,first,common);line[start+common]=0;}
    if(matches==1) {size_t used=strlen(line);if(used+1<cap){line[used]=' ';line[used+1]=0;}}
    else for(unsigned i=0;i<n;i++)if(!strncmp(choices[i],line+start,typed))output(choices[i]);
    return true;
}
