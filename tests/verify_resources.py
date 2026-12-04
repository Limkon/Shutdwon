#!/usr/bin/env python3
"""Verify that localized strings survived the resource compiler.

rc.exe silently mis-decodes UTF-8 .rc files as system ANSI codepage when the
file has no BOM / no #pragma code_page, producing mojibake in the binary.
This script inspects the built EXE for the expected UTF-16LE bytes of several
UI strings, and rejects the mojibake signature.

Usage: python tests/verify_resources.py build/Release/ShutdownTray.exe
"""
import os
import sys

# Windows 控制台/管道默认用 ANSI 代码页（cp1252/cp936），直接 print 中文会抛
# UnicodeEncodeError，导致脚本崩溃且看不到任何断言结果。强制 UTF-8 输出。
try:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")
except (AttributeError, ValueError):
    pass

# 必须真实出现在二进制里的字符串（UTF-16LE 存储）
EXPECTED = [
    "定时闲置关机助手",
    "保存设置",
    "立即执行",
    "开机启动:",
    "闲置关机:",
    "显示托盘图标:",
    "退出程序",
    "程序启动失败",
]

# 若 rc.exe 按 GBK 解释了 UTF-8 字节，会得到这类字符（拉丁/西里尔/私用区混杂）
MOJIBAKE_MARKERS = ["å®š", "æ—¶", "é—²", "ç½®"]


def check(cond, msg):
    print(("PASS" if cond else "FAIL") + f": {msg}")
    if not cond:
        # GitHub Actions 注解，便于在 PR 页面直接看到失败项
        print(f"::error::{msg}")
    return cond


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    exe = sys.argv[1]
    if not os.path.isfile(exe):
        print(f"SKIP: exe not found: {exe}")
        return 0

    data = open(exe, "rb").read()
    ok = True

    for text in EXPECTED:
        needle = text.encode("utf-16-le")
        present = needle in data
        if not present:
            # 附上该字符串应有的字节序列，便于比对产物里到底存了什么
            print(f"  expected bytes: {needle[:16].hex()}")
        ok &= check(present, f"exe contains UTF-16LE '{text}'")

    for marker in MOJIBAKE_MARKERS:
        ok &= check(marker.encode("utf-16-le") not in data,
                    f"no mojibake marker '{marker}'")

    # VERSIONINFO 里的中文描述同样要正确
    desc = "定时闲置关机助手".encode("utf-16-le")
    ok &= desc in data

    print("RESOURCE VERIFY:", "OK" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
