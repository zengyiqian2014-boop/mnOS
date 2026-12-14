# 自研内核的 UEFI 验签安装

常规安装镜像使用未签名的 EFI 文件。需要 Secure Boot 时，可以在受控设备上用自己的
密钥制作独立镜像。AMD64 和 ARM64 采用同一流程。此处只描述 mnOS 自研内核，
不适用于另一个 Linux 发行版或 GRUB 双启动介质。

## 验证范围

固件先验证安装器。安装器内嵌已签名的 mnOS 启动文件，安装时将原始字节写入
目标盘的 EFI 系统分区并读回比对。移除 ISO 后，固件再验证硬盘上的 EFI 文件。
AMD64 的原生 ELF 内核封装在启动文件中，ARM64 内核本身是 EFI 可执行文件。
两个入口都要求 `SecureBoot=1` 且 `SetupMode=0`。读取失败或状态异常即停止。

`kernel security` 中的 `enforced by UEFI at launch` 表示执行了强制检查的启动入口。
`unverified boot path` 表示没有这项保证。此信息仅供本机诊断。不能用于远程证明
或授予权限，也不能替代用户登录。磁盘上的 MNFS 用户数据没有加密或完整性封印。
此流程没有提供版本防回退，不能防御已失陷的固件或获授权的其他启动程序。

## 管理员准备

- 首次验证请使用空白虚拟磁盘。输入 `ERASE` 会清除目标盘上的所有内容。
- 使用自己的专用 EFI 证书和另外一套完整 ISO 签名密钥。仅将 EFI **公钥证书**
  按设备厂商的管理流程登记到目标固件的信任库，保留原有平台密钥和恢复方案。
  保持 Secure Boot 启用并妥善管理其他受信任的加载器和撤销列表。
- 在固定且已审核的构建目录编译。构建机准备 `native/Builder.Dockerfile`
  中的工具以及 `sbsigntool`、`openssl`。私钥始终留在独立签名机，禁止复制到
  GitHub Actions、构建目录、ISO 或附件。以下路径为示例，按实际交接目录替换。
- 签名前独立审核构建来源、配置和请求的 SHA-256。每个签名都对应特定文件，
  源码、版本、编译器、架构或构建选项变化时，重新执行整个流程。

## 两次交接

**1. 构建机生成系统启动文件。** 在仓库的 `native/` 目录运行。ARM64 把
`amd64` 改为 `arm64`。下面的命令构建纯原生桌面，保持三个阶段的参数一致。

```sh
arch=amd64
export GUEST=0 FLAVOR=full
out="build/secure/$arch"
sh installer/build.sh secure-payload "$arch"
```

将输出的 `system.unsigned.efi` 和经独立审核的摘要交给签名机。在签名机的单独
工作目录核对摘要后签名，送回 `system.pk7` 和可信公开证书 `db.crt`。

```sh
sha256sum system.unsigned.efi
sbsign --key /private/db.key --cert db.crt --detached --output system.pk7 system.unsigned.efi
```

**2. 构建机生成安装程序。** 将返回的公开材料放在 `/exchange/`（绝对路径）。
构建脚本用本地重新生成的原始字节验签，只接受匹配的分离签名。

```sh
sh installer/build.sh secure-installer "$arch" /exchange/db.crt /exchange/system.pk7
```

把 `installer.unsigned.efi` 交给签名机，再次确认本次安装程序包含已审核的启动文件。

```sh
sha256sum installer.unsigned.efi
sbsign --key /private/db.key --cert db.crt --detached --output installer.pk7 installer.unsigned.efi
```

**3. 构建机封装。** 送回第二份签名，生成镜像，并从 ISO 读回 ESP 中的安装程序验签。

```sh
sh installer/build.sh secure-iso "$arch" /exchange/db.crt /exchange/system.pk7 /exchange/installer.pk7
sha256sum "$out/mnOS-native-secure-$arch.iso"
```

**4. 独立签署整个 ISO。** 签名机审核完成的 ISO 及构建记录，使用独立密钥，
覆盖启动文件以外的元数据。分发 ISO 与 `.sig`，经独立可信渠道交付两个公钥的指纹。

```sh
image=mnOS-native-secure-amd64.iso
openssl dgst -sha256 -sign /private/media.key -out "$image.sig" "$image"
openssl pkey -in /private/media.key -pubout -out media.pub
```

客户机先核对 `media.pub`、`db.crt` 的指纹并将文件保存在本地可信目录。
可以用以下命令在写入 U 盘前核对完整签名、内核种类、架构和 ESP 中的安装器。
请对照输出的 SHA-256 确认最终写入的字节。与镜像一同下载的校验表只能发现传输错误。

```sh
arch=amd64
image="mnOS-native-secure-$arch.iso"
sh installer/verify-media.sh "$arch" "$image" "$image.sig" media.pub db.crt
```

## 回归测试

在独立的 Debian 构建容器中，另装 `sbsigntool openssl python3-virt-firmware`。
最后一个包只为虚拟机生成测试用固件变量。自研程序使用 C、C++ 和汇编，测试工具和
私钥都不进 ISO。运行 `bash tests/secure_boot.sh amd64` 和
`bash tests/secure_boot.sh arm64`。测试只创建临时文件，不读取宿主硬盘和固件变量。

AMD64 覆盖 Q35、OVMF、单独的 PIIX IDE 控制器。ARM64 覆盖 AAVMF、GICv3、
VirtIO MMIO 与 FDT。两端都实际完成安装、移除镜像、创建账号、从硬盘进入原生
桌面，并核对磁盘上的 EFI 文件。测试还会更换信任证书或关闭 Secure Boot，
验证安装器和硬盘启动都被拒绝。临时证书只用于测试，测试镜像不对外发布。

同一份签名 ISO 分别作为光盘和 8 GiB 模拟 U 盘启动。U 盘场景只给 USB 设备设置
启动顺序，避免固件预先连接目标硬盘。安装器请求固件连接内核能驱动的存储控制器，
排除启动盘及其分区。按 `R` 重新枚举磁盘。确认页显示同一块盘的编号、容量和接口。
只有准确输入 `ERASE` 并按 Enter 才会继续。写入前再次核对设备路径、介质编号和容量。
检测到更换或读盘失败时，请按 Esc 返回并重新核对。磁盘没有提供可靠介质更换通知时，
不能单靠固件路径和编号区分同一插槽的两块同型号硬盘。安装期间请勿拔插目标盘。

安装器默认在校验 GPT、ESP 分区、启动文件内容和 MNFS 后将 mnOS 置于启动顺序首位。
在选盘页按 `U` 可保留原顺序。启动项记录所选控制器、分区 GUID 和当前架构的
EFI 路径。安装器仅复用内容完全相同的启动项，或新建空闲的 `Boot####` 项。
写入时保留其他系统的启动项及先后顺序，并回读核对 `BootOrder` 与选中的记录。
它不会写入 `BootNext` 或固件信任数据库。固件变量不可写、空间不足或校验失败时，
请关闭计算机，移除安装介质后从固件菜单选择目标盘。部分虚拟机重启后会重置固件变量。
签名测试用光盘检查保留原顺序，用 U 盘检查新增启动项，两者都会读回固件变量。
另一个测试让 QEMU 对空白目标盘的写请求返回 I/O 错误，核对失败提示及没有新增启动项。

无串口测试直接读取 QEMU 的屏幕画面，按键完成安装，拔出镜像后输入新用户名并进入
密码页。两种架构还会按 `B` 进入试用，检查整块空白测试盘仍为零。试用时如果接入了
已有的 MNFS 分区，内核仍可识别该分区。ARM64 分别测试固件 USB 键盘和现代
VirtIO MMIO 键盘，后者的[固件接口范围](../arch/arm64/README.md)有限。安装器移交
控制权前会复位自行接管的键盘。若复位未获确认，将保留共享内存并停止移交。

上述测试使用空白虚拟盘。AMD64 内核需要兼容模式 IDE，ARM64 需要 VirtIO MMIO。
当前 USB 支持用于从安装介质启动。SATA AHCI、NVMe 和 USB 硬盘仍不属于这些测试覆盖
的系统安装目标。运行 `make installer-storage-test` 可以用模拟固件检查设备筛选、介质
切换、扇区范围和异常退出。
