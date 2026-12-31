#!/usr/bin/env bash
# SCIV Online - puts the matchmaking / co-op server on a Linux machine
# (Ubuntu or Debian, x86-64 or ARM) and keeps it running.
#   curl -fsSLO https://raw.githubusercontent.com/antonioassub-del/sciv-online/main/server/install-server.sh
#   sudo bash install-server.sh
set -euo pipefail
PORT="${PORT:-36000}"; DIR=/opt/sciv-online
RAW=https://raw.githubusercontent.com/antonioassub-del/sciv-online/main/server
JSON=https://raw.githubusercontent.com/nlohmann/json/v3.11.3/single_include/nlohmann/json.hpp
[ "$(id -u)" = 0 ] || { echo "Run it with sudo."; exit 1; }
apt-get update -qq && apt-get install -y -qq g++ curl
mkdir -p "$DIR/build" && cd "$DIR/build"
for f in sciv_server.cpp coop_hub.h; do curl -fsSL "$RAW/$f" -o "$f"; done
curl -fsSL "$JSON" -o json.hpp
g++ -std=c++17 -O2 -I. sciv_server.cpp -o sciv-server -lpthread
install -m 755 sciv-server "$DIR/sciv-server.new" && mv "$DIR/sciv-server.new" "$DIR/sciv-server"
[ "${BUILD_ONLY:-}" = 1 ] && { echo "Built."; exit 0; }
cat > /etc/systemd/system/sciv-online.service <<UNIT
[Unit]
Description=SCIV Online server
After=network-online.target
Wants=network-online.target
[Service]
ExecStart=$DIR/sciv-server $PORT
Restart=always
RestartSec=2
DynamicUser=yes
ProtectSystem=strict
ProtectHome=yes
NoNewPrivileges=yes
MemoryMax=600M
[Install]
WantedBy=multi-user.target
UNIT
systemctl daemon-reload && systemctl enable sciv-online && systemctl restart sciv-online
# Oracle's Ubuntu images block everything but SSH on the machine itself.
if command -v iptables >/dev/null && ! iptables -C INPUT -p tcp --dport "$PORT" -j ACCEPT 2>/dev/null; then
  iptables -I INPUT -p tcp --dport "$PORT" -j ACCEPT
  command -v netfilter-persistent >/dev/null && netfilter-persistent save || true
fi
sleep 1; curl -fsS "http://127.0.0.1:$PORT/status" && echo
echo "Running. Open TCP port $PORT in the cloud provider's firewall too, then use  <public IP>:$PORT  in the launcher."
