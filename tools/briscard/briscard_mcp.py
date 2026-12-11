#!/usr/bin/env python3
"""MCP server (stdio, no dependencies) exposing the game and Wrench automation ports as tools."""
import json
import sys

sys.path.insert(0, __import__("os").path.dirname(__file__))
import briscard_ctl as ctl  # noqa: E402

TOOLS = [
    {"name": "game", "description": "Send one line to the running game (started with --control): "
     "'state' returns the local player as JSON; any other line runs as a console command and returns its output.",
     "inputSchema": {"type": "object", "properties": {"command": {"type": "string"}}, "required": ["command"]}},
    {"name": "wrench", "description": "Send one command to the running Wrench editor: state, objects, "
     "inspect <glb>, clip <name>, time <seconds>, play, pause, select <id>, open <map>, save, quit.",
     "inputSchema": {"type": "object", "properties": {"command": {"type": "string"}}, "required": ["command"]}},
    {"name": "launch", "description": "Start 'game' or 'wrench' with its control port open and wait until it answers.",
     "inputSchema": {"type": "object", "properties": {"app": {"enum": ["game", "wrench"]},
                                                      "args": {"type": "array", "items": {"type": "string"}}},
                     "required": ["app"]}},
]


def call(name, args):
    if name == "launch":
        return ctl.launch(args["app"], args.get("args", []))
    return ctl.send(name, args["command"])


def main():
    for line in sys.stdin:
        msg = json.loads(line)
        mid, method = msg.get("id"), msg.get("method")
        if mid is None:
            continue  # notification
        if method == "initialize":
            result = {"protocolVersion": msg["params"].get("protocolVersion", "2025-06-18"),
                      "capabilities": {"tools": {}}, "serverInfo": {"name": "briscard", "version": "1"}}
        elif method == "tools/list":
            result = {"tools": TOOLS}
        elif method == "tools/call":
            try:
                out = call(msg["params"]["name"], msg["params"].get("arguments", {}))
                result = {"content": [{"type": "text", "text": json.dumps(out)}], "isError": out.get("ok") is False}
            except Exception as ex:  # app not running, bad reply...
                result = {"content": [{"type": "text", "text": f"{type(ex).__name__}: {ex}"}], "isError": True}
        else:
            print(json.dumps({"jsonrpc": "2.0", "id": mid, "error": {"code": -32601, "message": method}}), flush=True)
            continue
        print(json.dumps({"jsonrpc": "2.0", "id": mid, "result": result}), flush=True)


if __name__ == "__main__":
    main()
