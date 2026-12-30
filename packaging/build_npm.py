#!/usr/bin/env python3
"""Build npm package directories for Cognity from installed binaries."""

import argparse
import json
import re
import shutil
import sys
import tempfile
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

# Kept apart from PLATFORMS so a typo in the packaging table fails the check.
EXPECTED_PLATFORMS = {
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


def read_expected_packages():
    path = ROOT / ".github" / "expected-npm-packages.txt"
    active = []
    comments = []
    for raw_line in path.read_text(encoding="utf-8").splitlines():
        line = raw_line.strip()
        if not line:
            continue
        if line.startswith("#"):
            comments.append(line)
        else:
            active.append(line)
    return active, comments


def check_expected_packages(active, comments):
    failures = []
    platform_packages = {platform_package_name(key) for key in EXPECTED_PLATFORMS}
    if "cognity" not in active:
        failures.append("expected-npm-packages.txt must list cognity")
    for name in sorted({name for name in active if active.count(name) > 1}):
        failures.append(f"expected-npm-packages.txt lists {name} more than once")
    for name in active:
        if name != "cognity" and name not in platform_packages:
            failures.append(
                f"expected-npm-packages.txt lists {name}, which has no platform entry"
            )
    paused = "\n".join(comments)
    for name in sorted(platform_packages):
        if name in active:
            continue
        pattern = rf"(?<![A-Za-z0-9-]){re.escape(name)}(?![A-Za-z0-9-])"
        if not re.search(pattern, paused):
            failures.append(
                f"expected-npm-packages.txt does not list {name} or pause it"
            )
    return failures


def check_package_metadata(version):
    failures = []
    if set(PLATFORMS) != set(EXPECTED_PLATFORMS):
        failures.append("PLATFORMS does not match the expected platform set")
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        install_dir = root / "install"
        bin_dir = install_dir / "bin"
        bin_dir.mkdir(parents=True)
        for suffix in ("", ".exe"):
            for name in ("cognity", "cognity-lsp"):
                (bin_dir / f"{name}{suffix}").touch()
        output_dir = root / "npm"

        for key, expected in EXPECTED_PLATFORMS.items():
            if key not in PLATFORMS:
                continue
            package_dir = build_platform(key, version, install_dir, output_dir)
            metadata = json.loads(
                (package_dir / "package.json").read_text(encoding="utf-8")
            )
            name = platform_package_name(key)
            expected_bin = {
                f"cognity{expected['suffix']}",
                f"cognity-lsp{expected['suffix']}",
            }
            actual_bin = {entry.name for entry in (package_dir / "bin").iterdir()}
            failures.extend(
                f"{name}: {field}"
                for ok, field in [
                    (metadata.get("name") == name, "name"),
                    (metadata.get("version") == version, "version"),
                    (metadata.get("os") == [expected["os"]], "os"),
                    (metadata.get("cpu") == [expected["cpu"]], "cpu"),
                    (actual_bin == expected_bin, "bin files"),
                ]
                if not ok
            )

        main_dir = build_main(version, output_dir)
        main = json.loads((main_dir / "package.json").read_text(encoding="utf-8"))
        expected_optional = {
            platform_package_name(key): version for key in EXPECTED_PLATFORMS
        }
        expected_bin = {
            "cognity": "bin/cognity.js",
            "cognity-lsp": "bin/cognity-lsp.js",
        }
        failures.extend(
            f"cognity: {field}"
            for ok, field in [
                (main.get("name") == "cognity", "name"),
                (main.get("version") == version, "version"),
                (
                    main.get("optionalDependencies") == expected_optional,
                    "optionalDependencies",
                ),
                (main.get("bin") == expected_bin, "bin entries"),
                ((main_dir / "README.md").is_file(), "README.md"),
            ]
            if not ok
        )
    return failures


def check_metadata():
    version = project_version()
    active, comments = read_expected_packages()
    failures = check_expected_packages(active, comments)
    failures.extend(check_package_metadata(version))
    if failures:
        for failure in failures:
            print(f"error: {failure}", file=sys.stderr)
        raise SystemExit(1)
    print(
        f"npm metadata check passed: {len(PLATFORMS)} platform packages, "
        f"{len(active)} expected packages"
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--platform", choices=sorted(PLATFORMS))
    group.add_argument("--main", action="store_true")
    group.add_argument("--check-metadata", action="store_true")
    parser.add_argument("--install-dir", type=Path)
    parser.add_argument("--output-dir", type=Path, default=Path("dist/npm"))
    args = parser.parse_args()
    if args.platform and args.install_dir is None:
        raise SystemExit("--install-dir is required with --platform")
    if args.check_metadata:
        check_metadata()
        return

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
