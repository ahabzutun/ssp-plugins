# Whole-SSP CPU recorder (tools/perf/tour.sh installs and runs it):
#   nohup sh /media/BOOT/perf/cpurec.sh <seconds> > /tmp/cpulog.txt &
# Stop it early with: sh /media/BOOT/perf/cpustop.sh
# Once a second: /proc/stat, every SYNTHOR thread, and each module's /tmp/perf-*.txt (PerfDump.h).
# Only one runs at a time: a new one stops the one before (an old one ending would remove
# /tmp/ssp-perf under the new one).
[ -f /tmp/cpurec.pid ] && kill $(cat /tmp/cpurec.pid) 2>/dev/null
echo $$ > /tmp/cpurec.pid
touch /tmp/ssp-perf
P=$(pidof SYNTHOR)
i=0
while [ $i -lt $1 ]; do
  echo "T $(cut -d" " -f1 /proc/uptime)"
  grep "^cpu" /proc/stat
  for t in /proc/$P/task/*; do echo "S $(cat $t/stat)"; done
  for f in /tmp/perf-*.txt; do [ -f "$f" ] && echo "P $(cat $f)"; done
  i=$((i+1)); sleep 1
done
[ "$(cat /tmp/cpurec.pid 2>/dev/null)" = "$$" ] && rm -f /tmp/ssp-perf /tmp/cpurec.pid
echo END
