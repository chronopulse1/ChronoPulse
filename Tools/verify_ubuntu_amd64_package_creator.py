#!/usr/bin/env python3
"""Static checks for the Ubuntu amd64 self-contained package creator."""
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
CMAKE = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
GENERIC = (ROOT / "Packaging/Linux/build_linux_deb.sh").read_text(encoding="utf-8")
WRAPPER = (ROOT / "Packaging/Linux/build_ubuntu_amd64_deb.sh").read_text(encoding="utf-8")
README = (ROOT / "Packaging/Linux/README_Ubuntu_amd64_Installer.md").read_text(encoding="utf-8")

checks = {
    "generic Linux CMake package option": "CHRONOPULSE_LINUX_DEB" in CMAKE,
    "Raspberry Pi option remains compatible": "CHRONOPULSE_RASPBERRY_PI_DEB" in CMAKE,
    "configurable Debian package release": "CHRONOPULSE_DEB_RELEASE" in CMAKE,
    "Ubuntu target profile": "ubuntu-amd64)" in GENERIC,
    "Qt x86-64 kit discovery": 'QT_KIT_GLOB="gcc_64"' in GENERIC,
    "amd64 architecture check": '"${ARCHITECTURE}" != "amd64"' in GENERIC,
    "x86-64 machine check": '"$(uname -m)" != "x86_64"' in GENERIC,
    "Ubuntu host check": '"${ID:-}" != "ubuntu"' in GENERIC,
    "Ubuntu output directory": "Output/Installers/Ubuntu-amd64" in GENERIC,
    "generic CMake package flag": "-DCHRONOPULSE_LINUX_DEB=ON" in GENERIC,
    "ELF x86-64 validation": '"x86-64"' in GENERIC and '"ELF 64-bit"' in GENERIC,
    "package architecture validation": "dpkg-deb --field" in GENERIC,
    "Qt platform plugin validation": "plugins/platforms" in GENERIC,
    "SQLite plugin validation": "libqsqlite.so" in GENERIC,
    "all unused SQL plugins excluded": all(name in (ROOT / "Packaging/Linux/deploy_qt_runtime.cmake.in").read_text(encoding="utf-8") for name in ("qsqlibase", "qsqlmimer", "qsqloci", "qsqlmysql", "qsqlodbc", "qsqlpsql")),
    "SQLite-only post-deploy whitelist": "_chronopulse_sql_driver_dir" in (ROOT / "Packaging/Linux/deploy_qt_runtime.cmake.in").read_text(encoding="utf-8"),
    "package rejects optional SQL drivers": "Only libqsqlite.so is permitted" in GENERIC,
    "checksum generation": "sha256sum" in GENERIC,
    "thin Ubuntu wrapper": "--target ubuntu-amd64" in WRAPPER,
    "Intel and AMD documentation": "Intel or AMD" in README and "separate Intel package is\nnot required" in README,
}

failed = [name for name, ok in checks.items() if not ok]
for name, ok in checks.items():
    print(f"{'PASS' if ok else 'FAIL'}: {name}")

if failed:
    print(f"\n{len(failed)} check(s) failed.", file=sys.stderr)
    sys.exit(1)

print(f"\nAll {len(checks)} Ubuntu amd64 package-creator checks passed.")
