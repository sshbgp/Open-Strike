#!/usr/bin/env bash
# Open-Strike VPS pipeline, run from WSL in the repository root.
#
#   deploy/vps.sh deploy           build, test, upload a release, switch to it, verify
#   deploy/vps.sh status           service state, live release, recent stats line
#   deploy/vps.sh logs [N]         last N log lines (default 60)
#   deploy/vps.sh follow           live log (Ctrl+C to stop)
#   deploy/vps.sh releases         list releases on the server
#   deploy/vps.sh rollback         switch back to the previous release
#   deploy/vps.sh args "<args>"    set server options (map, port, freeze time...) and restart
#   deploy/vps.sh restart|stop|start
#   deploy/vps.sh verify           connect a scripted client to the VPS and fire one shot
#
# Settings: deploy/vps.env (git-ignored, the repository is public), for example:
#   VPS=debian@203.0.113.10
#   VPS_KEY='C:\Users\you\key'          # Windows path: ssh.exe from Windows does the connection
#   VPS_PORT=27015
set -euo pipefail

repo="$(cd "$(dirname "$0")/.." && pwd)"
env_file="$repo/deploy/vps.env"
[[ -f "$env_file" ]] || { echo "missing $env_file (see the header of this script)" >&2; exit 1; }
# shellcheck source=/dev/null
source "$env_file"
: "${VPS:?set VPS in deploy/vps.env}" "${VPS_KEY:?set VPS_KEY in deploy/vps.env}"
VPS_PORT="${VPS_PORT:-27015}"
host="${VPS#*@}"
keep_releases=5
# Uploads go through a Windows folder because ssh.exe/scp.exe run on the Windows side.
stage_win='C:\Users\siR\OpenStrikeBuild\deploy'
stage_wsl=/mnt/c/Users/siR/OpenStrikeBuild/deploy

remote() { ssh.exe -i "$VPS_KEY" -o BatchMode=yes -o ConnectTimeout=15 "$VPS" "$@" | tr -d '\r'; }

verify() {
    echo "== verify: scripted client -> $host:$VPS_PORT"
    local out
    out="$("$repo/build/linux-server-release/tools/net_client/net_client" --server "$host:$VPS_PORT" \
        --ticks 384 --simple --fire-tick 200 2>&1 | tail -1)"
    echo "$out"
    if ! grep -q "ack 3[0-9][0-9]" <<<"$out"; then
        echo "VERIFY FAILED: the client did not get its inputs acknowledged" >&2
        return 1
    fi
    remote "sudo journalctl -u openstrike-server -n 3 --no-pager -o cat | grep -E 'clients|connected' | tail -2"
}

deploy() {
    cd "$repo"
    local sha dirty name
    sha="$(git rev-parse --short HEAD)"
    dirty="$(git status --porcelain -- engine game server assets/weapons assets/maps | head -1)"
    name="$(date +%Y%m%d-%H%M%S)-$sha${dirty:+-dirty}"

    echo "== build"
    cmake --preset linux-server-release >/dev/null
    cmake --build --preset linux-server-release
    echo "== test"
    build/linux-server-release/tests/os_tests --gtest_brief=1 | tail -3

    echo "== package $name"
    mkdir -p "$stage_wsl"
    local pkg="$repo/build/openstrike-$name"
    rm -rf "$pkg" && mkdir -p "$pkg/assets/maps" "$pkg/assets/weapons" "$pkg/cfg"
    cp cfg/*.cfg "$pkg/cfg/"
    cp build/linux-server-release/server/dedicated/openstrike_server "$pkg/"
    cp assets/weapons/*.osweapon "$pkg/assets/weapons/" 2>/dev/null || true
    cp assets/maps/*.bsp assets/maps/*.wmap "$pkg/assets/maps/" 2>/dev/null || true
    cp deploy/linux/openstrike-server.service "$pkg/"
    tar -C "$pkg" -czf "$stage_wsl/openstrike-$name.tgz" .
    rm -rf "$pkg"

    echo "== upload"
    scp.exe -q -i "$VPS_KEY" -o BatchMode=yes "$stage_win\\openstrike-$name.tgz" "$VPS:/tmp/"
    rm -f "$stage_wsl/openstrike-$name.tgz"

    echo "== install and switch"
    remote "set -e
        sudo id openstrike >/dev/null 2>&1 || sudo useradd --system --no-create-home --shell /usr/sbin/nologin openstrike
        r=/opt/openstrike/releases/$name
        sudo install -d \$r && sudo tar -C \$r -xzf /tmp/openstrike-$name.tgz && rm /tmp/openstrike-$name.tgz
        sudo install -m 0644 \$r/openstrike-server.service /etc/systemd/system/
        [ -f /etc/default/openstrike-server ] || echo 'OPENSTRIKE_ARGS=--port $VPS_PORT --map assets/maps/default.bsp' | sudo tee /etc/default/openstrike-server >/dev/null
        sudo ln -sfn \$r /opt/openstrike/current
        sudo systemctl daemon-reload
        sudo systemctl enable --now openstrike-server >/dev/null 2>&1
        sudo systemctl restart openstrike-server
        ls -1dt /opt/openstrike/releases/* | tail -n +$((keep_releases + 1)) | xargs -r sudo rm -rf
        sleep 2; systemctl is-active openstrike-server"
    verify
    echo "== live: $name"
}

case "${1:-}" in
deploy) deploy ;;
verify) verify ;;
status)
    remote "systemctl is-active openstrike-server; readlink /opt/openstrike/current; cat /etc/default/openstrike-server;
            sudo journalctl -u openstrike-server -n 20 --no-pager -o cat | grep -E '^.*clients' | tail -1" ;;
logs) remote "sudo journalctl -u openstrike-server -n ${2:-60} --no-pager -o cat" ;;
follow) ssh.exe -i "$VPS_KEY" -t "$VPS" "sudo journalctl -u openstrike-server -f -o cat" ;;
releases) remote "ls -1t /opt/openstrike/releases; echo live: \$(readlink /opt/openstrike/current)" ;;
rollback)
    remote "set -e; live=\$(readlink /opt/openstrike/current)
        prev=\$(ls -1dt /opt/openstrike/releases/* | grep -vx \"\$live\" | head -1)
        [ -n \"\$prev\" ] || { echo 'no older release'; exit 1; }
        sudo ln -sfn \"\$prev\" /opt/openstrike/current && sudo systemctl restart openstrike-server
        echo rolled back to \$prev" ;;
args)
    [[ -n "${2:-}" ]] || { echo "usage: deploy/vps.sh args \"--port N --map PATH ...\"" >&2; exit 1; }
    remote "echo 'OPENSTRIKE_ARGS=$2' | sudo tee /etc/default/openstrike-server && sudo systemctl restart openstrike-server && sleep 1 && systemctl is-active openstrike-server" ;;
restart | stop | start) remote "sudo systemctl $1 openstrike-server; systemctl is-active openstrike-server || true" ;;
*) sed -n '2,15p' "$0"; exit 1 ;;
esac
