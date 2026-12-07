#!/bin/bash
# Gold-standard weapon pipeline in one command (docs/weapon-gold-standard.md):
#   tools/dev/weapon_pipeline.sh <id> [--no-test]
# 1 sync -> 2 trace .blend (headless), shown in live Blender if open -> 3 export glbs  ||  outline check (in parallel)
# -> 4 copy changed models/textures back -> 5 ai-test. No live Blender session needed.
set -euo pipefail
id=$1; R=$(cd "$(dirname "$0")/../.." && pwd); M=/mnt/c/Users/siR/OpenStrikeBuild/src
B=/mnt/c/Users/siR/OpenStrikeBuild/blender/blender-5.3.0-windows-x64/blender.exe
W='C:\Users\siR\OpenStrikeBuild\src'
t0=$SECONDS
python3 "$R/tools/dev/check_weapon_spec.py" "$id" || { echo "fix the spec first"; exit 1; }
cp "$R"/tools/blender/*.py "$M/tools/blender/"; cp "$R/assets/source/weapons/$id.json" "$M/assets/source/weapons/"
(cd "$M" && "$B" -b --python-expr "import sys; sys.path.insert(0, r'$W\tools\blender'); import trace_weapon as T; print(T.build(r'$W\assets\source\weapons\\$id.json', r'$W\assets\source\weapons\\$id.blend'))" \
  </dev/null 2>&1 | tr -d '\r' | grep -E "length_m|warning|Error|Traceback" || true)
cp "$M/assets/source/weapons/$id.blend" "$R/assets/source/weapons/"
echo "trace built ($((SECONDS - t0)) s)"
# Show it in the live Blender window (own collection, the user's scene is kept); skipped if closed.
python3 "$R/tools/blender/blender_bridge.py" -c "exec(open(r'$W\tools\blender\live_preview.py').read()); result = preview(r'$W\assets\source\weapons\\$id.blend', '$id')" >/dev/null 2>&1 \
  && echo "shown in live Blender (collection preview_$id)" || echo "live Blender not running (skipped)"
out=/tmp/claude-1000/overlay_$id
OS_HEADLESS=1 python3 "$R/tools/dev/overlay_check.py" "$id" "$out" >/dev/null &
ov=$!
if [ "$id" = ak47 ]; then script='tools\blender\build_ak47.py'; args=(); else script='tools\blender\build_defaults.py'; args=(-- weapon "$id"); fi
(cd "$M" && timeout 1200 "$B" -b --python "$script" "${args[@]}" </dev/null 2>&1 | tr -d '\r' | grep -E "^wrote|Traceback|Error" || true)
wait $ov && echo "outline check: $out/overlay_*.png"
n=0
for f in "$M"/assets/models/weapons/${id}*.glb "$M"/assets/models/viewmodels/${id}.glb "$M"/assets/materials/${id}*; do
  [ -f "$f" ] || continue
  rel=${f#"$M/"}; cmp -s "$f" "$R/$rel" 2>/dev/null || { cp "$f" "$R/$rel"; n=$((n + 1)); }
done
echo "copied $n changed files ($((SECONDS - t0)) s)"
[ "${2:-}" = --no-test ] || ai-test 2>&1 | grep -E "^$id |^\[  (PASSED|FAILED) " | head -3
echo "total $((SECONDS - t0)) s"
