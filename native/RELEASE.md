# mnOS Native 0.14 · 测试镜像

AMD64 和 ARM64 均启动 mnOS 自研内核。每个 Actions 测试包只有一个架构的一张图形安装 ISO。选择机型对应的架构，再选择需要的内容。

| 包名 | 内含功能 |
| --- | --- |
| native-full | 自研桌面、编辑器、终端、密码与可选验证器登录。无 Linux 客体。 |
| native-lite | 自研桌面和密码登录。无额外认证方式和 Linux 客体。 |
| native-apps | 自研桌面，另含离线 Linux 客体、APT、Firefox ESR 和 Mousepad。首次启动应用须确认，默认关闭。 |

[从官网下载测试镜像](https://mnos.micronull.cn/#native-builds) · [查看纯自研版构建](https://github.com/zengyiqian2014-boop/mnOS/actions/workflows/native-desktop.yml?query=branch%3Amain+event%3Apush) · [查看应用版构建](https://github.com/zengyiqian2014-boop/mnOS/actions/workflows/native-linux-guest.yml?query=branch%3Amain+event%3Apush)

## 先在虚拟机试用

1. 解压后用 `sha256sum -c SHA256SUMS` 校验文件，macOS 可用 `shasum -a 256 -c SHA256SUMS`。工作流页面的 SHA-256 对应整个 ZIP，包内的校验值对应解压出的文件。
2. 创建一台全新的 UEFI 虚拟机和空白磁盘。AMD64 使用 QEMU、OVMF 和 IDE 磁盘。ARM64 使用 QEMU virt、AAVMF、VirtIO MMIO 磁盘及设备树。应用版建议至少 4 GiB 内存、16 GiB 磁盘。普通测试介质未做生产 Secure Boot 签名。
3. 从匹配架构的 ISO 启动。核对磁盘型号、容量和目标，确认后才输入 `ERASE`。**这会清除目标磁盘上的数据。** 安装完成后移除 ISO，从磁盘启动，创建账号。
4. 在终端使用 `help` 查看英文说明，`help -cn` 查看中文说明。应用版用 `linux open applications` 进入应用中心。客体支持 riscv64 和 all 包，不能直接运行 AMD64、ARM64 的 Linux 二进制文件。关闭前在客体内执行 `poweroff`。

本次更新改进了安装目标核对、写入与回读进度、无串口登录、ARM64 输入和时间同步。自研桌面会按镜像实际内容显示 Linux 应用可用性。应用版测试要求 Firefox 连续两次绘出完整的画面。

## 构建来源与限制

`SOURCE_COMMIT.txt` 是构建提交，`BUILD.txt` 指向同一次测试记录。纯自研版附带源代码。应用版的完整对应源码、包清单与测试记录在同一次运行的 `native-linux-guest-release` 归档中。测试归档有有效期，下载需要登录 GitHub。测试包不进入已签名的系统更新目录。

These are unsigned UEFI installation images for testing in a new virtual machine. Check the architecture and the target before typing ERASE. Installation destroys the contents of the selected disk. Unmount the ISO after installation. See BUILD.txt for the exact Actions run and sources. No warranty.
