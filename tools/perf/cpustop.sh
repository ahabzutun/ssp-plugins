# Stops the recorder (by its pid, so nothing else is matched) and the modules' perf files.
[ -f /tmp/cpurec.pid ] && kill $(cat /tmp/cpurec.pid) 2>/dev/null
rm -f /tmp/cpurec.pid /tmp/ssp-perf
