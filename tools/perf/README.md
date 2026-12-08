# perf: whole-SSP CPU recordings

Where the SSP's CPU goes, per module and per screen, while you play. Every module of ours writes its
own numbers once a second while `/tmp/ssp-perf` exists (`common/sspkit/PerfDump.h`: audio load and
slowest block, screen frames, repaints, overlay and GL time); the recorder adds the whole machine
and every SYNTHOR thread.

```
tools/perf/tour.sh [host = ssp-wifi] [seconds = 300]
```

installs the recorder on the card, records, fetches the log (`tools/perf/perf-<date>.txt`, not
committed) and prints:

- **SCREENS**: per screen shown (in order), the UI thread, the audio threads, ALSA and the whole
  SSP, and for our modules the screen's frames, repaints, copy, overlay and GL time per second
- **AUDIO**: every instance's average and its slowest blocks (median and max over 2 s windows),
  and what the audio threads spend outside our modules
- **SPIKES**: each moment a module's slowest block went above 60 % (`--spike` to change), with
  the screen shown then

A tour: the patching screen ~20 s, each module's screen ~20 s (any order), the patching screen
again. 100 % = one core; the SSP has four. The meter's peak is the slowest host block, which is
what makes dropouts.

By hand on the SSP: `nohup sh /media/BOOT/perf/cpurec.sh <seconds> > /tmp/cpulog.txt &`, stop
with `sh /media/BOOT/perf/cpustop.sh`, analyse with `python3 tools/perf/cpuana.py <log>`. Only one
recorder runs at a time; never stop it with `pkill -f cpurec.sh` inside an ssh command (that
matches the ssh shell, the recorder survives and later removes `/tmp/ssp-perf` under the next
recording).

What we learned and measured with it: the project docs (performance on the SSP, next steps).
