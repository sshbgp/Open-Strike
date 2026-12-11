#!/bin/bash
# Gold-standard weapon pipeline in one command (docs/weapon-std.md):
#   tools/dev/weapon_pipeline.sh <id> [--no-test]
# 1 sync -> 2 trace .blend (headless), shown in live Blender if open -> 3 export glbs  ||  outline check (in parallel)
# -> 4 copy changed models/textures back -> 5 ai-test. No live Blender session needed.
set -euo pipefail
id=$1; R=$(cd "$(dirname "$0")/../.." && pwd); M=/mnt/c/Users/siR/OpenStrikeBuild/src
B=${BLENDER:-/mnt/c/Users/siR/OpenStrikeBuild/blender/blender-5.3.0-windows-x64/blender.exe}
W='C:\Users\siR\OpenStrikeBuild\src'
t0=$SECONDS
if [ ! -x "$B" ]; then
  echo "Blender executable not found: $B" >&2
  exit 1
fi
blender_version=$("$B" --version | sed -n '1s/^Blender //p')
IFS=. read -r blender_major blender_minor blender_patch <<< "$blender_version"
if [[ ! "$blender_major" =~ ^[0-9]+$ || ! "$blender_minor" =~ ^[0-9]+$ ]] ||
   (( blender_major < 5 || (blender_major == 5 && blender_minor < 3) )); then
  echo "Blender 5.3.0 or newer is required; found ${blender_version:-unknown}" >&2
  exit 1
fi
echo "Blender $blender_version"
python3 "$R/tools/dev/check_weapon_spec.py" "$id" || { echo "fix the spec first"; exit 1; }
cp "$R"/tools/blender/*.py "$M/tools/blender/"; cp "$R/assets_src/weapons/$id.json" "$M/assets_src/weapons/"
(cd "$M" && "$B" -b --python-expr "import sys; sys.path.insert(0, r'$W\tools\blender'); import trace_weapon as T; print(T.build(r'$W\assets_src\weapons\\$id.json', r'$W\assets_src\weapons\\$id.blend'))" \
  </dev/null 2>&1 | tr -d '\r')
cp "$M/assets_src/weapons/$id.blend" "$R/assets_src/weapons/"
echo "trace built ($((SECONDS - t0)) s)"
# Show it in the live Blender window (own collection, the user's scene is kept); skipped if closed.
python3 "$R/tools/blender/blender_bridge.py" -c "exec(open(r'$W\tools\blender\live_preview.py').read()); result = preview(r'$W\assets_src\weapons\\$id.blend', '$id')" >/dev/null 2>&1 \
  && echo "shown in live Blender (collection preview_$id)" || echo "live Blender not running (skipped)"
out=/tmp/claude-1000/overlay_$id
ref_image=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1])).get("ref_image") or "")' \
  "$R/assets_src/weapons/$id.json")
if [ -n "$ref_image" ]; then
  OS_HEADLESS=1 python3 "$R/tools/dev/overlay_check.py" "$id" "$out" >/dev/null &
  ov=$!
else
  ov=
  echo "outline check skipped for $id (no local ref_image; verify its recorded source and dimensions)"
fi
if [ "$id" = ak47 ]; then script='tools\blender\build_ak47.py'; args=(); else script='tools\blender\build_defaults.py'; args=(-- weapon "$id"); fi
(cd "$M" && timeout 1200 "$B" -b --python "$script" "${args[@]}" </dev/null 2>&1 | tr -d '\r')
if [ -n "$ov" ]; then
  wait "$ov" && echo "outline check: $out/overlay_*.png"
fi
n=0
for f in "$M"/assets/models/weapons/${id}*.glb "$M"/assets/models/viewmodels/${id}.glb "$M"/assets/materials/${id}*; do
  [ -f "$f" ] || continue
  rel=${f#"$M/"}; cmp -s "$f" "$R/$rel" 2>/dev/null || { cp "$f" "$R/$rel"; n=$((n + 1)); }
done
echo "copied $n changed files ($((SECONDS - t0)) s)"
[ "${2:-}" = --no-test ] || ai-test 2>&1 | grep -E "^$id |^\[  (PASSED|FAILED) " | head -3
echo "total $((SECONDS - t0)) s"
