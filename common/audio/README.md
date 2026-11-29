# audio (`ahz_audio`)

WAV files and small file helpers shared by every module: plain C++17, no JUCE (its audio-format
classes are not in the SSP build), no `std::filesystem` (not in every SSP toolchain). Everything does
file I/O: worker threads only, never the audio thread.

Surge's `kette_core` links `ahz_audio`, so every module that links `kette_core` (all of them) has it.

## `ahz/Wav.h`

| function | what |
|---|---|
| `readWavInfo(FILE* / path)`, `parseWavInfo(bytes)` | header → `WavInfo` (channels, rate, bits, float, blockAlign, dataOffset, frames, `seconds()`) |
| `wavSeconds(path)` | length for browser / maker lists, 0 when unreadable |
| `decodeSample(p, bits, isFloat)` | one sample as float (Trip's streamer keeps its own 16-bit converter) |
| `loadWav(path, channels, rate, err, start, max, maxChannels)` | planar float, any channel count, a part of the file |
| `loadWavMono(path, …)`, `decodeWavMono(bytes, …)` | all channels mixed to mono (sum / channels): `kette::loadWav`, Surge-format kits |
| `writeWav(path, channels, rate, format, err, atomic)` | planar; `WavFormat::Float32`, `Pcm16Dither` (Trip's loops), `Pcm24` (Spore's SAVE) |
| `writeWavMono`, `writeWavInterleaved` | the same for one channel / interleaved frames |
| `writeWavPcm16(path, int16 frames, …)` | already-quantised 16-bit (Surge's take recorder, desktop renders) |

Reads PCM 8/16/24/32, float 32/64, WAVE_FORMAT_EXTENSIBLE. A data chunk claiming more than the file
holds, or 0 bytes (a recorder that died mid-take), is read to the end of the file. Writes the canonical
44-byte header (a pad byte after odd-sized data). `atomic` writes `<path>.part` and renames it.

## `ahz/Files.h`

`makeDirs` (mkdir -p), `copyFile`, `listDir` (sorted, no hidden files), `isDirectory`, `isFile`,
`fileSize`, `baseName`.

## Tests

```
cmake -S common/audio/tests -B build-audio -G Ninja && cmake --build build-audio && ./build-audio/audio-tests
```

On the SSP: build with `-DCMAKE_TOOLCHAIN_FILE=$PWD/common/toolchain/xcSSP-appleclang.cmake`, copy the
binary over and run it there too (heap errors have shown up only on the module before).

Step 3 of the shared-code plan replaced the modules' own readers and writers with this; every module's
tests, renders and makers wrote byte-identical files before and after.
