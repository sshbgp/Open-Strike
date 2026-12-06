#!/usr/bin/env python3
"""Writes compile_commands.json for clangd in WSL from the Windows build's database.

The Windows mirror (ai-build) compiles with MSYS2 GCC; clangd in WSL needs the same flags with WSL
paths and the WSL compiler. Run after ai-build when files are added or flags change:
    python3 tools/dev/wsl_compile_commands.py
"""
import json
import pathlib
import re
import shlex

REPO = pathlib.Path(__file__).resolve().parents[2]
WIN_ROOT = "C:/Users/siR/OpenStrikeBuild/src"
SOURCE = pathlib.Path("/mnt/c/Users/siR/OpenStrikeBuild/src/build/windows-gcc-release/compile_commands.json")


def to_wsl(text: str) -> str:
    text = text.replace("\\", "/")
    text = re.sub(re.escape(WIN_ROOT) + r"/build/", "/mnt/c/Users/siR/OpenStrikeBuild/src/build/", text,
                  flags=re.IGNORECASE)
    text = re.sub(re.escape(WIN_ROOT), str(REPO), text, flags=re.IGNORECASE)
    return re.sub(r"C:/Users/siR/msys64/ucrt64", "/mnt/c/Users/siR/msys64/ucrt64", text, flags=re.IGNORECASE)


def main() -> None:
    entries = []
    for entry in json.loads(SOURCE.read_text()):
        args = shlex.split(entry["command"].replace("\\", "/"))
        args = ["g++"] + [to_wsl(a) for a in args[1:] if a not in ("-Werror",)]
        entries.append({"directory": to_wsl(entry["directory"]), "file": to_wsl(entry["file"]),
                        "arguments": args})
    (REPO / "compile_commands.json").write_text(json.dumps(entries, indent=1))
    print(f"wrote {len(entries)} entries to {REPO / 'compile_commands.json'}")


if __name__ == "__main__":
    main()
