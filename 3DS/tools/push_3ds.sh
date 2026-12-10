#!/bin/bash
# Push a code-only build to a running game over the in-game server
# (S3D_NET_SERVER=1). Upload only: then quit with START+SELECT and launch it by
# hand. --restart also asks the game to relaunch itself (GET /restart). Leaving
# the game, by either way, can crash the HOME Menu (OPEN_BUGS.md bug 20).
#   3DS/tools/push_3ds.sh [console-ip] [file.3dsx] [--restart]
# Do not run it right after a "save": a snapshot save stalls the game for
# about 20 s and the upload times out. The upload is retried for that reason.
set -u
IP=${1:-192.168.1.11}
FILE=${2:-"$(dirname "$0")/../../out/star3d.3dsx"}
RESTART=0
[ "${3:-}" = "--restart" ] && RESTART=1
BASE="http://$IP:${S3D_NET_PORT:-8080}"

[ -f "$FILE" ] || { echo "push: no file $FILE" >&2; exit 2; }
curl -sS --fail -m 5 -o /dev/null "$BASE/env.txt" || { echo "push: the game's server is not answering at $BASE" >&2; exit 3; }

log_tail() { curl -sS --fail -m 25 "$BASE/log" | tail -n "${1:-400}"; }

size=$(stat -c %s "$FILE")
for attempt in 1 2 3; do
    echo "push: uploading $size bytes (attempt $attempt)"
    # The server answers 200 only after the file is written and renamed
    # No "Expect: 100-continue": the server does not answer it, and builds before
    # 2026-12-10 gave up during the second curl waits for that answer
    if curl -sS --fail -m 180 -H 'Expect:' -T "$FILE" "$BASE/app.3dsx" -o /dev/null &&
       log_tail | grep -q "PUT app.3dsx ($size bytes): ok"; then
        ok=1
        break
    fi
    ok=0
    echo "push: upload failed, waiting 30 s"
    python3 -c 'import time; time.sleep(30)'
done
[ "$ok" = 1 ] || { echo "push: upload failed, NOT restarting" >&2; exit 4; }
echo "push: upload ok"
[ "$RESTART" = 1 ] || { echo "push: quit the game (START+SELECT) and launch it again to run this build"; exit 0; }

old=$(curl -sS --fail -m 25 "$BASE/log" | grep -m1 'build id' | sed 's/.*build id //')
curl -sS --fail -m 15 -o /dev/null "$BASE/restart" || { echo "push: restart request failed" >&2; exit 5; }
echo "push: restarting (was build $old)"
python3 -c 'import time; time.sleep(5)'
for i in $(seq 1 40); do
    new=$(curl -sS --fail -m 5 "$BASE/log" 2>/dev/null | grep -m1 'build id' | sed 's/.*build id //')
    if [ -n "$new" ] && [ "$new" != "$old" ]; then
        echo "push: running build $new"
        exit 0
    fi
    python3 -c 'import time; time.sleep(3)'
done
echo "push: the new build did not come up (still '${new:-no answer}'): check the console, ftpd and /luma/dumps" >&2
exit 6
