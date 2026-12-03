# Changelog

## Unreleased

- Command line tool: new commands `a`, `x`, `t`, `list`, `info`, `bench` and
  `selftest`, plus `--version`. They build on the same encoder and decoder:
  the compressed bytes do not change.
- `a` verifies its own output before writing it (`--no-verify` turns it off);
  a mismatch exits 3 as an internal bug.
- An existing output is not replaced without `-f`, and writing over the input
  file is refused, including through a symbolic link or a hard link.
- Atomic output: a temporary in the destination directory, sync and rename;
  an interrupted run never leaves a truncated file under the final name.
- Several input files: one failure does not stop the run; it exits 1 at the
  end. Exit status is 0/1/2/3 (success, file, usage, bug) for the new
  commands.
- `list` describes the block structure (type, decoded and stored bytes); `info`
  recognizes a stream by its magic and says "not ours" for anything else;
  `bench` measures both directions on this machine.
- `--json` for `list` and `info`, `--color`/`--progress` with terminal
  detection (`NO_COLOR`, `TERM=dumb`, pipes, old Windows consoles), `-q`,
  `-n`, `--stdout`, `-`, `--output-dir`, `--max-output` and `--clean-temps`.
- The legacy `-encode`/`-decode` interface keeps its previous behavior and
  still overwrites its output, as upstream did.

## 1.0.4 — 2026-10-30

- Command line tool: `-v` no longer prints `inf`/`nan` for an empty input or
  for an operation too fast to measure (division by zero).
- Decoder: the match distance check computes integer offsets instead of a
  pointer one past the end of the destination buffer. Same result, but no
  undefined pointer arithmetic when decoding damaged input.
- Build: fail at compile time on big-endian targets instead of silently
  producing streams that cannot be decoded.
- Build: optional `LZFSE_FAST_ENCODE` (CMake) / `make FAST=1` encoder preset
  (hash width 2 and bounded match scan). On a 52 MB mixed corpus it encodes at
  ~100 MB/s instead of 70 MB/s for +0.2% size; on highly repetitive data the
  gain is much larger (zeros: 19 → 129 MB/s, +18.6% size on that file). The
  format is unchanged and streams cross-decode with Apple's encoder, but the
  output is no longer byte-identical to it. The default build is unchanged.
- Platform support: Windows XP SP3 x86 is now tested and supported (the x86
  binaries pass the test suite, `codec_check` and roundtrips up to 10 MB on a
  real XP SP3 machine). Linux ARM 32-bit (armhf) is no longer supported or
  tested; Linux ARM64 remains supported.

## 1.0.3 — 2026-10-22

- Tests: fix the link of the bundled `codec_check` test on macOS when
  building without AddressSanitizer. It referenced the ASan death callback
  unconditionally, and on Mach-O an undefined weak function is a link
  error; the reference is now compiled only when ASan is enabled.
- Encoder: avoid a negative shift exponent in `fse_init_encoder_table()`
  when a symbol frequency equals the number of states (`k == 0`), flagged by
  UBSan in zpaq-std's full run. `delta1` is unused in that case (the state
  is always >= S0), so it is set to 0. Encoded output is unchanged
  (verified byte-for-byte on 25 corpus files).

## 1.0.2 — 2026-10-22

- Decoder: fix an 8-byte heap over-read when decoding damaged data.
  `fse_in_checked_flush64()` loaded a full 8 bytes before checking the lower
  bound, even when the refill amount was zero and even when fewer than 8
  bytes remained before the end of the caller's input buffer. It now reads
  only the bytes it consumes and rejects out-of-range bit counts. The 32-bit
  stream (`fse_in_checked_flush32()`) had the same problem, plus an unaligned
  4-byte load; both are fixed. Decoded output for valid streams is unchanged.
  Found by zpaq-std's `codec_check` with ASan; the bug is present in Apple's
  upstream LZFSE as well.
- Tests: bundle zpaq-std's `codec_check` (MIT) under `tests/codec_check/` and
  run it on repository files as a CTest, so the sanitizer builds exercise
  exact-size buffers, output caps and damaged input. This is the test that
  reproduces the bug above.

## 1.0.1 — 2026-10-22

- Decoder: avoid unsigned pointer underflow (undefined behavior) in match
  copies with a short distance. `dst[i - D]` underflows `size_t` when `i < D`,
  which UBSan flags as pointer overflow on mutated inputs (#53). The match
  source pointer is now computed explicitly. Decoded output is unchanged
  (verified with the test suite and 150 corpus files).
- `lzfse.h`: add `LZFSE_EX_VERSION_STRING` as an alias of
  `LZFSE_VERSION_STRING`, for codec listings such as `codecinfo`.
- Build: require CMake 3.5 and call `cmake_minimum_required()` before
  `project()`. CMake 4 refuses projects that require less than 3.5, which
  broke configuration on the macOS 14 CI runner.

## 1.0.0 — 2026-10-22

First release of `lzfse-ex`, a fork of the Apple LZFSE reference
implementation (upstream `lzfse-1.0`) focused on portable, robust builds for
Linux, Windows (Windows 7 or later) and macOS.

### Fixed

- Command line tool: compressing an empty file or an empty pipe caused a
  double free and a crash (`malloc(0)`/`realloc(0)`); it now produces a valid
  12-byte stream that decodes back to an empty file (#45, #41, #51, #61).
- Command line tool: decoding corrupt or truncated input used to double the
  output buffer until `malloc` failed (exhausting memory and, on 32-bit
  systems, potentially hanging the machine). Decoding now fails immediately
  with a diagnostic and exit status 1 (#47, #54).
- Encoder: inputs of 2 GiB to 4 GiB overflowed the internal 32-bit offsets,
  silently degrading compression. Inputs of 64 MiB or more are now encoded in
  256 KiB blocks with the encoder state translated between them, so offsets
  stay in range (#64). A 3.2 GB test input compresses byte-identically after a
  roundtrip.
- Command line tool: 64-bit file offsets on 32-bit POSIX systems and on
  Windows (`_FILE_OFFSET_BITS`, `_stat64`), so files larger than 2 GB can be
  read on x86.
- Command line tool: the encoder output buffer is sized using the documented
  `input + 12` bound instead of `input`, so incompressible input no longer
  needs a retry (#4).
- `%zu` is no longer required with MSVC before Visual Studio 2015
  (`%Iu` is used instead).

### Added

- `lzfse_decode_buffer_with_status()`: a decode entry point that reports
  whether the input was decoded (`LZFSE_DECODE_STATUS_OK`), the destination
  buffer was too small (`DST_FULL`), the input was truncated (`SRC_EMPTY`) or
  invalid (`ERROR`), and returns the number of bytes written. This also
  removes the ambiguity between "decoded exactly `dst_size` bytes" and
  "destination full" (#5, #44).
- `LZFSE_VERSION_*` macros in `lzfse.h`.
- `tests/api-tests.c`: API tests covering empty, corrupt, truncated, and
  exactly-sized destination cases.
- `tests/cli-tests.cmake`: command line tests for empty files, garbage input,
  and roundtrips, with timeouts to catch hangs.
- `scripts/ci-matrix.sh`: builds and tests every target available on a Linux
  host (x86 via `-m32`, ARM via cross compilers and qemu-user, Windows via
  MinGW-w64 and Wine) plus an AddressSanitizer/UndefinedBehaviorSanitizer
  build.
- `.github/workflows/ci.yml`: CI for Linux x64/x86/arm64/armhf, MSVC x64/x86,
  MinGW x64 under Wine, macOS Intel/Apple Silicon, and sanitizers.
- Shared library versioning: `liblzfse.so.1.0.0` with SONAME `liblzfse.so.1`
  on Linux, matching `install_name` on macOS (#60).
- `README.md`: supported platforms section.
