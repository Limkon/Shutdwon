#!/usr/bin/env python3
"""统一更新版本号：CMakeLists.txt 的 project(VERSION) / resource.rc 的 FILEVERSION
以及源码里的版本字符串。

用法: python scripts/bump-version.py 1.0.1
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def main():
    if len(sys.argv) != 2 or not re.fullmatch(r"\d+\.\d+\.\d+", sys.argv[1]):
        print(__doc__)
        return 1
    ver = sys.argv[1]
    major, minor, patch = ver.split(".")
    dotted4 = f"{major},{minor},{patch},0"

    cm = ROOT / "CMakeLists.txt"
    text = cm.read_text(encoding="utf-8")
    text = re.sub(r"project\(ShutdownAssistant VERSION [\d.]+", f"project(ShutdownAssistant VERSION {ver}", text)
    cm.write_text(text, encoding="utf-8")

    rc = ROOT / "resources/resource.rc"
    text = rc.read_text(encoding="utf-8")
    text = re.sub(r"FILEVERSION\s+[\d,]+", f"FILEVERSION     {dotted4}", text)
    text = re.sub(r"PRODUCTVERSION\s+[\d,]+", f"PRODUCTVERSION  {dotted4}", text)
    text = re.sub(r'VALUE "FileVersion",\s+"[\d.]+"', f'VALUE "FileVersion",      "{ver}.0"', text)
    text = re.sub(r'VALUE "ProductVersion",\s+"[\d.]+"', f'VALUE "ProductVersion",   "{ver}.0"', text)
    # 关于对话框显示的版本号（STRINGTABLE）
    text = re.sub(r'(IDS_APP_VERSION\s+".*?v)[\d.]+"', rf'\g<1>{ver}"', text)
    rc.write_text(text, encoding="utf-8")

    print(f"版本号已更新为 {ver}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
