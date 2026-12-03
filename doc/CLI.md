# lzfse command line tool

```
lzfse <command> [options] [FILE...]
lzfse -encode|-decode [-i FILE] [-o FILE] [-v]     (legacy interface)
```

The tool is a filter with explicit file names. There are no suffix rules for
reading: `x` expects `.lzfse` only to derive an output name, and `-o` or
`--stdout` overrides that.

## Commands

| Command | What it does |
|---|---|
| `a FILE...` | compress; `FILE` becomes `FILE.lzfse` |
| `x FILE...` | decompress; `FILE.lzfse` becomes `FILE` |
| `t FILE...` | decode in memory and discard the result; writes nothing |
| `list FILE...` | one line per block: type, decoded bytes, stored bytes |
| `info FILE...` | describe a file: the LZFSE block layout, or "not ours" with exit 0 |
| `bench FILE...` | compress and decompress in memory and report ratio and speed |
| `selftest` | round trips of fixed samples and a 1 MiB pattern |
| `--version`, `-V` | version, compiler and system |
| `--help`, `-h` | usage; `lzfse a --help` for one command |

`list` is a read of the block structure, not a decode: it reports what the
stream declares. LZFSE has no checksum, so there is no CRC column.

## Options

| Option | Meaning |
|---|---|
| `-o FILE` | exact output path (one input file only) |
| `--output-dir=DIR` | write derived outputs into `DIR` |
| `-f`, `--force` | replace an existing output |
| `-q`, `-qq` | hide warnings, then errors too |
| `-n`, `--dry-run` | report what would be written, write nothing |
| `--stdout` | write the result to stdout |
| `-` | read from stdin |
| `--no-verify` | do not verify the output of `a` |
| `--no-sync` | skip the `fsync` of the output file |
| `--max-output=SIZE` | refuse to decode more than SIZE bytes (`k`/`m`/`g`) |
| `--clean-temps` | remove old `NAME.tmp.PID` files before writing (POSIX) |
| `--json` | one JSON object per line for `list` and `info` |
| `--color=auto\|always\|never` | color for warnings and errors (stderr) |
| `--progress=auto\|always\|never`, `--no-progress` | per-file progress lines |
| `-v` | verbose statistics (legacy interface and commands) |
| `--` | end of options; a file named `a` is `./a` or comes after `--` |

## Output names

- `a FILE` writes `FILE.lzfse` in the same directory, or in `--output-dir`.
- `a IN OUT` (two names or `-o OUT`) writes exactly `OUT`.
- `x FILE.lzfse` writes `FILE`; any other suffix is refused with exit 1 unless
  `-o` or `--stdout` says where to write.
- Without `-f` an existing destination is refused with exit 1. The check and
  the replacement are atomic: the output is never overwritten by accident.
- `FILE` may be `-` (stdin). With stdin and no `-o`, the result goes to stdout.

## Several files

`a`, `x`, `t`, `list`, `info` and `bench` accept several files. One failure
does not stop the run: the tool continues and exits 1 at the end. An empty
file is valid; a directory is refused.

## What is verified

| Command | Checks |
|---|---|
| `a` | after compressing, decodes its own output and compares it with the input; a mismatch exits 3 ("This is a bug in lzfse"). `--no-verify` turns this off. With `--stdout` it does not verify and says so once on stderr. |
| `x` | the decode; `--max-output` is applied while the output buffer grows |
| `t` | the decode only: LZFSE stores no size and no checksum |

Damaged input is rejected with exit 1 and no output file is created. The
LZFSE format has no checksum, so silent corruption cannot be detected.

## Exit status

| Status | Meaning |
|---|---|
| 0 | success |
| 1 | a file failed (missing, unreadable, invalid or truncated stream, write error) |
| 2 | usage error (unknown command or option, `-o` with several inputs) |
| 3 | a bug: `a` produced output that does not decode back to the input |
| 130 / 143 / 129 | interrupted / terminated / hangup (the signal's default) |
| 141 | SIGPIPE (the reader closed the pipe) |

## Files and temporary files

The output is written to `NAME.tmp.PID` in the destination directory, synced
and renamed into place. A run that is killed leaves at most that temporary;
the final name is never truncated. `--clean-temps` removes old temporaries of
the tool's own pattern (older than an hour) before writing; it is a no-op on
Windows. `--no-sync` skips the file sync.

Writing over the input file is refused, including through a symbolic link or a
hard link (device and inode on POSIX, file ID on Windows).

## Determinism and threads

The encoder is single-threaded and deterministic: the same input and version
produce the same bytes on the same pointer width. There is no `-th`/`-T`
option. The default build is byte-identical to Apple's encoder below 64 MiB;
from 64 MiB up it uses 256 KiB blocks (same format, different bytes).

## Presentation

Messages go to stderr with the `lzfse: ` prefix. Color is used only on a
terminal, and is disabled by `NO_COLOR`, `TERM=dumb`, `--color=never` or a
pipe. Progress lines (`lzfse: [2/5] FILE`) are printed only when stderr is a
terminal, `-q` is absent and `--json` is off; there is no animation because the
codec reports no progress callbacks. On Windows, ANSI colors are enabled only
when the console supports virtual terminal sequences; XP and the classic
Windows 7 console stay plain ASCII.

## Legacy interface

`-encode`, `-decode`, `-i`, `-o`, `-v` and `-h` keep working with their
previous meaning and their previous overwrite behavior (the legacy interface
replaces the output without `-f`). The new commands are aliases built on the
same codec; the compressed bytes are identical.
