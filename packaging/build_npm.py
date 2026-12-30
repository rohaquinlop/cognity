#!/usr/bin/env python3
"""Build npm package directories for Cognity from installed binaries."""

import argparse
import json
import re
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAIN_TEMPLATE = Path(__file__).resolve().parent / "npm" / "main"

PLATFORMS = {
    "linux-x64": {"os": "linux", "cpu": "x64", "suffix": ""},
    "linux-arm64": {"os": "linux", "cpu": "arm64", "suffix": ""},
    "darwin-x64": {"os": "darwin", "cpu": "x64", "suffix": ""},
    "darwin-arm64": {"os": "darwin", "cpu": "arm64", "suffix": ""},
    "win32-x64": {"os": "win32", "cpu": "x64", "suffix": ".exe"},
}


def project_version():
    text = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r"project\(\s*cognity\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)", text)
    if not match:
        raise SystemExit("CMakeLists.txt must set a three-part project version")
    return match.group(1)


def platform_package_name(platform_key):
    return f"cognity-{platform_key}"


def write_json(path, data):
    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")


def repository_fields():
    return {
        "homepage": "https://github.com/rohaquinlop/cognity",
        "bugs": {"url": "https://github.com/rohaquinlop/cognity/issues"},
        "repository": {
            "type": "git",
            "url": "git+https://github.com/rohaquinlop/cognity.git",
        },
    }


def build_platform(platform_key, version, install_dir, output_dir):
    config = PLATFORMS[platform_key]
    package_name = platform_package_name(platform_key)
    package_dir = output_dir / package_name
    if package_dir.exists():
        shutil.rmtree(package_dir)
    bin_dir = package_dir / "bin"
    bin_dir.mkdir(parents=True)

    for name in ("cognity", "cognity-lsp"):
        source = install_dir / "bin" / f"{name}{config['suffix']}"
        if not source.is_file():
            raise SystemExit(f"missing installed binary: {source}")
        target = bin_dir / source.name
        shutil.copy2(source, target)
        target.chmod(0o755)

    package_json = {
        "name": package_name,
        "version": version,
        "description": f"Cognity binary for {platform_key}",
        **repository_fields(),
        "os": [config["os"]],
        "cpu": [config["cpu"]],
        "files": ["bin/"],
    }
    write_json(package_dir / "package.json", package_json)
    return package_dir


def build_main(version, output_dir):
    package_dir = output_dir / "cognity"
    if package_dir.exists():
        shutil.rmtree(package_dir)
    shutil.copytree(MAIN_TEMPLATE / "entries", package_dir / "bin")
    for script in (package_dir / "bin").glob("*.js"):
        script.chmod(0o755)
    shutil.copy2(ROOT / "README.md", package_dir / "README.md")
    shutil.copy2(ROOT / "LICENSE", package_dir / "LICENSE")

    package_json = {
        "name": "cognity",
        "version": version,
        "description": "Multi-language cognitive complexity tool",
        "license": "MIT",
        **repository_fields(),
        "keywords": [
            "cognitive",
            "complexity",
            "quality",
            "static-analysis",
            "lsp",
        ],
        "engines": {"node": ">=18"},
        "bin": {
            "cognity": "bin/cognity.js",
            "cognity-lsp": "bin/cognity-lsp.js",
        },
        "files": ["bin/"],
        "optionalDependencies": {
            platform_package_name(key): version for key in PLATFORMS
        },
    }
    write_json(package_dir / "package.json", package_json)
    return package_dir


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--platform", choices=sorted(PLATFORMS))
    group.add_argument("--main", action="store_true")
    parser.add_argument("--install-dir", type=Path)
    parser.add_argument("--output-dir", type=Path, default=Path("dist/npm"))
    args = parser.parse_args()
    if args.platform and args.install_dir is None:
        raise SystemExit("--install-dir is required with --platform")

    version = project_version()
    if args.platform:
        package_dir = build_platform(
            args.platform, version, args.install_dir, args.output_dir
        )
    else:
        package_dir = build_main(version, args.output_dir)
    print(package_dir)


if __name__ == "__main__":
    main()
