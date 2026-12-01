# pffft (vendored)

PFFFT, "a pretty fast FFT" by Julien Pommier: single-precision real and complex FFTs with SSE /
NEON, no allocation in the transforms (the caller passes a work buffer). BSD-style licence (FFTPACK
v4 / UCAR), see the header of `pffft.c`; compatible with this repository's AGPL-3.0.

- Source: https://bitbucket.org/jpommier/pffft (commit in `UPSTREAM`), files copied unchanged.
- Used only through `sora/Fft.h`, so a different FFT (Ne10) can be swapped in behind it.
- Real transforms need N to be a multiple of 32; Sora uses powers of two from 1024 to 16384.
