# statetap

A wrapper around any SSP module (TheTechnobear's, shakfu's, handsonicsuki's, …) that reports the module's
complete state to the grid macros on the Pi, MIDI mapped or not, and loads a state the Pi sends back when
a macro snapshot is recalled. Recalls jump (a state is one block); mapped CCs still glide as before.

It passes everything through unchanged. The state is the module's own `getState()`, i.e. exactly what an
SSP preset stores for it. Messages use the same UDP link as Surge and Hypha (port 47140, see
`surge/ssp/Source/StateLink.h`): the module appears on the Pi as `tap.<name>` with an instance id.

## Install (per module, here pmix)

```sh
ssh root@ssp-wifi 'mkdir -p /media/BOOT/statetap /media/BOOT/statetap-backup &&
  cp -p /media/BOOT/plugins/pmix.so /media/BOOT/statetap-backup/ &&
  cp -p /media/BOOT/plugins/pmix.so /media/BOOT/statetap/'
scp -O build/statetap.so root@ssp-wifi:/media/BOOT/plugins/pmix.so
```

Then restart the SSP. Save your SSP preset once afterwards: that stores each instance's id, so the Pi's
snapshots find the same instance again after a reboot.

When the module's author releases an update, put the new `.so` in `/media/BOOT/statetap/`, not in
`plugins/`.

## Uninstall

```sh
ssh root@ssp-wifi 'cp -p /media/BOOT/statetap-backup/pmix.so /media/BOOT/plugins/pmix.so && sync'
```

Presets saved while wrapped start with a 9-byte `STAP` header; the plain module won't understand those.
Load them with the wrapper in place.

## Build / test

`./build-ssp.sh` → `build/statetap.so`. `test/e2e.py` runs the wrapper on the Mac around a fake module
against the Pi's real `SspLink` (see the top of the file for building the test parts).

Log while testing: `/tmp/statetap-<name>.log` on the SSP.
