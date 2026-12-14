# mnOS Native Standalone · 自研内核安装版

AMD64 和 ARM64 各有一份离线安装镜像。安装后由 UEFI 启动 mnOS 的 C 和汇编内核。
镜像包含原生桌面、文件管理器、文本编辑器、终端、设置、MNFS 和本地账号服务。
镜像根目录的 `MNOS-EDITION.txt` 标明内核、架构、功能版本和是否携带 Linux 客体。
这里的 `linux_guest=0` 表示纯原生版本，无法直接运行 APT、Firefox 或 VS Code。

## 安装前

1. Intel 或 AMD 的 64 位 PC 选 `mnOS-native-standalone-amd64.iso`。支持的 AArch64
   平台选 `mnOS-native-standalone-arm64.iso`。先从可信渠道核对镜像的 SHA-256。
   同一下载目录内的哈希可发现传输错误，不能独立证明发布者身份。
2. 建议先用空白虚拟磁盘。AMD64 的测试组合是 OVMF 和 IDE，ARM64 是 UEFI、FDT
   和 VirtIO MMIO。预留 1 GiB 内存及至少 1 GiB 空白磁盘。常规镜像没有 UEFI 签名，
   要求强制 Secure Boot 的设备可按[独立签名说明](installer/SECURE-BOOT.md)制作验签版。
   普通 ARM 开发板、Apple 虚拟化和实际 PC 的兼容性需分别验证。
3. **输入 `ERASE` 确认会清除所选整块磁盘。** 确认目标盘无误且已有备份。
   完成后取出安装介质，从硬盘启动，设置普通账号和独立 root 密码。没有初始通用密码。
4. 按 F5 打开终端，输入 `kernel security` 查看启动验证状态、栈保护和当前权限。
   `help` 为英文，`help -cn` 为中文，`help -cn passwd` 查看改密流程。
   `su` 请求管理员权限，`exit` 返回原账号，`lock` 锁定会话。

## 内核和账号

- 内核 C 代码使用编译器的强栈保护。启动 CPU 尝试从可靠随机源生成本次启动的保护值，
  然后将其单独占用的 4 KiB 内核页设为只读、不可执行。检查失败会中止系统。
  保护范围由编译器选择，独立安装程序、AMD64 固件加载器、汇编和用户态 ELF 不在此保证内。
- 如果显示 `terminator only`，保护值可预测。新建账号或新设密码需要安全随机源。
  可检查 CPU 随机数功能、UEFI RNG 或 TPM。QEMU 可给 AMD64 提供
  `-device virtio-rng-pci`，给 ARM64 的 virt 机型提供 `-device virtio-rng-device`。
  驱动拒绝短读、恒定字节和明显重复的字，失败会擦除缓冲并尝试下一来源。
  这些检查不能证明随机源可信。
- 用户名为 1 至 31 个字符，以小写英文字母开头，后续允许小写字母、数字、下划线和连字符。
  新密码至少包含 12 个可打印 ASCII 字符，须满足两类字符要求。密码分段处理，超过
  128 个字符的部分也参与 PBKDF2-HMAC-SHA256 的 600,000 轮校验。退格越过可编辑区
  会要求重输，按 Esc 可取消。首次注册时取消会清除尚未保存的账号信息。
- 密码确认及验证后的改密授权分别限时 180 秒。root 会话上限为 5 分钟。
  图形版 Full 支持本地绑定 TOTP，恢复码只能用一次。纯串口不能显示绑定密钥，
  已绑定的账号仍须经过第二步。原生摄像头采集功能不提供可信人脸解锁。
- 没有可用帧缓冲时，内核能通过串口进行账号验证和终端操作。图形会话和串口共享
  登录状态。**串口可操作当前会话，只能接入可信设备。** 本地键盘命令及其同步文件输出
  不回显至串口。来自串口的命令、系统诊断和异步程序输出仍可能出现在串口记录中。
  `clear`、切换用户和锁屏会擦除内核中的终端历史，无法清除外接设备已保存的日志。
- 含 Linux 兼容环境的版本在自研内核中解释 RV64 指令。控制台保留最近 128 行，
  仅当前已登录的所属账号可以查看。停止时先擦除输入队列、控制台、客户机内存及其
  页表，再归还物理页。安装后启用的持久化磁盘会保留文件。客户机输出仍会进入串口。
  解释器和设备代码运行在宿主内核，处理不受信任的软件时请使用独立隔离环境。
  客户机组件及构建说明见 [Linux 兼容环境](guest/README.md)。

## 复测

在仓库根目录用 `native/Builder.Dockerfile` 构建测试容器。在干净的源码目录中执行
以下命令。QEMU 测试写入的是临时磁盘文件。

```sh
docker build -t mnos-native-qa -f native/Builder.Dockerfile .
docker run --rm --network none --user "$(id -u):$(id -g)" -v "$PWD/native:/native" \
  -w /native mnos-native-qa bash -ec 'bash tests/desktop_ci.sh && bash tests/efi_large.sh'
```

构建核对第三方源码哈希、保护符号和最终链接内容。两种架构分别直接链接内核的
`string.o`，检查复制和填充的 10,240 组长度、对齐和边界组合。主机测试使用 ASan、
UBSan 和 OpenSSL 对照，覆盖只读源页、不可访问的页边界、跨页取指、内存回收、
会话切换和口令边界。虚拟机测试覆盖安装与重启、认证、文件与进程权限、熵源失败、
串口登录、ARM64 多种启动配置及大 EFI 载荷。Monocypher 的版本和上游修复说明见
`native/vendor/README.md`。

本版本仍是开发预览。桌面和若干服务运行在内核内，MNFS 没有全盘加密。
请勿用它存放唯一一份重要数据。反馈兼容性问题时可附版本、设备型号和脱敏日志，
发送到 report.mnos@proton.me 或 wrmfwv@163.com。请勿附密码、验证码或恢复码。
