#!/usr/bin/env python3
"""Talk to a running game or Wrench through their automation port (docs/automation.md).

  briscard_ctl.py game "state"            # JSON snapshot of the local player
  briscard_ctl.py game "give ak47"        # any console line; reply has its output
  briscard_ctl.py wrench "inspect assets/models/viewmodels/ak47.glb"
  briscard_ctl.py launch game --map aim_range   # start with the port open, wait until it answers
"""
import json
import os
import socket
import subprocess
import sys
import time

PORTS = {"game": 27900, "wrench": 27901}
BUILD = os.environ.get("BRISCARD_BUILD", r"C:\Users\siR\OpenStrikeBuild\src")
EXES = {"game": r"build\windows-gcc-release\game\client\openstrike.exe",
        "wrench": r"build\windows-gcc-release\editor\wrench\wrench.exe"}


def send(app: str, command: str, timeout: float = 30.0) -> dict:
    with socket.create_connection(("127.0.0.1", PORTS[app]), timeout=timeout) as conn:
        conn.sendall(command.encode() + b"\n")
        data = b""
        while not data.endswith(b"\n"):
            chunk = conn.recv(65536)
            if not chunk:
                break
            data += chunk
    return json.loads(data)


def launch(app: str, args: list[str], wait: float = 30.0) -> dict:
    exe = os.path.join(BUILD, EXES[app])
    flags = ["--control"] if app == "game" else []
    if os.name == "nt":
        subprocess.Popen([exe, *flags, *args], cwd=BUILD)
    else:  # WSL: start the Windows exe through PowerShell so it runs from the build folder
        line = " ".join('"' + a + '"' if " " in a else a for a in flags + args).replace("'", "''")
        cmd = f"Start-Process -FilePath '{exe}' -WorkingDirectory '{BUILD}'" + (f" -ArgumentList '{line}'" if line else "")
        subprocess.run(["powershell.exe", "-NoProfile", "-Command", cmd], check=True)
    deadline = time.time() + wait
    while time.time() < deadline:
        try:
            return send(app, "state", timeout=2)
        except OSError:
            time.sleep(0.5)
    return {"ok": False, "error": f"{app} did not open its control port in {wait:.0f}s"}


def main() -> int:
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    if sys.argv[1] == "launch":
        reply = launch(sys.argv[2], sys.argv[3:])
    else:
        reply = send(sys.argv[1], " ".join(sys.argv[2:]))
    print(json.dumps(reply, indent=1))
    return 0 if reply.get("ok", True) else 1


if __name__ == "__main__":
    sys.exit(main())
