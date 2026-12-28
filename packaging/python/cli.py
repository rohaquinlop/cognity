"""Console entry points for the bundled Cognity binaries."""

import os
import subprocess
import sys
from pathlib import Path


def _binary_path(name):
    binary = Path(__file__).resolve().parent / "bin" / name
    if os.name == "nt":
        binary = binary.with_suffix(".exe")
    return binary


def _run(name):
    binary = _binary_path(name)
    if not binary.is_file():
        print(
            f"cognity: missing bundled binary: {binary.name}",
            file=sys.stderr,
        )
        return 127
    command = [str(binary), *sys.argv[1:]]
    if os.name == "nt":
        return subprocess.call(command)
    os.execv(str(binary), command)
    return 127


def main():
    return _run("cognity")


def lsp_main():
    return _run("cognity-lsp")
