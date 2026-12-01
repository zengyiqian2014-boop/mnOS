#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Report measured CI wall times; do not infer speed from instruction counts.
set -eu
test "$#" = 2
evidence=$1
output=$2
measure() {
    awk -v prefix="$2" '
        index($0,prefix)==1 {
            value=substr($0,length(prefix)+1)
            if(value !~ /^[0-9]+$/) bad=1
            count++
        }
        END { if(bad || count!=1) exit 1; print value }
    ' "$1"
}
table='| 宿主架构 | Firefox 冷启动及绘图 | APT 更新 | APT 安装 |
| --- | ---: | ---: | ---: |'
for arch in amd64 arm64; do
    log="$evidence/guest-validation-$arch.log"
    grep -q "^DESKTOP PASS $arch:" "$log"
    firefox=$(measure "$log" 'Firefox startup and rendering elapsed seconds ')
    update=$(measure "$log" 'APT update elapsed seconds ')
    install=$(measure "$log" 'APT install elapsed seconds ')
    table="$table
| $arch | $firefox 秒 | $update 秒 | $install 秒 |"
done
# Publish only after both complete logs have valid, unique measurements.
cat > "$output" <<EOF
### 本次 CI 实测耗时

$table

数据来自本次发行的完整安装测试，包含等待和网络耗时；这不是实体硬件性能基准。
两种宿主都在原生 mnOS 内解释执行单核 RV64 Linux；外层 QEMU 使用何种加速方式见验证日志。
Firefox 一栏包含首次启动、显示窗口和 JavaScript 绘图。软件解释存在明显开销，不能视作高速硬件虚拟化。
EOF
