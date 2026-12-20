#!/usr/bin/env python3
"""将 MonitoringDataConverter 的 Release 构建打包为 ZIP。

用法：
    python3 scripts/package.py [--build] [--version X]

默认要求已存在当前平台的 Release 可执行文件；加 --build 会先调用 xmake 构建。
"""

from __future__ import annotations

import argparse
import platform
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path


ROOT = Path(__file__).resolve().parent.parent


def project_version() -> str:
    text = (ROOT / "xmake.lua").read_text(encoding="utf-8")
    match = re.search(r'set_version\("([^"]+)"\)', text)
    if not match:
        raise SystemExit("无法从 xmake.lua 读取版本")
    return match.group(1)


def platform_tag() -> str:
    system = platform.system().lower()
    machine = platform.machine().lower()
    if system == "windows":
        system = "windows"
    elif system == "darwin":
        system = "macos"
    return f"{system}-{machine}"


def binary_path() -> Path:
    system = platform.system().lower()
    machine = platform.machine().lower()
    exe = "monitoring_data_converter.exe" if system == "windows" else "monitoring_data_converter"
    return ROOT / "build" / system / machine / "release" / exe


def build_if_requested(do_build: bool) -> None:
    if not do_build:
        return
    xmake = shutil.which("xmake")
    if not xmake:
        raise SystemExit("未找到 xmake；请安装 xmake 并先构建 Release 版本")
    subprocess.run([xmake, "f", "-m", "release", "-y"], cwd=ROOT, check=True)
    subprocess.run([xmake, "build", "monitoring_data_converter"], cwd=ROOT, check=True)


def collect_files(binary: Path) -> list[tuple[Path, str]]:
    files: list[tuple[Path, str]] = [(binary, binary.name)]
    files.append((ROOT / "README.md", "README.md"))
    files.append((ROOT / "docs" / "formats.md", "docs/formats.md"))
    for name in (
        "1.20261220_monitoring_data_converter_implementation_report.md",
        "2.20261220_monitoring_data_converter_refinement_report.md",
        "3.20261220_monitoring_data_converter_validity_refinement_report.md",
    ):
        doc = ROOT / "docs" / "dev" / name
        if doc.is_file():
            files.append((doc, "docs/dev/" + doc.name))
    gui_doc = ROOT / "docs" / "validation" / "gui_launch_20261220.md"
    if gui_doc.is_file():
        files.append((gui_doc, "docs/validation/" + gui_doc.name))
    gui_png = ROOT / "docs" / "validation" / "gui_launch_empty_20261220.png"
    if gui_png.is_file():
        files.append((gui_png, "docs/validation/" + gui_png.name))
    files.append((ROOT / "licenses" / "THIRD_PARTY.md", "licenses/THIRD_PARTY.md"))
    rest_license = ROOT / "licenses" / "REST-data-MIT.txt"
    if rest_license.exists():
        files.append((rest_license, "licenses/REST-data-MIT.txt"))
    implot_license = ROOT / "third_party" / "implot" / "LICENSE.txt"
    if implot_license.exists():
        files.append((implot_license, "licenses/ImPlot-LICENSE.txt"))
    for path in files:
        if not path[0].is_file():
            raise SystemExit(f"缺少打包文件: {path[0]}")
    return files


def runtime_dependencies(binary: Path) -> str | None:
    if platform.system().lower() != "linux":
        return None
    ldd = shutil.which("ldd")
    if not ldd:
        return None
    result = subprocess.run([ldd, str(binary)], capture_output=True, text=True, check=False)
    if result.returncode != 0:
        return None
    return (
        "MonitoringDataConverter Linux 运行依赖（ldd 输出）\n"
        "目标机器需具备 OpenGL 3 / X11 图形环境和 GTK3（用于原生文件对话框）。\n\n"
        + result.stdout
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", action="store_true", help="打包前调用 xmake 构建 Release")
    parser.add_argument("--version", help="覆盖 xmake.lua 中的版本号")
    args = parser.parse_args()

    version = args.version or project_version()
    build_if_requested(args.build)
    binary = binary_path()
    if not binary.is_file():
        raise SystemExit(
            f"未找到 Release 可执行文件: {binary}\n"
            "请先在项目目录执行 xmake f -m release && xmake build monitoring_data_converter，"
            "或传 --build。"
        )
    tag = platform_tag()
    dist = ROOT / "dist"
    dist.mkdir(exist_ok=True)
    archive = dist / f"MonitoringDataConverter-v{version}-{tag}.zip"
    files = collect_files(binary)
    deps = runtime_dependencies(binary)

    with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        root_name = f"MonitoringDataConverter-v{version}"
        for source, relative in files:
            zf.write(source, f"{root_name}/{relative}")
        if deps:
            zf.writestr(f"{root_name}/RUNTIME_DEPENDENCIES.txt", deps)
    # zipfile.write 已保留文件时间；重新写入可执行文件条目以明确 Unix 权限。
    if platform.system().lower() != "windows":
        tmp = archive.with_suffix(".zip.tmp")
        with zipfile.ZipFile(archive, "r") as src, zipfile.ZipFile(
            tmp, "w", compression=zipfile.ZIP_DEFLATED
        ) as dst:
            for info in src.infolist():
                data = src.read(info.filename)
                if info.filename == f"{root_name}/{binary.name}":
                    info.external_attr = (0o755 & 0xFFFF) << 16
                dst.writestr(info, data)
        tmp.replace(archive)

    print(f"已生成发布包: {archive}")
    print(f"包含 {len(files)} 个文件" + ("，附 RUNTIME_DEPENDENCIES.txt" if deps else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
