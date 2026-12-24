# Third-party

- `stb_vorbis.c` - Ogg Vorbis decoder by Sean Barrett, from
  https://github.com/nothings/stb (public domain / MIT, see the license at the
  end of the file). Used as the fallback decoder for `.ogg` / `.oga`.
- `stb_vorbis_wrap.c` - small C boundary used by `src/platform/decoder_vorbis.cpp`
  (wide-path open, float interleaved read, seek, close).
- `ogg/` - libogg 1.3.5 (https://downloads.xiph.org/releases/ogg/libogg-1.3.5.tar.gz),
  BSD-3-Clause, see `ogg/COPYING`. Trimmed to `include/ogg/{ogg.h,os_types.h}`
  and `src/{bitwise.c,framing.c,crctable.h}`.
- `opus/` - libopus 1.5.2 (https://downloads.xiph.org/releases/opus/opus-1.5.2.tar.gz),
  BSD-3-Clause, see `opus/COPYING`. Trimmed to the public headers and the C
  float build sources (`src/`, `celt/`, `silk/`, `silk/float/`); no DNN, tests,
  docs or prebuilt binaries. Built by `scripts/build.bat` with
  `-DOPUS_BUILD -DVAR_ARRAYS -DENABLE_HARDENING -DDISABLE_DEBUG_FLOAT`
  (portable C, no x86 intrinsics).
- `opusfile/` - libopusfile 0.12 (https://downloads.xiph.org/releases/opus/opusfile-0.12.tar.gz),
  BSD-3-Clause, see `opusfile/COPYING`. Trimmed to `include/opusfile.h` and the
  filesystem decoder sources (`src/{opusfile.c,info.c,internal.c,internal.h,stream.c,winerrno.h}`);
  HTTP/URL support (`http.c`, `wincerts.c`) is not vendored.
- The three Xiph libraries are compiled as static archives under
  `build/third_party/` and linked into `LightMusic.exe` / `LightMusic-tests.exe`
  and `src/platform/decoder_opus.cpp` (Ogg Opus playback).
