#!/bin/bash
# Capture all water variants one at a time, with a pause between each, so the
# config-generation churn does not pile up (the rapid-fire loop crashed the
# console on 2026-12-20). For each variant: fire it, wait for the water to
# re-render, mark a capture, download it. Writes PNGs to the out dir.
# Usage: 3DS/water_variants/capture_all.sh [console-ip] [outdir] [pause-secs]
set -u
IP="${1:-192.168.1.11}"
OUT="${2:-/tmp/opencode/water_refl_img/variants}"
PAUSE="${3:-20}"
BASE="$(cd "$(dirname "$0")/../.." && pwd)"
CURL="curl -sS --noproxy *"
mkdir -p "$OUT"

fire() {  # fire FILE
    $CURL -X PUT -H 'Expect:' --data-binary @"$1" "http://$IP:8080/cmd.txt" >/dev/null 2>&1
}
mark() {
    printf 'mark\n' > /tmp/opencode/m.txt
    $CURL -X PUT -H 'Expect:' --data-binary @/tmp/opencode/m.txt "http://$IP:8080/cmd.txt" >/dev/null 2>&1
}
latest_capture() {
    $CURL "http://$IP:8080/captures/" 2>&1 | tail -1
}

# Make sure the water spot is loaded and the freeze is off
echo "== loading the water spot =="
printf 'spot load water\n' > /tmp/opencode/s.txt
$CURL -X PUT -H 'Expect:' --data-binary @/tmp/opencode/s.txt "http://$IP:8080/cmd.txt" >/dev/null 2>&1
sleep 26
printf 'freeze 0\n' > /tmp/opencode/f.txt
$CURL -X PUT -H 'Expect:' --data-binary @/tmp/opencode/f.txt "http://$IP:8080/cmd.txt" >/dev/null 2>&1
sleep 3

for v in "$BASE"/3DS/water_variants/v*.txt; do
    name=$(basename "$v" .txt)
    echo "== $name =="
    fire "$v"
    sleep "$PAUSE"          # let the water re-render + the config churn settle
    # the console is alive?
    timeout 4 bash -c "cat < /dev/null > /dev/tcp/$IP/8080" 2>/dev/null || { echo "  console DOWN, stopping"; break; }
    mark
    sleep 6
    D=$(latest_capture)
    [ -z "$D" ] && { echo "  no capture"; continue; }
    $CURL "http://$IP:8080/captures/$D/color.bmp" -o "$OUT/$name.bmp" 2>/dev/null
    python3 -c "
from PIL import Image
im=Image.open('$OUT/$name.bmp').convert('RGB')
im.resize((im.width*2,im.height*2),Image.LANCZOS).save('$OUT/${name}_2x.png')
" 2>/dev/null && echo "  saved $OUT/${name}_2x.png"
    sleep 4
done
echo "== done: $OUT =="
