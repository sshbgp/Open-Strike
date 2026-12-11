#!/usr/bin/env bash
# Fast edit-build-test loop. Syncs only files changed since the last run (no 12 GB asset copy),
# runs incremental ninja for the targets you name, then the tests you filter.
#   tools/dev/fast.sh                       # build os_tests, run all tests
#   tools/dev/fast.sh -f 'Stamina*'         # only matching tests
#   tools/dev/fast.sh -g                    # also build the game (kills a running one first)
#   tools/dev/fast.sh -g -r "start_mode competitive de_small"   # ...and relaunch it
set -euo pipefail
SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
DST=/mnt/c/Users/siR/OpenStrikeBuild/src
PRESET=windows-gcc-release
STAMP="$HOME/.cache/os_fast_stamp"
FILTER='*'; GAME=0; RUN=""
while getopts "f:gr:" o; do case $o in f) FILTER=$OPTARG;; g) GAME=1;; r) RUN=$OPTARG;; esac; done
mkdir -p "$(dirname "$STAMP")"; [ -f "$STAMP" ] || touch -d '2000-01-01' "$STAMP"
NEW=$(date +%s)
cd "$SRC"
CHANGED=$(find . -type f -newer "$STAMP" -not -path './build/*' -not -path './.git/*' -not -path './.cache/*' -not -path './assets_src/references/*' -not -path './assets/textures/library/*' -print0 | tr '\0' '\n' | wc -l)
find . -type f -newer "$STAMP" -not -path './build/*' -not -path './.git/*' -not -path './.cache/*' -not -path './assets_src/references/*' -not -path './assets/textures/library/*' -print0 | tar --null -T - -cf - | tar -C "$DST" -xf -
touch -d "@$NEW" "$STAMP"
RECONF=""; if git diff --name-only HEAD 2>/dev/null | grep -qE 'CMakeLists|\.cmake$|CMakePresets'; then RECONF=1; fi
TARGETS="os_tests"; if [ $GAME = 1 ]; then TARGETS="os_tests openstrike"; powershell.exe -NoProfile -c "Get-Process openstrike* -ErrorAction SilentlyContinue | Stop-Process -Force" || true; fi
echo "synced $CHANGED files"
powershell.exe -NoProfile -Command "
\$env:PATH='C:\\Users\\siR\\msys64\\ucrt64\\bin;'+\$env:PATH
\$ninja=(Get-ChildItem \$env:LOCALAPPDATA\\Microsoft\\WinGet\\Packages\\Ninja-build.Ninja*\\ninja.exe | Select -First 1).FullName
cd C:\\Users\\siR\\OpenStrikeBuild\\src
& \$ninja -C build\\$PRESET $TARGETS 2>&1 | Select-Object -Last 25
if (\$LASTEXITCODE -ne 0) { exit 1 }
& build\\$PRESET\\tests\\os_tests.exe --gtest_filter='$FILTER' --gtest_brief=1 2>&1 | Select-Object -Last 15
exit \$LASTEXITCODE" | tr -d '\r'
if [ -n "$RUN" ]; then
  python3 - "$RUN" <<'P'
import sys, time
sys.path.insert(0, "tools/briscard")
from briscard_ctl import send, launch
launch("game", ["--map","de_small","--windowed","--width","1600","--height","900"]); time.sleep(5)
for c in ["sv_cheats 1"] + sys.argv[1].split(";"):
    send("game", c, timeout=10); time.sleep(3)
print("game ready")
P
fi
