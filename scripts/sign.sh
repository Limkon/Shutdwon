#!/usr/bin/env bash
# 在 Linux/CI 上使用 osslsigncode 为 ShutdownTray.exe 签名（可选工具）。
# 用法: ./scripts/sign.sh build/Release/ShutdownTray.exe cert.pfx "$PFX_PASSWORD"
# 说明: 生产环境推荐在 Windows 上用 signtool（scripts/sign.ps1）以获得
#       完整的时间戳 / 硬件令牌支持；此处为跨平台 CI 的备用方案。
set -euo pipefail

EXE="${1:?usage: sign.sh <exe> <cert.pfx> [password]}"
PFX="${2:?usage: sign.sh <exe> <cert.pfx> [password]}"
PASS="${3:-}"

if ! command -v osslsigncode >/dev/null 2>&1; then
    echo "osslsigncode 未安装：Debian/Ubuntu 可 apt-get install osslsigncode，macOS 可 brew install osslsigncode" >&2
    exit 1
fi

osslsigncode sign \
    -pkcs12 "$PFX" ${PASS:+-pass "$PASS"} \
    -n "Shutdown Assistant" \
    -i "https://example.com" \
    -ts "http://timestamp.digicert.com" \
    -h sha256 \
    -in "$EXE" -out "$EXE.signed"

mv "$EXE.signed" "$EXE"
osslsigncode verify "$EXE"
echo "签名完成。"
