# lzfse-ex

**A maintained line of Apple's LZFSE reference codec**: the same LZFSE format and C API, with
portable builds, a hardened decoder, and a command line tool that cannot destroy its input.

| Component | Status |
|---|---|
| CI | [![CI][ci-badge]][ci] |
| Latest release | [![Release][release-badge]][release] |

```sh
lzfse -encode -i file -o file.lzfse
lzfse -decode -i file.lzfse -o file
```

LZFSE is the Lempel-Ziv + Finite State Entropy compressor Apple ships since OS X 10.11 and iOS 9.
It targets deflate-like ratios at higher encode and decode speed. This fork is based on Apple's
lzfse-1.0 and keeps the format and the API unchanged: it is lossless, every stream it writes
decodes with Apple's implementation, and every stream Apple's implementation wrote decodes here.

## What this line adds

- **Inputs over 2 GiB.** A 256 KiB block path fixes the offset overflow reported upstream (#64):
  inputs at or above 64 MiB are split into blocks. The format is unchanged.
- **Windows, including old ones.** MSVC x86/x86-64 and MinGW-w64; Windows x86 works on XP SP3 and
  x86-64 on Windows 7 or later. The x86 build is checked by hand on a real XP SP3 machine; the
  other Windows targets are built and tested in CI (`windows-2022`) and under Wine.
- **`lzfse_decode_buffer_with_status()`.** An additive API that separates "invalid stream",
  "truncated stream" and "output buffer too small", instead of a single failure value.
- **Hardened decoder.** Match offsets are computed as integers, with no pointer arithmetic past the
  end of the destination buffer; damaged input returns an error instead of reading out of bounds.
- **Safe command line tool.** Common `a`/`x`/`t`/`list`/`info`/`bench`/`selftest` commands over the
  unchanged codec; `a` verifies its own output; writing over the input is refused (also through a
  link) and the output is replaced atomically, so an interrupted run never leaves a truncated file.
- **Opt-in fast encoder preset.** `LZFSE_FAST_ENCODE` (CMake) or `make FAST=1` encodes about 45%
  faster on mixed data for about 0.2% more size. Same format; see [Benchmarks](#benchmarks).
- **Little-endian only, by design.** Big-endian targets fail at compile time instead of producing
  streams that cannot be decoded.

## Compatibility

- The LZFSE format and Apple's API (`lzfse.h`) are kept unchanged. Streams interchange in both
  directions with Apple's implementation, macOS, iOS, and third-party decoders.
- **Every stream any version of this line wrote still decodes**, and so does every stream Apple's
  encoder wrote.
- The default build is **byte-identical to Apple's encoder** for inputs below 64 MiB; it was
  verified against Apple's output on a 68-file mixed corpus. At 64 MiB and above the block path
  produces different bytes in the same format, which cross-decodes in both directions.
- Corrupt or truncated input makes the decoder return an error status; the command line tool exits
  with status 1 and leaves no output file behind.
- Big-endian targets are rejected at compile time; the format is little-endian.
- Details and limits: [Compatibility and format][wiki-format].

## Install

There are no prebuilt binaries: build from source (C99 compiler; make or CMake 3.5 or later).

```sh
make                                   # build/bin/lzfse and build/bin/liblzfse.a
# or
cmake -S . -B build && cmake --build build
sudo cmake --install build             # or: make install INSTALL_PREFIX=/usr/local
```

Platforms: Linux x86, x86-64 and ARM64; Windows x86 (XP SP3 or later) and x86-64 (Windows 7 or
later), with MSVC or MinGW-w64; macOS on Intel and Apple Silicon.

The release archive `lzfse-ex-<version>-embed.tar.gz` carries the 14 library `.c`/`.h` files for
vendoring into another project (no command line tool). See [Installing][wiki-installing].

## Using lzfse-ex

```sh
lzfse a file                 # -> file.lzfse
lzfse x file.lzfse           # -> file
lzfse t file.lzfse           # verify, write nothing
lzfse list file.lzfse        # one line per block
lzfse info anything          # describe it, or say it is not ours
lzfse bench file             # measured speed on this machine
lzfse selftest               # internal round trips
```

| Option | Meaning |
|---|---|
| `-o FILE`, `--output-dir=DIR` | exact output, or where derived outputs go |
| `-f`, `--force` | replace an existing output |
| `-q`, `-n`, `--dry-run`, `--stdout`, `-` | quiet, no writes, stdout, stdin |
| `--no-verify`, `--no-sync`, `--max-output=SIZE` | tuning |
| `--json`, `--color=WHEN`, `--progress=WHEN` | machine output and presentation |
| `-encode`, `-decode`, `-i`, `-v` | legacy flags, unchanged |

`a` verifies its output by decoding it and comparing with the input (exit 3 if
they differ); `--no-verify` turns that off. An existing output is not replaced
without `-f`, and writing over the input is refused, also through a link. A
failure on one file does not stop the others; the run exits 1 at the end.
Naming rules and exit codes: [doc/CLI.md](doc/CLI.md) and
[Using lzfse-ex][wiki-using].

## Benchmarks

Compressed size and speed, measured with lzfse-ex 1.0.4 on 2026-12-02: Intel Xeon E5-2697A v4 @
2.60 GHz, Linux x86-64, single thread, CMake Release build, warm cache, best of three runs.
Speeds are end-to-end with the command line tool, including reading and writing the file; the
library-API numbers quoted in older notes (such as the 1.0.4 release notes) are not comparable.

| Dataset | Size | Default | Fast preset |
|---|---|---|---|
| Mixed corpus (text, image, audio, executables, documents) | 52.1 MB | 79.66%, 57.7 MB/s | 79.84%, 83.8 MB/s |
| Repeated log lines | 40.0 MB | 5.33%, 116.4 MB/s | 5.20%, 169.4 MB/s |
| Zeros | 40.0 MB | 24,835 B (0.06%), 9.7 MB/s | 29,444 B (0.07%), 114.1 MB/s |

Decoding the mixed corpus with the default stream runs at 195.3 MB/s on the same machine; the
decoder and its speed do not depend on the preset. The fast preset is not byte-identical to
Apple's, but it writes the same format and was cross-decoded in both directions. Method and more
sets: [Benchmarks][wiki-benchmarks].

## Library

The API is Apple's: `lzfse_encode_buffer()` / `lzfse_decode_buffer()`, plus the additive
`lzfse_decode_buffer_with_status()`.

```c
#include "lzfse.h"

size_t size = lzfse_encode_buffer(out, out_cap, in, in_size, NULL);
if (size == 0) { /* out_cap is too small (or the input is unusable) */ }

size_t decoded = 0;
int status = lzfse_decode_buffer_with_status(out, out_cap, in, in_size,
                                             NULL, &decoded);
if (status != LZFSE_DECODE_STATUS_OK) { /* invalid, truncated, or dst full */ }
```

`aux` may be `NULL`; pass `lzfse_encode_scratch_size()` / `lzfse_decode_scratch_size()` bytes to
avoid an allocation. Header, ownership rules and examples: [Library API][wiki-api]. This codec is
also vendored by [zpaq-std][zpaq-std].

## Safety and robustness

- **Sanitizers in CI.** Every push builds and runs the test suite on every CI platform, and a
  dedicated Linux job runs it under AddressSanitizer and UndefinedBehaviorSanitizer.
- **Corrupt input.** `codec_check` (from zpaq-std) and the round-trip suite exercise random and
  truncated streams: the decoder returns an error status, never reads out of bounds.
- **No partial writes.** The command line tool writes a temporary file in the destination
  directory, syncs it, and renames it into place; a kill, a full disk or a failed decode leaves
  the previous file untouched. Writing over the input is refused.
- **What it does not do.** The LZFSE format has no checksum and no stored size, so the decoder
  cannot detect silent corruption and cannot authenticate data; it does not repair damaged
  streams. If you need integrity, store a hash next to the file.
- **Reporting a bug.** Open an issue at <https://github.com/YadeWira/lzfse-ex/issues> with the
  version, platform, compiler and the command or the smallest input that reproduces it. See the
  [FAQ][wiki-faq].

## Building

```sh
make                                   # Makefile build
cmake -S . -B build && cmake --build build && ctest --test-dir build
./scripts/ci-matrix.sh                 # Linux x64/x86/ARM64, MinGW+Wine, sanitizers
SIZE_MB=3072 ./scripts/test-large-inputs.sh build/matrix/linux-x64/lzfse
```

`ci-matrix.sh` builds and tests every target whose toolchain is installed and reports the ones it
skips; the large-input script covers the block path with inputs over 2 GiB. Toolchains, cross
builds and what each test covers: [Building][wiki-building] and [Testing][wiki-testing].

## License

BSD 3-Clause, Copyright (c) 2015-2016 Apple Inc. See [LICENSE](LICENSE).

[ci]: https://github.com/YadeWira/lzfse-ex/actions/workflows/ci.yml
[ci-badge]: https://github.com/YadeWira/lzfse-ex/actions/workflows/ci.yml/badge.svg
[release]: https://github.com/YadeWira/lzfse-ex/releases/latest
[release-badge]: https://img.shields.io/github/v/release/YadeWira/lzfse-ex
[wiki-api]: https://github.com/YadeWira/lzfse-ex/wiki/Library-API
[wiki-benchmarks]: https://github.com/YadeWira/lzfse-ex/wiki/Benchmarks
[wiki-building]: https://github.com/YadeWira/lzfse-ex/wiki/Building
[wiki-faq]: https://github.com/YadeWira/lzfse-ex/wiki/FAQ
[wiki-format]: https://github.com/YadeWira/lzfse-ex/wiki/Compatibility-and-format
[wiki-installing]: https://github.com/YadeWira/lzfse-ex/wiki/Installing
[wiki-testing]: https://github.com/YadeWira/lzfse-ex/wiki/Testing
[wiki-using]: https://github.com/YadeWira/lzfse-ex/wiki/Using-lzfse-ex
[zpaq-std]: https://github.com/YadeWira/zpaq-std
