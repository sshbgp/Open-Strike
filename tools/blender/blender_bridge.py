#!/usr/bin/env python3
"""Run Python inside a live Blender session via the Blender Lab "MCP" extension.

The extension (Blender 5.1+, lab.blender.org) listens on localhost:9876 for
null-byte-delimited JSON requests: {"type": "execute", "code": ..., "strict_json": bool}.
Code runs on Blender's main thread; assign to `result` to return a value.

Usage:
    blender_bridge.py script.py          # run a file
    blender_bridge.py -c "result = 1+1"  # run inline code
    echo "..." | blender_bridge.py -     # run stdin
"""

import argparse
import json
import socket
import sys


def run(code: str, host: str = "localhost", port: int = 9876, timeout: float = 300.0) -> dict:
    request = json.dumps({"type": "execute", "code": code, "strict_json": False}).encode() + b"\0"
    with socket.create_connection((host, port), timeout=timeout) as conn:
        conn.sendall(request)
        data = b""
        while not data.endswith(b"\0"):
            chunk = conn.recv(65536)
            if not chunk:
                break
            data += chunk
    return json.loads(data.rstrip(b"\0"))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("file", nargs="?", help="Python file to run, or - for stdin")
    parser.add_argument("-c", "--code", help="Inline Python code")
    parser.add_argument("--host", default="localhost")
    parser.add_argument("--port", type=int, default=9876)
    args = parser.parse_args()

    if args.code is not None:
        code = args.code
    elif args.file == "-":
        code = sys.stdin.read()
    elif args.file:
        with open(args.file, encoding="utf-8") as f:
            code = f.read()
    else:
        parser.error("give a file, '-' or -c CODE")

    response = run(code, args.host, args.port)
    for stream in ("stdout", "stderr"):
        if response.get(stream):
            print(response[stream], end="", file=getattr(sys, stream))
    if response.get("status") != "ok":
        print("Blender error:", response.get("message", response), file=sys.stderr)
        return 1
    if response.get("result") is not None:
        print(json.dumps(response["result"], indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
