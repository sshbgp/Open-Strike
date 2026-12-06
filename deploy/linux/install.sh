#!/usr/bin/env bash
# Builds the Linux dedicated server and installs it as a systemd service.
# Run from the repository root on the VPS:  sudo deploy/linux/install.sh
# Needs: g++ 14+, cmake 3.30+, ninja. Re-run to update; settings in
# /etc/default/openstrike-server are kept.
set -euo pipefail

if [[ $EUID -ne 0 ]]; then
    echo "run with sudo" >&2
    exit 1
fi
repo="$(cd "$(dirname "$0")/../.." && pwd)"
prefix=/opt/openstrike

cmake --preset linux-server-release -S "$repo" ${CXX:+-DCMAKE_CXX_COMPILER=$CXX}
cmake --build "$repo/build/linux-server-release" --target openstrike_server os_tests
# Refuse to install a server that fails its own tests.
(cd "$repo" && build/linux-server-release/tests/os_tests --gtest_brief=1)

id openstrike >/dev/null 2>&1 || useradd --system --no-create-home --shell /usr/sbin/nologin openstrike
# Each install is a release folder; /opt/openstrike/current points at the live one.
release="$prefix/releases/$(date +%Y%m%d-%H%M%S)"
install -d "$release/assets/maps" "$release/assets/weapons" "$release/cfg"
cp "$repo"/cfg/*.cfg "$release/cfg/"
install -m 0755 "$repo/build/linux-server-release/server/dedicated/openstrike_server" "$release/"
# Weapon files are part of the catalog hash: they must match what players have.
cp "$repo"/assets/weapons/*.osweapon "$release/assets/weapons/" 2>/dev/null || true
cp "$repo"/assets/maps/*.bsp "$repo"/assets/maps/*.wmap "$release/assets/maps/" 2>/dev/null || true
ln -sfn "$release" "$prefix/current"

install -m 0644 "$repo/deploy/linux/openstrike-server.service" /etc/systemd/system/
if [[ ! -f /etc/default/openstrike-server ]]; then
    echo 'OPENSTRIKE_ARGS=--port 27015 --map assets/maps/default.bsp' > /etc/default/openstrike-server
fi
systemctl daemon-reload
systemctl enable openstrike-server
systemctl restart openstrike-server
systemctl --no-pager status openstrike-server | head -5
echo "Open UDP 27015 in the firewall (e.g. ufw allow 27015/udp). Logs: journalctl -u openstrike-server -f"
