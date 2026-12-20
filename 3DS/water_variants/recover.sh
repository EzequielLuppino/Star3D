#!/bin/bash
# Recover the water-testing setup once the console is back up.
# Usage: 3DS/water_variants/recover.sh [console-ip]
# Pushes the current build, restarts, loads the water spot, releases the
# freeze, and fires the baseline variant. Run this when the console's net
# server (8080) is reachable again (after a power-cycle / relaunch).
set -u
IP="${1:-192.168.1.11}"
BASE="$(cd "$(dirname "$0")/../.." && pwd)"
DSX="$BASE/3DS/build/us_3ds/star3d.3dsx"
CURL="curl -sS --noproxy *"

wait_port() {  # wait_port PORT TIMEOUT_S
    local p=$1 t=$2 i=0
    while [ $i -lt "$t" ]; do
        timeout 3 bash -c "cat < /dev/null > /dev/tcp/$IP/$p" 2>/dev/null && return 0
        sleep 3; i=$((i+3))
    done
    return 1
}

echo "== waiting for $IP:8080 =="
if ! wait_port 8080 300; then echo "8080 never came up - is the game running?"; exit 1; fi
echo "8080 up"

echo "== pushing build =="
for a in 1 2 3; do
    R=$($CURL -X PUT -H 'Expect:' -H 'Content-Type: application/octet-stream' \
        --data-binary @"$DSX" "http://$IP:8080/app.3dsx" -w "HTTP=%{http_code}" 2>&1 | tail -1)
    echo "put attempt $a: $R"
    echo "$R" | grep -q "HTTP=200" && break
    sleep 3
done

echo "== restarting =="
$CURL "http://$IP:8080/restart" >/dev/null 2>&1
wait_port 8080 120 || { echo "server did not come back"; exit 1; }
sleep 8
$CURL "http://$IP:8080/log" 2>&1 | grep -aE "build id" | tail -1

echo "== loading the water spot =="
printf 'spot load water\n' > /tmp/opencode/s.txt
$CURL -X PUT -H 'Expect:' --data-binary @/tmp/opencode/s.txt "http://$IP:8080/cmd.txt" >/dev/null 2>&1
sleep 26
printf 'freeze 0\n' > /tmp/opencode/f.txt
$CURL -X PUT -H 'Expect:' --data-binary @/tmp/opencode/f.txt "http://$IP:8080/cmd.txt" >/dev/null 2>&1
sleep 3

echo "== firing the baseline variant (v1) =="
$CURL -X PUT -H 'Expect:' --data-binary @"$BASE/3DS/water_variants/v1_baseline.txt" \
    "http://$IP:8080/cmd.txt" >/dev/null 2>&1
sleep 3
echo "== done: water spot loaded, freeze off, baseline config. Control handoff: the user can drive. =="
echo "   Variants: curl -X PUT --data-binary @3DS/water_variants/vN.txt http://$IP:8080/cmd.txt (one at a time)"
