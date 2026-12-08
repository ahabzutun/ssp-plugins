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

## chain.py: the patch's chain in real time

```
tools/perf/chain.py [host = ssp-wifi]
```

Every instance of our modules records 10 s of its blocks' start and end on the shared steady clock
(`touch /tmp/ssp-chain`, `CpuMeter` / `PerfDump.h`); the script fetches the traces into
`tools/perf/chain-<date>/`, finds the host's block boundaries and prints when our **last** module
finished in each block (median ... max, and how many blocks went past 100 %), each module's place
in the block, and the worst blocks as a timeline. A module's meter shows its own blocks only; this
shows the chain, which is what makes the host drop audio (Dec 8 2026: Sora at 16384). GRID, pmix,
mmx4 and the host's mixing are not measured: ours are a lower bound. `--dir` analyses fetched
traces again.

## uiprof.py: where a screen's time goes

```
tools/perf/uiprof.py <module> [host = ssp-wifi]
```

Samples the thread that draws the module's screen for 20 s, inside the running plugin
(`touch /tmp/<module>-uiprof`, `common/sspkit/UiProfiler.h`: a perf event on that thread's task
clock, a sample per ms of its CPU into a ring buffer; no signals - a first version with SIGPROF
coincided with two host restarts; show the screen meanwhile), then
prints the screen thread's CPU and the functions it was in: the module's own `.so` through its
symbols (`<module>/build-ssp/<module>.so`), system libraries (libc's `memcpy`, ...) through their
exported symbols, fetched once into `tools/perf/libs/`. Much of a screen's time is the host's own
handling of the image (copies), which every module screen pays.

What we learned and measured with it: the project docs (performance on the SSP, next steps).
