# 使用本次 mnOS 自研版

[English](EDITIONS.md)

本次 AMD64、ARM64 ISO 安装的是原创 C／汇编 mnOS 内核和原生图形桌面。
请选择与机器 CPU 对应的镜像。随附的 Linux 环境在 mnOS 内部运行，默认关闭，
首次开启需要确认。独立 Linux Edition 启动 Debian Linux，属于另一份下载。

这是完整离线镜像：安装器、原生系统、Linux 内核、Debian riscv64 文件系统和
随附软件已包含在内。通过 APT 添加软件需要网络。CI 使用 4 GiB 内存和空白
16 GiB 磁盘安装，随后移除 ISO，再从安装好的磁盘启动。

## 打开图形软件和工具

在原生终端输入 `linux open applications`，确认后打开可搜索的应用中心。
`linux open desktop` 打开图形终端 Xterm；`linux start` 打开行式 Linux
控制台。F5 返回宿主。软件解释较慢，首次启动大型软件尤其明显；本次实际
CI 耗时见 [PERFORMANCE.md](PERFORMANCE.md)。

也可在原生终端直接输入 `linux open org.xfce.mousepad.desktop`。
在 Linux 中用 `mnos-gui list` 查询其他已安装应用的桌面 ID。此命令启动应用，
不会自动安装软件，也不会转换不兼容的 CPU 指令或系统调用。

安装用 `linux convert 包名` 或 `linux convert /root/app.deb`；
`linux inspect /root/app.deb` 只检查 DEB。路径属于 Linux 客体，
请先在 Linux 里下载文件。应用中心的安装窗口也可输入包名或选择客体 DEB。
C++ 编写的 `mnos-convert` 检查架构，由 APT 解决依赖并安装，随后列出
桌面启动条目。本地包保留信任确认，APT 保留事务确认。这里的转换是导入
客体，不是把机器指令或 Linux 系统调用转换成原生 ABI。

在 Linux 终端中使用：

```sh
mnos-gui list
mnos-gui show network
mnos-tools list
mnos-tools packages
mnos-tools check
mnos-tools help nmap
mnos-gui open firefox-esr.desktop
apt update
apt install 包名
mnos-convert inspect ./app.deb
mnos-convert install ./app.deb
mnos-convert apps 包名
apt list --installed
```

点击工具图标会在 Xterm 打开工具自己的帮助。nano 等全屏程序请在 Xterm
运行。`help` 默认英文，`help -cn` 中文。实际工具清单和软件包版本分别见
`TOOLKIT-CHECK.tsv`、`DEBIAN-PACKAGES.tsv`，构建和验证说明见 `GUEST_BUILD.md`。
保留上游工具必需的依赖，包括 GDB 使用的 Python 库；mnOS 新增程序使用 C/C++。

## 内存与数据保存

开启客体前用 `linux memory 768` 请求 768 MiB；`linux memory auto` 根据宿主
空闲内存自动分配，上限为 1 GiB。`linux status` 查看状态。每位用户有独立的
8 GiB 稀疏数据文件。请先在 Linux 中执行 `poweroff`，再执行 `linux stop`；
强制停止可能丢失未保存的数据。`linux pause`／`linux resume` 保留内存。
关闭窗口不会停止后台任务；退出登录会停止客体、清除内存，并保留数据盘。

## 兼容范围

原生 `exec PATH` 支持最大 64 KiB 的静态 mnOS ELF64 文件，映像最多 127 页，
另有带保护页的栈。RX、只读和 RW 段分别设置权限；此 ABI 尚无动态链接器或
Linux 系统调用。普通用户可用 `ps`、`kill PID` 管理自己的原生程序。

客体使用单核 RV64GC 软件解释器，支持 X11，没有硬件虚拟化或 3D 加速。
APT 支持 riscv64/all 软件包，官方 AMD64／ARM64 VS Code DEB 不能在此运行，
这些包请使用独立 Linux Edition。解释器目前仍是有边界检查的宿主内核组件，
没有隔离成独立原生用户进程，也不具备安全认证。本预览不作为高性能生产
服务器发行版。ARM64 QEMU virt/UEFI 测试不代表已支持苹果虚拟化框架或全部 ARM 板。

密码与可选验证器设置见 `AUTHENTICATION.md`。Native 摄像头预览不提供人脸登录。
创建账号需要安全随机源：CPU RNG、VirtIO RNG，或支持的 UEFI RNG／TPM 服务。
实体机是否具备相应服务，需要根据设备确认。

出现 bug 或硬件兼容性问题时，可以使用 `support`，或联系
report.mnos@proton.me、wrmfwv@163.com。反馈时请附 ISO 文件名及相关日志。
