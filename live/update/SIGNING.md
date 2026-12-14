# 更新签名与密钥更换

本说明适用于 Linux 版的 APT 源、两种内核的下载目录，以及 GitHub Release 发布权限。
自研内核独立镜像不使用 APT。UEFI 安装介质的密钥请按[安装介质签名说明](../secure-media/README.md)独立管理。

## 管理员先处理旧密钥

在 GitHub 的 Settings → Secrets and variables → Actions 停用仓库级
`MNOS_APT_SIGNING_KEY` 以及其他向本仓库授予相同私钥的组织级配置。不要把旧私钥
复制到新环境。取消仍会使用旧配置的排队任务，审查历史运行、访问记录和已发布的文件。
旧分支和历史工作流仍然存在，合入新代码无法删除服务器上的旧密钥。无法确认密钥
保密性时应撤销并更换，通过独立渠道告知用户何时起停止信任旧指纹。

旧主钥指纹为 `117234CA3D793137BE651EC6D2F2944324FA4E65`。保留旧公钥的目的
是核验历史版本。新签名流程会拒绝以此身份签名。没有新信任链时保持发布关闭。
旧签名数学上通过校验，并不能证明每一份历史文件都由可信构建产生。

## 保护发布入口

1. 为 `main` 配置有效的分支保护或规则集。要求独立审查，限制直接写入、强制推送、
   删除及绕过。要求维护者审查工作流、构建脚本、发布请求和公钥文件。禁止直接向
   `resources` 和发布标签写入未审核内容。保留经过验证的发布工作流更新目录的权限。
2. 在 Settings → Environments 建立 `mnos-signing`（签名）和 `mnos-release`（发布）。
   两者都需要独立审核人，启用 Prevent self-review，关闭管理员绕过。部署分支选择
   Selected branches and tags，仅添加类型为 Branch 的 `main`，不添加标签和通配符。
   当 GitHub 计划或人员安排无法提供这些条件时，保留离线审核与签名。
3. 在独立受控环境生成全新的专用签名身份。妥善保存离线备份和撤销证书。
   在 `mnos-signing` 环境内配置密钥 `MNOS_ARCHIVE_KEY_V2` 和变量
   `MNOS_ARCHIVE_FINGERPRINT`。前者是支持批处理签名的 ASCII armored 私钥，
   后者是 40 位大写十六进制主钥指纹。不要放到仓库或组织级 Secrets，
   不要把私钥粘贴到聊天、提交记录、构建日志或发布附件。`mnos-release` 不持有签名密钥。
4. 独立核对新指纹后，只把对应的单一公钥导出为 `live/keys/mnos-archive.gpg`，
   通过受审查的更改交付。核对 GitHub 环境变量、客户端信任的主钥与实际签名者一致。
   不要把其他公钥附加进同一 keyring。客户端的 APT 和目录校验使用同一个信任根。

在环境审核页确认提交仍是受保护的 `main` 最新提交，并检查源码、构建任务和文件
来源。审核人应拒绝没有明确发布请求、构建证据不全或修改了签名步骤而未得到安全审查的
任务。环境保护依赖 GitHub 管理员正确配置。这里使用可导出的专用签名密钥，不具有
硬件密钥不可导出的保证。

## 首次轮换与后续发布

逐个复核需要保留的软件包、ISO、历史版本、文件大小、下载地址及 SHA-256。
以经过独立认证的原始构建记录为准。若旧签名身份曾经失控，不要只用旧签名认证新基线。

- 首次切换时，审核后的 `.github/runtime-release-request.json` 可以同时包含
  `version`、`previous_packages_sha256` 和 `previous_catalog_sha256`。两个摘要
  分别是复核后的原始 `Packages` 和 `catalog.json` 的 SHA-256（64 位小写十六进制）。
  摘要由独立审核人确认。没有可验证的基线时不要批准迁移。
- 发布请求的版本必须与 `live/VERSION` 一致。修改包内容或公钥需要提高版本号。
  推送经过审查的请求到 `main` 才会触发签名。手动运行 `resources.yml` 仅构建和测试。
  两个架构都必须生成 runtime、auth、full 三种包。新包需要当前提交的 GitHub 来源证明。
  已发布的同名包不能改变内容。
- `mnos-runtime` 包会写入客户端公钥。填写 `previous_packages_sha256` 时，新版本必须
  高于旧索引中的全部版本。新的 APT 索引和补丁目录只收录本次构建的六个包。
  此前的附件可供离线审计，不再提供在线回滚。旧版本需要用新公钥重新构建并分配
  新版本号后才能重新发布。请告知用户换钥会改变可回滚的版本范围。
- 后续发布只保留当前已签名索引中的历史版本。每个包的大小和摘要必须匹配。
  发布准备和发布前复核都会检查每个 `mnos-runtime` 内的公钥是否与当前公钥逐字节一致。
- 确认新的 `InRelease` 和 `catalog.json.asc` 都已发布且客户端验证通过后，
  在下一次版本请求中移除两个临时字段。日常发布直接验证上一次的签名。
  目录可在成功发布后刷新，或通过 `main` 上受审查的 `.github/catalog-release-request.json`
  单独请求刷新。新增镜像需有受保护发布流程生成的 `mnos-media.json` 和来源证明。
- 清签名元数据和 APT 分离签名由独立任务完成。它没有源码 checkout，只接收一个
  已验证来源、工作流和提交的文件。只有最后的签名步骤读取专用私钥。发布任务
  用客户端公钥再次验签，通过后上传包，最后替换 `InRelease`。跨越上传窗口的客户端
  可能暂时遇到索引不匹配，应稍后重试，不能跳过验证。

## 客户端换钥

从管理员独立认证的渠道取得新指纹和公钥，在替换前核对主钥指纹并确认只有一把主公钥。

```sh
gpg --show-keys --with-fingerprint ./mnos-archive.gpg
```

确认后，按管理员批准的维护窗口安装已核对的公钥。下载地址与密钥指纹都来自同一
未认证来源时，请停止操作。保留旧版本恢复材料供离线核验，不要把已撤销的公钥保留
在日常信任列表中。

```sh
sudo install -o root -g root -m 0644 ./mnos-archive.gpg /usr/share/keyrings/mnos-archive.gpg
sudo apt-get update
apt-cache policy mnos-runtime
mnos list patch
```

旧系统可能需要人工更换信任根才能恢复更新。不要关闭签名检查或启用 APT 的
`trusted=yes`。安装介质、网站目录快照及已安装客户端需分别更新。

## 验收

在安装了 Bash、jq、GnuPG、gpgv、apt-utils 和 dpkg 的 Linux 主机上运行以下检查。

```sh
bash .github/scripts/test-release-policy.sh
bash .github/scripts/test-release-signing.sh
bash live/tests/catalog_version.sh
```

测试使用本地响应和临时密钥，不访问真实签名密钥。`live/tests/updates.sh` 还会在
一次性容器中用 APT 和 dpkg 执行换钥、旧版本拒绝、同一公钥下的回滚和再次升级。
管理员还需要在 GitHub 上实际
核对两套环境的审核及分支限制，确认手动构建不会请求签名，生产签名和发布分别需
审核，客户端能以新的公钥验证两个架构的索引，并在替换文件时拒绝安装。
