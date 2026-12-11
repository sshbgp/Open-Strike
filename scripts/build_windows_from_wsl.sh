#!/usr/bin/env bash
# Build Open-Strike with the Windows toolchain from a WSL checkout.
#
# Windows compilers/linkers cannot use a UNC path as a working directory, so we
# mirror the source to a local NTFS folder and build there. The WSL checkout stays
# the source of truth; build artifacts live on Windows.
set -euo pipefail

SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WIN_USER="${WIN_USER:-}"
if [ -z "$WIN_USER" ]; then
    WIN_USER="$(/mnt/c/Windows/System32/cmd.exe /c 'echo %USERNAME%' 2>/dev/null | tr -d '\r')"
fi
if [ -z "$WIN_USER" ]; then
    echo "error: set WIN_USER to your Windows username" >&2
    exit 1
fi
DST="/mnt/c/Users/${WIN_USER}/OpenStrikeBuild/src"
PS="/mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe"

if [ ! -x "$PS" ]; then
    echo "error: Windows PowerShell not found at $PS" >&2
    exit 1
fi

echo "== Syncing source to $DST =="
mkdir -p "$DST"
tar -C "$SRC" \
    --exclude=./build \
    --exclude=./.git \
    --exclude=./.cache \
    --exclude=./prototype/godot/.godot \
    -cf - . | tar -C "$DST" -xf -

# Remove files that were deleted or renamed in the WSL source. Keep the Windows
# build directory and VCS metadata intact.
find "$DST" -type f \
    -not -path "$DST/build/*" \
    -not -path "$DST/.git/*" \
    -not -path "$DST/prototype/godot/.godot/*" | while IFS= read -r mirrored; do
    relative="${mirrored#"$DST"/}"
    if [ ! -e "$SRC/$relative" ]; then
        rm -f "$mirrored"
    fi
done

echo "== Running Windows build =="
"$PS" -NoProfile -ExecutionPolicy Bypass \
    -File "C:\\Users\\${WIN_USER}\\OpenStrikeBuild\\src\\scripts\\build_windows.ps1" "$@"
