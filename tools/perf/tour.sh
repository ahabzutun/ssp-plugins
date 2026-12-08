#!/bin/bash
# A whole-SSP CPU recording in one command: installs the recorder on the card, records while you
# show the screens / play, fetches the log and analyses it.
#   tools/perf/tour.sh [host = ssp-wifi] [seconds = 300] [out = perf-<date>.txt]
# Ctrl-C stops early (the recorder on the SSP is stopped too, and the log so far is analysed).
set -e
cd "$(dirname "$0")"
HOST=${1:-ssp-wifi}
SECS=${2:-300}
OUT=${3:-perf-$(date +%Y%m%d-%H%M%S).txt}
SSH="ssh -o LogLevel=ERROR root@$HOST"

# the SSP has no sftp-server (scp fails): stream the scripts
$SSH 'mkdir -p /media/BOOT/perf'
$SSH 'cat > /media/BOOT/perf/cpurec.sh' < cpurec.sh
$SSH 'cat > /media/BOOT/perf/cpustop.sh' < cpustop.sh
$SSH 'sh /media/BOOT/perf/cpustop.sh; rm -f /tmp/perf-*.txt; nohup sh /media/BOOT/perf/cpurec.sh '"$SECS"' > /tmp/cpulog.txt 2>&1 &'
sleep 3
echo "recording $SECS s on $HOST; modules reporting:"
$SSH 'ls /tmp/perf-*.txt 2>/dev/null | sed "s|/tmp/perf-||; s|.txt||"' | tr '\n' ' '
echo
echo "show the screens / play now (Ctrl-C to stop early)"

finish() {
    trap - INT
    $SSH 'sh /media/BOOT/perf/cpustop.sh; cat /tmp/cpulog.txt' > "$OUT"
    echo "log: $(pwd)/$OUT"
    python3 cpuana.py "$OUT"
    exit 0
}
trap finish INT
for ((i = SECS; i > 0; i -= 10)); do
    printf '\r%4d s left ' "$i"
    sleep $((i < 10 ? i : 10))
done
echo
finish
