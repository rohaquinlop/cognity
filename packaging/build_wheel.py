#!/usr/bin/env python3
"""Build a platform-specific Cognity wheel from installed binaries."""

import argparse
import base64
import hashlib
import re
import stat
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ZIP_DATE = (1980, 1, 1, 0, 0, 0)


def project_version():
    text = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r"project\(\s*cognity\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)", text)
    if not match:
        raise SystemExit("CMakeLists.txt must set a three-part project version")
    return match.group(1)


def os_classifier(platform_tag):
    if platform_tag.startswith("manylinux"):
        return "Operating System :: POSIX :: Linux"
    if platform_tag.startswith("macosx"):
        return "Operating System :: MacOS"
    if platform_tag.startswith("win"):
        return "Operating System :: Microsoft :: Windows"
    raise SystemExit(f"unknown platform tag: {platform_tag}")


def wheel_metadata(version, readme, platform_tag):
    headers = [
        "Metadata-Version: 2.1",
        "Name: cognity",
        f"Version: {version}",
        "Summary: Multi-language cognitive complexity tool",
        "Home-page: https://github.com/rohaquinlop/cognity",
        "Project-URL: Repository, https://github.com/rohaquinlop/cognity",
        "Project-URL: Issues, https://github.com/rohaquinlop/cognity/issues",
        "Description-Content-Type: text/markdown",
        "Requires-Python: >=3.8",
        "Keywords: cognitive,complexity,quality,static-analysis,lsp",
        "Classifier: Environment :: Console",
        "Classifier: Intended Audience :: Developers",
        f"Classifier: {os_classifier(platform_tag)}",
        "Classifier: Programming Language :: Python :: 3",
        "Classifier: Programming Language :: Python :: 3 :: Only",
        "Classifier: Topic :: Software Development :: Quality Assurance",
    ]
    return "\n".join(headers) + "\n\n" + readme


def binary_names(platform_tag):
    suffix = ".exe" if platform_tag.startswith("win") else ""
    return [f"cognity{suffix}", f"cognity-lsp{suffix}"]


def add_bytes(archive, records, name, data, mode):
    info = zipfile.ZipInfo(name, date_time=ZIP_DATE)
    info.compress_type = zipfile.ZIP_DEFLATED
    info.create_system = 3
    info.external_attr = ((stat.S_IFREG | mode) & 0xFFFF) << 16
    archive.writestr(info, data)
    digest = base64.urlsafe_b64encode(hashlib.sha256(data).digest())
    digest_text = digest.rstrip(b"=").decode("ascii")
    records.append(f"{name},sha256={digest_text},{len(data)}")


def build_wheel(version, platform_tag, install_dir, output_dir):
    package_dir = Path(__file__).resolve().parent / "python"
    bin_dir = install_dir / "bin"
    readme = (ROOT / "README.md").read_text(encoding="utf-8")
    dist_info = f"cognity-{version}.dist-info"
    wheel_name = f"cognity-{version}-py3-none-{platform_tag}.whl"
    wheel_path = output_dir / wheel_name

    files = [
        ("cognity/__init__.py", (package_dir / "__init__.py").read_bytes(), 0o644),
        ("cognity/cli.py", (package_dir / "cli.py").read_bytes(), 0o644),
        (
            f"{dist_info}/METADATA",
            wheel_metadata(version, readme, platform_tag).encode("utf-8"),
            0o644,
        ),
        (
            f"{dist_info}/WHEEL",
            (
                "Wheel-Version: 1.0\n"
                "Generator: cognity-build-wheel\n"
                "Root-Is-Purelib: false\n"
                f"Tag: py3-none-{platform_tag}\n"
            ).encode(),
            0o644,
        ),
        (
            f"{dist_info}/entry_points.txt",
            (
                b"[console_scripts]\n"
                b"cognity = cognity.cli:main\n"
                b"cognity-lsp = cognity.cli:lsp_main\n"
            ),
            0o644,
        ),
        (f"{dist_info}/top_level.txt", b"cognity\n", 0o644),
    ]

    for name in binary_names(platform_tag):
        binary = bin_dir / name
        if not binary.is_file():
            raise SystemExit(f"missing installed binary: {binary}")
        files.append((f"cognity/bin/{name}", binary.read_bytes(), 0o755))

    output_dir.mkdir(parents=True, exist_ok=True)
    records = []
    with zipfile.ZipFile(wheel_path, "w") as archive:
        for name, data, mode in files:
            add_bytes(archive, records, name, data, mode)
        record_name = f"{dist_info}/RECORD"
        records.append(f"{record_name},,")
        record_info = zipfile.ZipInfo(record_name, date_time=ZIP_DATE)
        record_info.compress_type = zipfile.ZIP_DEFLATED
        record_info.create_system = 3
        record_info.external_attr = (stat.S_IFREG | 0o644) << 16
        archive.writestr(record_info, "\n".join(records) + "\n")
    return wheel_path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install-dir", type=Path, required=True)
    parser.add_argument("--platform", required=True)
    parser.add_argument("--output-dir", type=Path, default=Path("dist"))
    args = parser.parse_args()
    if not args.platform or "/" in args.platform or " " in args.platform:
        raise SystemExit(f"invalid platform tag: {args.platform}")
    wheel = build_wheel(
        project_version(), args.platform, args.install_dir, args.output_dir
    )
    print(wheel)


if __name__ == "__main__":
    main()
