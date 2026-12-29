#!/usr/bin/env python3
"""Run an initialize handshake against an installed cognity-lsp entry point."""

import json
import subprocess
import sys


def frame(message):
    body = json.dumps(message).encode("utf-8")
    return b"Content-Length: %d\r\n\r\n" % len(body) + body


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: lsp_smoke.py <cognity-lsp path>")
    messages = [
        {
            "jsonrpc": "2.0",
            "id": 1,
            "method": "initialize",
            "params": {"capabilities": {}},
        },
        {"jsonrpc": "2.0", "method": "initialized", "params": {}},
        {"jsonrpc": "2.0", "id": 2, "method": "shutdown", "params": None},
        {"jsonrpc": "2.0", "method": "exit"},
    ]
    payload = b"".join(frame(message) for message in messages)
    result = subprocess.run(
        [sys.argv[1]], input=payload, capture_output=True, timeout=30
    )
    stdout = result.stdout.decode("utf-8", errors="replace")
    stderr = result.stderr.decode("utf-8", errors="replace")
    if result.returncode != 0:
        raise SystemExit(f"cognity-lsp exited with {result.returncode}: {stderr}")
    for needle in ('"name":"cognity-lsp"', '"capabilities"'):
        if needle not in stdout:
            raise SystemExit(f"initialize response is missing {needle}: {stdout}")
    print("cognity-lsp initialize smoke test passed")


if __name__ == "__main__":
    main()
