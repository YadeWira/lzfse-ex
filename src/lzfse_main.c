/*
Copyright (c) 2015-2016, Apple Inc. All rights reserved.

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:

1.  Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.

2.  Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer
    in the documentation and/or other materials provided with the distribution.

3.  Neither the name of the copyright holder(s) nor the names of any contributors may be used to endorse or promote products derived
    from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE
COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*/

// LZFSE command line tool

#if !defined(_POSIX_C_SOURCE) || (_POSIX_C_SOURCE < 200112L)
#  undef _POSIX_C_SOURCE
#  define _POSIX_C_SOURCE 200112L
#endif

// On 32-bit POSIX systems, make off_t 64 bits so that files larger than 2 GB
// can be read. Must be defined before any system header is included.
#if !defined(_WIN32) && !defined(_FILE_OFFSET_BITS)
#  define _FILE_OFFSET_BITS 64
#endif

#if defined(_MSC_VER) && _MSC_VER < 1900
#  define LZFSE_SIZE_FMT "%Iu" // MSVC before 2015 does not support %zu
#else
#  define LZFSE_SIZE_FMT "%zu"
#endif

#if defined(_MSC_VER)
#  if !defined(_CRT_NONSTDC_NO_DEPRECATE)
#    define _CRT_NONSTDC_NO_DEPRECATE
#  endif
#  if !defined(_CRT_SECURE_NO_WARNINGS)
#    define _CRT_SECURE_NO_WARNINGS
#  endif
#  if !defined(__clang__)
#    define inline __inline
#  endif
#endif

#include "lzfse.h"
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

#if defined(_WIN32)
#  include <io.h>
#  include <process.h>
#  if !defined(WIN32_LEAN_AND_MEAN)
#    define WIN32_LEAN_AND_MEAN
#  endif
#  if !defined(NOMINMAX)
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif
// MinGW is both _WIN32 and POSIX-ish: it uses gettimeofday() in get_time().
#if !defined(_MSC_VER)
#  include <sys/time.h>
#  include <unistd.h>
#endif
#if !defined(_WIN32)
#  include <dirent.h>
#  include <signal.h>
#endif

#define LZFSE_SUFFIX ".lzfse"

// Same as realloc(x,s), except x is freed when realloc fails
static inline void *lzfse_reallocf(void *x, size_t s) {
  void *y = realloc(x, s);
  if (y == 0) {
    free(x);
    return 0;
  }
  return y;
}

static double get_time(void) {
#if defined(_MSC_VER)
  LARGE_INTEGER count, freq;
  if (QueryPerformanceFrequency(&freq) && QueryPerformanceCounter(&count)) {
    return (double)count.QuadPart / (double)freq.QuadPart;
  }
  return 1.0e-3 * (double)GetTickCount();
#else
  struct timeval tv;
  if (gettimeofday(&tv, 0) != 0)
    return 0.0;
  return (double)tv.tv_sec + 1.0e-6 * (double)tv.tv_usec;
#endif
}

//--------------------
// Diagnostics and presentation

static int g_color = 0;    // 1 if ANSI colors may be written to stderr
static int g_quiet = 0;    // 1 hides warnings, 2 hides errors too
static int g_progress = 0; // 1 if stderr is a terminal

static int stream_is_tty(FILE *f) {
#if defined(_WIN32)
  return _isatty(_fileno(f));
#else
  return isatty(fileno(f)) != 0;
#endif
}

#if defined(_WIN32)
#  if !defined(ENABLE_VIRTUAL_TERMINAL_PROCESSING)
#    define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#  endif
// Enable ANSI sequences on the console when the OS supports them. XP and the
// classic Windows 7 console fail here, and the caller then stays plain.
static int enable_vt(void) {
  HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
  DWORD mode;
  if (h == INVALID_HANDLE_VALUE || !GetConsoleMode(h, &mode))
    return 0;
  return SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
}
#endif

// mode: 0 auto, 1 always, 2 never
static void init_presentation(int color_mode, int progress_mode, int quiet) {
  const char *no_color = getenv("NO_COLOR");
  const char *term = getenv("TERM");
  int tty = stream_is_tty(stderr);
  g_quiet = quiet;
  g_progress = tty && quiet < 2;
  if (color_mode == 2) {
    g_color = 0;
  } else if (color_mode == 1) {
#if defined(_WIN32)
    g_color = enable_vt();
#else
    g_color = 1;
#endif
  } else {
#if defined(_WIN32)
    g_color = tty && (no_color == 0 || no_color[0] == 0) &&
              !(term != 0 && strcmp(term, "dumb") == 0) && enable_vt();
#else
    g_color = tty && (no_color == 0 || no_color[0] == 0) &&
              !(term != 0 && strcmp(term, "dumb") == 0);
#endif
  }
}

static void vmsg(const char *kind, const char *fmt, va_list ap) {
  const char *color = "";
  const char *reset = "";
  if (g_color) {
    if (strcmp(kind, "error") == 0) {
      color = "\033[31m";
      reset = "\033[0m";
    } else if (strcmp(kind, "warning") == 0) {
      color = "\033[33m";
      reset = "\033[0m";
    }
  }
  fprintf(stderr, "%slzfse: ", color);
  vfprintf(stderr, fmt, ap);
  fprintf(stderr, "%s", reset);
  fflush(stderr);
}

static void errf(const char *fmt, ...) {
  if (g_quiet >= 2)
    return;
  va_list ap;
  va_start(ap, fmt);
  vmsg("error", fmt, ap);
  va_end(ap);
}

static void notef(const char *fmt, ...) {
  if (g_quiet >= 1)
    return;
  va_list ap;
  va_start(ap, fmt);
  vmsg("note", fmt, ap);
  va_end(ap);
}

//--------------------
// Small portability helpers

#if defined(_WIN32)
typedef struct _stat64 lzfse_stat_t;
#  define LZFSE_STAT _stat64
#else
typedef struct stat lzfse_stat_t;
#  define LZFSE_STAT stat
#endif

static int path_is_dir(const char *path) {
  lzfse_stat_t st;
  if (LZFSE_STAT(path, &st) != 0)
    return 0;
#if defined(_WIN32)
  return (st.st_mode & _S_IFDIR) != 0;
#else
  return S_ISDIR(st.st_mode) != 0;
#endif
}

static int path_exists(const char *path) {
  lzfse_stat_t st;
  return LZFSE_STAT(path, &st) == 0;
}

#if !defined(_WIN32)
// True if both stat results describe the same file.
static int same_file_stat(const lzfse_stat_t *a, const lzfse_stat_t *b) {
  return a->st_dev == b->st_dev && a->st_ino == b->st_ino;
}
#else
// True if the open input and the pathname refer to the same file. The check
// uses file IDs from GetFileInformationByHandle, which resolves symbolic links
// and distinguishes hard links; the stat fields are not reliable on Windows.
static int same_file_handle(HANDLE in, const char *path) {
  BY_HANDLE_FILE_INFORMATION in_info, out_info;
  int same = 0;
  HANDLE out = CreateFileA(path, 0,
                           FILE_SHARE_READ | FILE_SHARE_WRITE |
                               FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS,
                           NULL);
  if (out == INVALID_HANDLE_VALUE)
    return 0;
  if (GetFileInformationByHandle(in, &in_info) &&
      GetFileInformationByHandle(out, &out_info))
    same = in_info.dwVolumeSerialNumber == out_info.dwVolumeSerialNumber &&
           in_info.nFileIndexHigh == out_info.nFileIndexHigh &&
           in_info.nFileIndexLow == out_info.nFileIndexLow;
  CloseHandle(out);
  return same;
}
#endif

// True if the destination names the input file (directly or through a link).
// A missing destination, stdin, or stdout is never the input.
static int output_is_input(const char *in_path, const char *out_path) {
  if (in_path == 0 || out_path == 0 || strcmp(in_path, "-") == 0)
    return 0;
#if defined(_WIN32)
  {
    int fd = open(in_path, O_RDONLY | O_BINARY);
    int same;
    if (fd < 0)
      return 0;
    same = same_file_handle((HANDLE)_get_osfhandle(fd), out_path);
    close(fd);
    return same;
  }
#else
  {
    lzfse_stat_t a, b;
    if (LZFSE_STAT(in_path, &a) != 0)
      return 0;
    if (LZFSE_STAT(out_path, &b) != 0)
      return 0;
    return same_file_stat(&a, &b);
  }
#endif
}

//--------------------
// Exit status

enum {
  EXIT_OK = 0,
  EXIT_FILE = 1, // a file failed
  EXIT_USAGE = 2,
  EXIT_BUG = 3
};

//--------------------
// Temporary cleanup on signals

#if !defined(_WIN32)
static char g_temp_path[4096];
static volatile sig_atomic_t g_temp_active = 0;

static void on_signal(int sig) {
  if (g_temp_active)
    remove(g_temp_path);
  signal(sig, SIG_DFL);
  raise(sig);
}

static void install_signal_handlers(void) {
  signal(SIGINT, on_signal);
  signal(SIGTERM, on_signal);
#if defined(SIGHUP)
  signal(SIGHUP, on_signal);
#endif
}
#else
static void install_signal_handlers(void) {}
#endif

//--------------------
// Buffered file I/O

// Read a whole file (or stdin when path is NULL or "-").
static int read_input(const char *path, uint8_t **buf_out, size_t *size_out,
                      lzfse_stat_t *st_out, int *in_fd_out) {
  size_t allocated = 0, size = 0;
  uint8_t *buf = 0;
  int fd = -1;
  lzfse_stat_t st;
  memset(&st, 0, sizeof(st));

  if (path != 0 && strcmp(path, "-") != 0) {
    if (path_is_dir(path)) {
      errf("%s: is a directory\n", path);
      return EXIT_FILE;
    }
#if defined(_WIN32)
    fd = open(path, O_RDONLY | O_BINARY);
#else
    fd = open(path, O_RDONLY);
#endif
    if (fd < 0) {
      errf("%s: cannot open\n", path);
      return EXIT_FILE;
    }
#if defined(_WIN32)
    if (_fstat64(fd, &st) != 0) {
#else
    if (fstat(fd, &st) != 0) {
#endif
      errf("%s: cannot stat\n", path);
      close(fd);
      return EXIT_FILE;
    }
    if (st.st_size < 0 || (uint64_t)st.st_size > (uint64_t)SIZE_MAX) {
      errf("%s: file is too large\n", path);
      close(fd);
      return EXIT_FILE;
    }
    allocated = (size_t)st.st_size;
  } else {
    allocated = 1 << 20;
    fd = 0;
#if defined(_WIN32)
    if (setmode(fd, O_BINARY) == -1) {
      errf("stdin: cannot set binary mode\n");
      return EXIT_FILE;
    }
#endif
  }
  if (allocated == 0)
    allocated = 1;
  buf = (uint8_t *)malloc(allocated);
  if (buf == 0) {
    errf("out of memory\n");
    if (path != 0 && strcmp(path, "-") != 0)
      close(fd);
    return EXIT_FILE;
  }

  while (1) {
    if (size == allocated) {
      size_t next;
      if (allocated < (100u << 20))
        next = allocated * 2;
      else
        next = allocated + (100u << 20);
      if (next <= allocated) {
        errf("input is too large\n");
        free(buf);
        if (path != 0 && strcmp(path, "-") != 0)
          close(fd);
        return EXIT_FILE;
      }
      allocated = next;
      buf = (uint8_t *)lzfse_reallocf(buf, allocated);
      if (buf == 0) {
        errf("out of memory\n");
        if (path != 0 && strcmp(path, "-") != 0)
          close(fd);
        return EXIT_FILE;
      }
    }
    {
      ptrdiff_t r = read(fd, buf + size, allocated - size);
      if (r < 0) {
        errf("%s: read failed\n", path != 0 ? path : "stdin");
        free(buf);
        if (path != 0 && strcmp(path, "-") != 0)
          close(fd);
        return EXIT_FILE;
      }
      if (r == 0)
        break;
      size += (size_t)r;
    }
  }
  if (path != 0 && strcmp(path, "-") != 0) {
    close(fd);
    fd = -1;
  }
  *buf_out = buf;
  *size_out = size;
  if (st_out != 0)
    *st_out = st;
  if (in_fd_out != 0)
    *in_fd_out = fd;
  return EXIT_OK;
}

//--------------------
// Compression and decompression of buffers

static int encode_buffer(const uint8_t *in, size_t in_size, uint8_t **out_out,
                         size_t *out_size) {
  size_t allocated, size;
  uint8_t *out;
  size_t aux_size = lzfse_encode_scratch_size();
  void *aux = aux_size ? malloc(aux_size) : 0;
  if (aux_size != 0 && aux == 0) {
    errf("out of memory\n");
    return EXIT_FILE;
  }
  if (in_size > SIZE_MAX - 12) {
    free(aux);
    errf("input is too large\n");
    return EXIT_FILE;
  }
  allocated = in_size + 12;
  out = (uint8_t *)malloc(allocated);
  if (out == 0) {
    free(aux);
    errf("out of memory\n");
    return EXIT_FILE;
  }
  while (1) {
    size = lzfse_encode_buffer(out, allocated, in, in_size, aux);
    if (size != 0)
      break;
    if (allocated > SIZE_MAX / 2) {
      free(out);
      free(aux);
      errf("output is too large\n");
      return EXIT_FILE;
    }
    allocated *= 2;
    out = (uint8_t *)lzfse_reallocf(out, allocated);
    if (out == 0) {
      free(aux);
      errf("out of memory\n");
      return EXIT_FILE;
    }
  }
  free(aux);
  *out_out = out;
  *out_size = size;
  return EXIT_OK;
}

// max_output == 0 means no limit.
static int decode_buffer(const uint8_t *in, size_t in_size, uint8_t **out_out,
                         size_t *out_size, size_t max_output) {
  size_t allocated = in_size > SIZE_MAX / 4 ? SIZE_MAX / 2 : 4 * in_size;
  uint8_t *out;
  size_t aux_size = lzfse_decode_scratch_size();
  void *aux = aux_size ? malloc(aux_size) : 0;
  if (aux_size != 0 && aux == 0) {
    errf("out of memory\n");
    return EXIT_FILE;
  }
  if (max_output != 0 && allocated > max_output)
    allocated = max_output;
  if (allocated == 0)
    allocated = 1;
  out = (uint8_t *)malloc(allocated);
  if (out == 0) {
    free(aux);
    errf("out of memory\n");
    return EXIT_FILE;
  }
  while (1) {
    size_t decoded = 0;
    int status = lzfse_decode_buffer_with_status(
        out, allocated, in, in_size, aux, &decoded);
    if (status == LZFSE_DECODE_STATUS_OK) {
      free(aux);
      *out_out = out;
      *out_size = decoded;
      return EXIT_OK;
    }
    if (status == LZFSE_DECODE_STATUS_SRC_EMPTY) {
      errf("input is truncated\n");
      free(out);
      free(aux);
      return EXIT_FILE;
    }
    if (status != LZFSE_DECODE_STATUS_DST_FULL) {
      errf("input is not a valid LZFSE stream\n");
      free(out);
      free(aux);
      return EXIT_FILE;
    }
    if (max_output != 0 && allocated >= max_output) {
      errf("output would exceed --max-output\n");
      free(out);
      free(aux);
      return EXIT_FILE;
    }
    if (allocated > SIZE_MAX / 2) {
      errf("output is too large\n");
      free(out);
      free(aux);
      return EXIT_FILE;
    }
    {
      size_t next = allocated * 2;
      if (max_output != 0 && next > max_output)
        next = max_output;
      allocated = next;
    }
    out = (uint8_t *)lzfse_reallocf(out, allocated);
    if (out == 0) {
      free(aux);
      errf("out of memory\n");
      return EXIT_FILE;
    }
  }
}

//--------------------
// Output files

// Write buf to path without leaving a truncated file under the final name.
// With force == 0 an existing destination is refused (atomically: link/rename
// without replacement).
static int write_output_file(const char *path, const uint8_t *buf, size_t size,
                             int force, int no_sync) {
  size_t path_len = strlen(path);
  char *tmp;
  int fd;
  int failed = 0;

  if (!force && path_exists(path)) {
    errf("%s: output file exists (use -f to overwrite)\n", path);
    return EXIT_FILE;
  }

  tmp = (char *)malloc(path_len + 32);
  if (tmp == 0) {
    errf("out of memory\n");
    return EXIT_FILE;
  }
#if defined(_WIN32)
  sprintf(tmp, "%s.tmp.%ld", path, (long)_getpid());
#else
  sprintf(tmp, "%s.tmp.%ld", path, (long)getpid());
#endif
#if defined(_WIN32)
  fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_BINARY, S_IWRITE);
#else
  fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0644);
#endif
  if (fd < 0) {
    errf("%s: cannot create temporary file\n", tmp);
    free(tmp);
    return EXIT_FILE;
  }
#if !defined(_WIN32)
  if (strlen(tmp) < sizeof(g_temp_path)) {
    strcpy(g_temp_path, tmp);
    g_temp_active = 1;
  }
#endif

  for (size_t pos = 0; pos < size;) {
    ptrdiff_t w = write(fd, buf + pos, size - pos);
    if (w <= 0) {
      failed = 1;
      break;
    }
    pos += (size_t)w;
  }
  if (!failed && !no_sync) {
#if defined(_WIN32)
    if (_commit(fd) != 0)
      failed = 1;
#else
    if (fsync(fd) != 0)
      failed = 1;
#endif
  }
  if (close(fd) != 0)
    failed = 1;
  if (failed) {
    remove(tmp);
    free(tmp);
#if !defined(_WIN32)
    g_temp_active = 0;
#endif
    errf("%s: write failed\n", path);
    return EXIT_FILE;
  }

#if defined(_WIN32)
  {
    DWORD flags = force ? MOVEFILE_REPLACE_EXISTING : 0;
    if (!MoveFileExA(tmp, path, flags)) {
      remove(tmp);
      free(tmp);
      errf("%s: cannot rename the temporary into place\n", path);
      return EXIT_FILE;
    }
  }
#else
  if (!force) {
    // link() fails if the destination exists, which keeps a concurrent writer
    // from being overwritten; unlink the temporary afterwards.
    if (link(tmp, path) != 0) {
      errf("%s: output file exists (use -f to overwrite)\n", path);
      remove(tmp);
      free(tmp);
      g_temp_active = 0;
      return EXIT_FILE;
    }
    remove(tmp);
  } else if (rename(tmp, path) != 0) {
    errf("%s: cannot rename the temporary into place\n", path);
    remove(tmp);
    free(tmp);
    g_temp_active = 0;
    return EXIT_FILE;
  }
#endif
#if !defined(_WIN32)
  g_temp_active = 0;
#endif
  free(tmp);
  return EXIT_OK;
}

static int write_stdout(const uint8_t *buf, size_t size) {
  int fd = 1;
#if defined(_WIN32)
  if (setmode(fd, O_BINARY) == -1) {
    errf("stdout: cannot set binary mode\n");
    return EXIT_FILE;
  }
#endif
  for (size_t pos = 0; pos < size;) {
    ptrdiff_t w = write(fd, buf + pos, size - pos);
    if (w < 0) {
      errf("stdout: write failed\n");
      return EXIT_FILE;
    }
    if (w == 0) {
      errf("stdout: write failed\n");
      return EXIT_FILE;
    }
    pos += (size_t)w;
  }
  return EXIT_OK;
}

// Remove temporary files left by an interrupted run: "<name>.tmp.<pid>"
// entries in the same directory, older than an hour.
static void clean_temps(const char *path) {
#if !defined(_WIN32)
  char dir[4096];
  const char *slash = strrchr(path, '/');
  size_t dirlen;
  DIR *d;
  struct dirent *e;
  char prefix[4096];
  time_t now = time(0);
  if (slash == 0) {
    strcpy(dir, ".");
    dirlen = 1;
  } else {
    dirlen = (size_t)(slash - path);
    if (dirlen == 0)
      dirlen = 1;
    if (dirlen >= sizeof(dir))
      return;
    memcpy(dir, path, dirlen);
    dir[dirlen] = 0;
  }
  {
    const char *nm = slash ? slash + 1 : path;
    size_t nl = strlen(nm);
    if (nl + 5 > sizeof(prefix))
      return;
    memcpy(prefix, nm, nl);
    memcpy(prefix + nl, ".tmp.", 6);
  }
  d = opendir(dir);
  if (d == 0)
    return;
  while ((e = readdir(d)) != 0) {
    struct stat st;
    char full[4096];
    size_t n = strlen(e->d_name);
    size_t p = strlen(prefix);
    if (n <= p || strncmp(e->d_name, prefix, p) != 0)
      continue;
    {
      const char *pid = e->d_name + p;
      int digits = 1;
      for (const char *q = pid; *q; q++)
        if (*q < '0' || *q > '9') {
          digits = 0;
          break;
        }
      if (!digits)
        continue;
    }
    {
      size_t dl = strlen(dir), nl2 = strlen(e->d_name);
      if (dl + 1 + nl2 + 1 > sizeof(full))
        continue;
      memcpy(full, dir, dl);
      full[dl] = '/';
      memcpy(full + dl + 1, e->d_name, nl2 + 1);
    }
    if (stat(full, &st) == 0 && now - st.st_mtime > 3600 && S_ISREG(st.st_mode))
      remove(full);
  }
  closedir(d);
#else
  (void)path;
#endif
}

//--------------------
// Command line options

typedef struct {
  const char *out;      // -o FILE
  const char *out_dir;  // --output-dir=DIR
  int force;            // -f
  int quiet;            // -q, -qq
  int dry_run;          // -n
  int to_stdout;        // --stdout
  int no_verify;        // --no-verify
  int no_sync;          // --no-sync
  int clean;            // --clean-temps
  int json;             // --json
  int verbose;          // -v
  size_t max_output;    // --max-output=SIZE (0 = none)
  int color_mode;       // 0 auto, 1 always, 2 never
  int progress_mode;    // 0 auto, 1 always, 2 never
} options;

static void options_init(options *o) {
  memset(o, 0, sizeof(*o));
  o->color_mode = 0;
  o->progress_mode = 0;
}

static int parse_size(const char *s, size_t *out) {
  char *end = 0;
  unsigned long long v = strtoull(s, &end, 10);
  if (end == s)
    return -1;
  if (*end == 'k' || *end == 'K')
    v <<= 10, end++;
  else if (*end == 'm' || *end == 'M')
    v <<= 20, end++;
  else if (*end == 'g' || *end == 'G')
    v <<= 30, end++;
  if (*end != 0)
    return -1;
  *out = (size_t)v;
  return 0;
}

static int parse_color_mode(const char *v, int *out) {
  if (strcmp(v, "auto") == 0)
    *out = 0;
  else if (strcmp(v, "always") == 0)
    *out = 1;
  else if (strcmp(v, "never") == 0)
    *out = 2;
  else
    return -1;
  return 0;
}

static const char *option_value(const char *arg, const char *name) {
  size_t n = strlen(name);
  if (strncmp(arg, name, n) != 0)
    return 0;
  if (arg[n] == '=')
    return arg + n + 1;
  return 0;
}

// Parse one option. Returns 1 if consumed, 0 if it is not an option, -1 on
// error. Values may follow with '=' or as the next argument.
static int parse_option(int argc, char **argv, int *i, options *o, int legacy) {
  const char *a = argv[*i];
  const char *v;
  if (strcmp(a, "--") == 0)
    return 0;
  if (strcmp(a, "-f") == 0 || strcmp(a, "--force") == 0) {
    o->force = 1;
    return 1;
  }
  if (strcmp(a, "-q") == 0) {
    o->quiet++;
    return 1;
  }
  if (strcmp(a, "-n") == 0 || strcmp(a, "--dry-run") == 0) {
    o->dry_run = 1;
    return 1;
  }
  if (strcmp(a, "--stdout") == 0) {
    o->to_stdout = 1;
    return 1;
  }
  if (strcmp(a, "--no-verify") == 0) {
    o->no_verify = 1;
    return 1;
  }
  if (strcmp(a, "--no-sync") == 0) {
    o->no_sync = 1;
    return 1;
  }
  if (strcmp(a, "--clean-temps") == 0) {
    o->clean = 1;
    return 1;
  }
  if (strcmp(a, "--json") == 0) {
    o->json = 1;
    return 1;
  }
  if (strcmp(a, "-v") == 0) {
    o->verbose++;
    return 1;
  }
  if ((v = option_value(a, "--color")) != 0) {
    if (parse_color_mode(v, &o->color_mode) != 0) {
      errf("invalid --color value '%s'\n", v);
      return -1;
    }
    return 1;
  }
  if (strcmp(a, "--color") == 0 && *i + 1 < argc) {
    if (parse_color_mode(argv[++*i], &o->color_mode) != 0) {
      errf("invalid --color value\n");
      return -1;
    }
    return 1;
  }
  if ((v = option_value(a, "--progress")) != 0) {
    if (parse_color_mode(v, &o->progress_mode) != 0) {
      errf("invalid --progress value '%s'\n", v);
      return -1;
    }
    return 1;
  }
  if (strcmp(a, "--progress") == 0 && *i + 1 < argc) {
    if (parse_color_mode(argv[++*i], &o->progress_mode) != 0) {
      errf("invalid --progress value\n");
      return -1;
    }
    return 1;
  }
  if (strcmp(a, "--no-progress") == 0) {
    o->progress_mode = 2;
    return 1;
  }
  if ((v = option_value(a, "--output-dir")) != 0) {
    o->out_dir = v;
    return 1;
  }
  if (strcmp(a, "--output-dir") == 0 && *i + 1 < argc) {
    o->out_dir = argv[++*i];
    return 1;
  }
  if ((v = option_value(a, "--max-output")) != 0) {
    if (parse_size(v, &o->max_output) != 0) {
      errf("invalid --max-output value '%s'\n", v);
      return -1;
    }
    return 1;
  }
  if (strcmp(a, "--max-output") == 0 && *i + 1 < argc) {
    if (parse_size(argv[++*i], &o->max_output) != 0) {
      errf("invalid --max-output value\n");
      return -1;
    }
    return 1;
  }
  if (strcmp(a, "-o") == 0 && *i + 1 < argc) {
    o->out = argv[++*i];
    return 1;
  }
  if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
    if (legacy)
      return 0;
    return 2; // caller prints the command help
  }
  return 0;
}

//--------------------
// Naming and per-file operations

static const char *base_name(const char *path) {
  const char *s = strrchr(path, '/');
  const char *b = strrchr(path, '\\');
  if (b != 0 && (s == 0 || b > s))
    s = b;
  return s ? s + 1 : path;
}

static char *join_path(const char *dir, const char *name) {
  size_t d = strlen(dir), n = strlen(name);
  int sep = (d > 0 && (dir[d - 1] == '/' || dir[d - 1] == '\\')) ? 0 : 1;
  char *p = (char *)malloc(d + (size_t)sep + n + 1);
  if (p == 0)
    return 0;
  memcpy(p, dir, d);
  if (sep)
    p[d++] = '/';
  memcpy(p + d, name, n);
  p[d + n] = 0;
  return p;
}

static char *with_suffix(const char *path, const char *suffix,
                         const char *out_dir) {
  const char *base = base_name(path);
  size_t blen = strlen(base), slen = strlen(suffix);
  char *name = (char *)malloc(blen + slen + 1);
  if (name == 0)
    return 0;
  memcpy(name, base, blen);
  memcpy(name + blen, suffix, slen + 1);
  if (out_dir != 0) {
    char *joined = join_path(out_dir, name);
    free(name);
    return joined;
  }
  {
    // keep the input's directory
    size_t dlen = (size_t)(base - path);
    char *full = (char *)malloc(dlen + strlen(name) + 1);
    if (full == 0) {
      free(name);
      return 0;
    }
    memcpy(full, path, dlen);
    strcpy(full + dlen, name);
    free(name);
    return full;
  }
}

static char *strip_suffix(const char *path, const char *suffix) {
  size_t plen = strlen(path), slen = strlen(suffix);
  if (plen <= slen || strcmp(path + plen - slen, suffix) != 0)
    return 0;
  {
    char *p = (char *)malloc(plen - slen + 1);
    if (p == 0)
      return 0;
    memcpy(p, path, plen - slen);
    p[plen - slen] = 0;
    return p;
  }
}

static void report_ratio(const char *name, size_t raw, size_t cmp,
                         double elapsed) {
  if (raw == 0) {
    fprintf(stderr,
            "lzfse: %s: 0 -> " LZFSE_SIZE_FMT " bytes (empty input)\n", name,
            cmp);
    return;
  }
  fprintf(stderr,
          "lzfse: %s: " LZFSE_SIZE_FMT " -> " LZFSE_SIZE_FMT
          " bytes (%.2f%%), %.2f MB/s\n",
          name, raw, cmp, 100.0 * (double)cmp / (double)raw,
          elapsed > 0 ? (double)raw / 1048576.0 / elapsed : 0.0);
}

// Compress one file. Returns EXIT_OK or EXIT_FILE/EXIT_BUG.
static int compress_one(const char *in_path, const char *out_path,
                        const options *o) {
  uint8_t *in = 0, *cmp = 0, *check = 0;
  size_t in_size = 0, cmp_size = 0, check_size = 0;
  int rc;
  double t0, t1;
  const char *name = strcmp(in_path, "-") == 0 ? "stdin" : in_path;

  t0 = get_time();
  rc = read_input(in_path, &in, &in_size, 0, 0);
  if (rc != EXIT_OK)
    return rc;
  rc = encode_buffer(in, in_size, &cmp, &cmp_size);
  t1 = get_time();
  if (rc != EXIT_OK) {
    free(in);
    return rc;
  }

  if (!o->no_verify && !o->to_stdout && out_path != 0) {
    rc = decode_buffer(cmp, cmp_size, &check, &check_size, 0);
    if (rc != EXIT_OK) {
      free(in);
      free(cmp);
      return EXIT_BUG; // the encoder produced something it cannot decode
    }
    if (check_size != in_size ||
        (in_size != 0 && memcmp(check, in, in_size) != 0)) {
      errf("%s: verification failed; the encoder output does not match the "
           "input. This is a bug in lzfse.\n",
           name);
      free(in);
      free(cmp);
      free(check);
      return EXIT_BUG;
    }
    free(check);
    check = 0;
  } else if (o->to_stdout && !o->no_verify && !o->quiet) {
    notef("%s: not verifying the output because it goes to stdout\n", name);
  }

  if (o->verbose && g_quiet < 1)
    report_ratio(name, in_size, cmp_size, t1 - t0);

  rc = EXIT_OK;
  if (o->dry_run) {
    if (g_quiet < 1)
      fprintf(stderr, "lzfse: %s: would write %s\n", name,
              out_path ? out_path : "stdout");
  } else if (o->to_stdout || out_path == 0) {
    rc = write_stdout(cmp, cmp_size);
  } else {
    if (output_is_input(in_path, out_path)) {
      errf("%s: refusing to overwrite the input file\n", out_path);
      free(in);
      free(cmp);
      return EXIT_FILE;
    }
    if (o->clean)
      clean_temps(out_path);
    rc = write_output_file(out_path, cmp, cmp_size, o->force, o->no_sync);
  }
  free(in);
  free(cmp);
  return rc;
}

static int decompress_one(const char *in_path, const char *out_path,
                          const options *o, int test_only) {
  uint8_t *in = 0, *out = 0;
  size_t in_size = 0, out_size = 0;
  int rc;
  double t0, t1;
  const char *name = strcmp(in_path, "-") == 0 ? "stdin" : in_path;

  t0 = get_time();
  rc = read_input(in_path, &in, &in_size, 0, 0);
  if (rc != EXIT_OK)
    return rc;
  rc = decode_buffer(in, in_size, &out, &out_size, o->max_output);
  t1 = get_time();
  free(in);
  if (rc != EXIT_OK)
    return rc;

  if (o->verbose && g_quiet < 1)
    report_ratio(name, out_size, in_size, t1 - t0);

  rc = EXIT_OK;
  if (test_only) {
    /* nothing to write */
  } else if (o->dry_run) {
    if (g_quiet < 1)
      fprintf(stderr, "lzfse: %s: would write %s\n", name,
              out_path ? out_path : "stdout");
  } else if (o->to_stdout || out_path == 0) {
    rc = write_stdout(out, out_size);
  } else {
    if (output_is_input(in_path, out_path)) {
      errf("%s: refusing to overwrite the input file\n", out_path);
      free(out);
      return EXIT_FILE;
    }
    if (o->clean)
      clean_temps(out_path);
    rc = write_output_file(out_path, out, out_size, o->force, o->no_sync);
  }
  free(out);
  return rc;
}

//--------------------
// Commands

static int command_files(const char *cmd, int argc, char **argv, options *o) {
  int i = 2;
  int failures = 0, files = 0, end_of_options = 0;
  int compress = strcmp(cmd, "a") == 0;
  int test_only = strcmp(cmd, "t") == 0;

  for (; i < argc; i++) {
    const char *a = argv[i];
    if (!end_of_options && strcmp(a, "--") == 0) {
      end_of_options = 1;
      continue;
    }
    if (!end_of_options && a[0] == '-' && a[1] != 0) {
      int r = parse_option(argc, argv, &i, o, 0);
      if (r == 2) {
        printf("Usage: lzfse %s [options] FILE...\n", cmd);
        return EXIT_OK;
      }
      if (r == 1)
        continue;
      errf("unknown option '%s'\n", a);
      return EXIT_USAGE;
    }
    files++;
  }
  if (files == 0) {
    errf("%s: no input files\n", cmd);
    return EXIT_USAGE;
  }
  if (o->out != 0 && files > 1) {
    errf("-o cannot be used with more than one input file\n");
    return EXIT_USAGE;
  }
  init_presentation(o->color_mode, o->progress_mode, o->quiet);

  i = 2;
  end_of_options = 0;
  files = 0;
  for (; i < argc; i++) {
    const char *a = argv[i];
    char *out_path = 0;
    int rc;
    if (!end_of_options && strcmp(a, "--") == 0) {
      end_of_options = 1;
      continue;
    }
    if (!end_of_options && a[0] == '-' && a[1] != 0) {
      options dummy = *o;
      (void)parse_option(argc, argv, &i, &dummy, 0);
      continue;
    }
    files++;
    if (g_progress && !o->json)
      fprintf(stderr, "lzfse: [%d] %s\n", files, a);

    if (compress) {
      if (o->out != 0)
        out_path = (char *)o->out;
      else if (o->to_stdout)
        out_path = 0;
      else {
        out_path = with_suffix(a, LZFSE_SUFFIX, o->out_dir);
        if (out_path == 0) {
          failures++;
          continue;
        }
      }
      rc = compress_one(a, out_path, o);
    } else {
      if (o->out != 0)
        out_path = (char *)o->out;
      else if (o->to_stdout || strcmp(a, "-") == 0)
        out_path = 0;
      else {
        out_path = strip_suffix(a, LZFSE_SUFFIX);
        if (out_path == 0) {
          errf("%s: expected a %s suffix (use -o or --stdout)\n", a,
               LZFSE_SUFFIX);
          failures++;
          continue;
        }
        if (o->out_dir != 0) {
          char *joined = join_path(o->out_dir, base_name(out_path));
          free(out_path);
          out_path = joined;
        }
      }
      rc = decompress_one(a, out_path, o, test_only);
    }
    if (rc != EXIT_OK)
      failures++;
    if (out_path != 0 && out_path != o->out)
      free(out_path);
  }
  if (failures != 0) {
    errf("%d file(s) failed\n", failures);
    return EXIT_FILE;
  }
  return EXIT_OK;
}

static uint32_t load32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static uint64_t load64(const uint8_t *p) {
  return (uint64_t)load32(p) | ((uint64_t)load32(p + 4) << 32);
}

static int block_type(uint32_t magic, const char **name) {
  switch (magic) {
  case 0x2d787662u: // bvx-
    *name = "bvx- (uncompressed)";
    return 1;
  case 0x31787662u: // bvx1
    *name = "bvx1 (lzfse v1)";
    return 1;
  case 0x32787662u: // bvx2
    *name = "bvx2 (lzfse v2)";
    return 1;
  case 0x6e787662u: // bvxn
    *name = "bvxn (lzvn)";
    return 1;
  case 0x24787662u: // bvx$
    *name = "bvx$ (end of stream)";
    return 1;
  default:
    *name = "unknown";
    return 0;
  }
}

// Walk the block structure. Returns 0 on success, -1 if it is not an LZFSE
// stream, -2 if it is truncated or inconsistent.
static int walk_stream(const uint8_t *buf, size_t size, int verbose,
                       FILE *out, int json) {
  size_t pos = 0;
  size_t blocks = 0, raw_total = 0, payload_total = 0;
  int saw_end = 0;
  while (pos < size) {
    uint32_t magic;
    const char *name;
    size_t header, payload = 0, raw = 0;
    if (size - pos < 4)
      return -2;
    magic = load32(buf + pos);
    if (!block_type(magic, &name))
      return pos == 0 ? -1 : -2;
    if (magic == 0x24787662u) {
      if (json)
        fprintf(out, "{\"block\":%zu,\"type\":\"end\"}\n", blocks);
      else if (verbose)
        fprintf(out, "  %6zu  %-22s\n", blocks, name);
      saw_end = 1;
      pos += 4;
      break;
    } else if (magic == 0x2d787662u) {
      if (size - pos < 8)
        return -2;
      raw = load32(buf + pos + 4);
      header = 8;
      payload = raw;
    } else if (magic == 0x6e787662u) {
      if (size - pos < 12)
        return -2;
      raw = load32(buf + pos + 4);
      payload = load32(buf + pos + 8);
      header = 12;
    } else if (magic == 0x31787662u) {
      if (size - pos < 12)
        return -2;
      raw = load32(buf + pos + 4);
      payload = load32(buf + pos + 8);
      header = 772; // sizeof(lzfse_compressed_block_header_v1)
    } else { // bvx2
      uint64_t f0, f1, f2;
      if (size - pos < 32)
        return -2;
      raw = load32(buf + pos + 4);
      f0 = load64(buf + pos + 8);
      f1 = load64(buf + pos + 16);
      f2 = load64(buf + pos + 24);
      header = (size_t)(f2 & 0xffffffffu);
      payload = (size_t)((f0 >> 20) & 0xfffffu) +
                (size_t)((f1 >> 40) & 0xfffffu);
      if (header < 32)
        return -2;
    }
    blocks++;
    raw_total += raw;
    payload_total += header + payload;
    if (header > size - pos || payload > size - pos - header)
      return -2;
    if (json)
      fprintf(out,
              "{\"block\":%zu,\"type\":\"%s\",\"raw\":%zu,\"payload\":%zu}\n",
              blocks, name, raw, payload);
    else if (verbose)
      fprintf(out, "  %6zu  %-22s raw %10zu  payload %10zu\n", blocks, name,
              raw, payload);
    pos += header + payload;
  }
  if (json)
    fprintf(out,
            "{\"summary\":true,\"blocks\":%zu,\"raw\":%zu,\"stored\":%zu,"
            "\"end\":%s}\n",
            blocks, raw_total, payload_total, saw_end ? "true" : "false");
  else if (verbose)
    fprintf(out,
            "  %zu block(s), %zu raw bytes, %zu stored bytes, end marker: %s\n",
            blocks, raw_total, payload_total, saw_end ? "yes" : "no");
  return 0;
}

static int command_list(int argc, char **argv, options *o) {
  int i, files = 0, failures = 0;
  int end = 0;
  options parsed;
  options_init(&parsed);
  for (i = 2; i < argc; i++) {
    const char *a = argv[i];
    if (!end && strcmp(a, "--") == 0) {
      end = 1;
      continue;
    }
    if (!end && a[0] == '-' && a[1] != 0) {
      int r = parse_option(argc, argv, &i, &parsed, 0);
      if (r == 2) {
        printf("Usage: lzfse list [--json] FILE...\n");
        return EXIT_OK;
      }
      if (r == 1)
        continue;
      errf("unknown option '%s'\n", a);
      return EXIT_USAGE;
    }
    files++;
  }
  if (files == 0) {
    errf("list: no input files\n");
    return EXIT_USAGE;
  }
  init_presentation(parsed.color_mode, parsed.progress_mode, parsed.quiet);

  end = 0;
  for (i = 2; i < argc; i++) {
    const char *a = argv[i];
    uint8_t *buf = 0;
    size_t size = 0;
    int rc;
    if (!end && strcmp(a, "--") == 0) {
      end = 1;
      continue;
    }
    if (!end && a[0] == '-' && a[1] != 0 && strcmp(a, "-") != 0) {
      options dummy = parsed;
      (void)parse_option(argc, argv, &i, &dummy, 0);
      continue;
    }
    rc = read_input(a, &buf, &size, 0, 0);
    if (rc != EXIT_OK) {
      failures++;
      continue;
    }
    if (!parsed.json && !parsed.quiet)
      printf("%s:\n", a);
    rc = walk_stream(buf, size, 1, stdout, parsed.json);
    if (rc == -1) {
      errf("%s: not an LZFSE stream\n", a);
      failures++;
    } else if (rc == -2) {
      errf("%s: truncated or inconsistent stream\n", a);
      failures++;
    }
    free(buf);
  }
  return failures ? EXIT_FILE : EXIT_OK;
}

static int command_info(int argc, char **argv, options *o) {
  int i, files = 0, failures = 0, end = 0;
  options parsed;
  options_init(&parsed);
  for (i = 2; i < argc; i++) {
    const char *a = argv[i];
    if (!end && strcmp(a, "--") == 0) {
      end = 1;
      continue;
    }
    if (!end && a[0] == '-' && a[1] != 0 && strcmp(a, "-") != 0) {
      int r = parse_option(argc, argv, &i, &parsed, 0);
      if (r == 2) {
        printf("Usage: lzfse info [--json] FILE...\n");
        return EXIT_OK;
      }
      if (r == 1)
        continue;
      errf("unknown option '%s'\n", a);
      return EXIT_USAGE;
    }
    files++;
  }
  if (files == 0) {
    errf("info: no input files\n");
    return EXIT_USAGE;
  }
  init_presentation(parsed.color_mode, parsed.progress_mode, parsed.quiet);

  end = 0;
  for (i = 2; i < argc; i++) {
    const char *a = argv[i];
    uint8_t *buf = 0;
    size_t size = 0;
    int rc;
    const char *name;
    uint32_t magic;
    if (!end && strcmp(a, "--") == 0) {
      end = 1;
      continue;
    }
    if (!end && a[0] == '-' && a[1] != 0 && strcmp(a, "-") != 0) {
      options dummy = parsed;
      (void)parse_option(argc, argv, &i, &dummy, 0);
      continue;
    }
    rc = read_input(a, &buf, &size, 0, 0);
    if (rc != EXIT_OK) {
      failures++;
      continue;
    }
    if (size < 4) {
      if (parsed.json)
        printf("{\"file\":\"%s\",\"ours\":false}\n", a);
      else
        printf("%s: not ours (file too small)\n", a);
      free(buf);
      continue; // foreign files are not an error
    }
    magic = load32(buf);
    if (!block_type(magic, &name)) {
      if (parsed.json)
        printf("{\"file\":\"%s\",\"ours\":false}\n", a);
      else
        printf("%s: not ours (no LZFSE magic)\n", a);
      free(buf);
      continue;
    }
    if (parsed.json) {
      printf("{\"file\":\"%s\",\"ours\":true,\"size\":%zu,\"first\":\"%s\"}\n",
             a, size, name);
    } else {
      printf("%s: LZFSE stream, " LZFSE_SIZE_FMT " bytes, first block %s\n", a,
             size, name);
      (void)walk_stream(buf, size, 1, stdout, 0);
    }
    free(buf);
  }
  return failures ? EXIT_FILE : EXIT_OK;
}

static int command_bench(int argc, char **argv, options *o) {
  int i, files = 0, failures = 0, end = 0;
  options parsed;
  options_init(&parsed);
  for (i = 2; i < argc; i++) {
    const char *a = argv[i];
    if (!end && strcmp(a, "--") == 0) {
      end = 1;
      continue;
    }
    if (!end && a[0] == '-' && a[1] != 0 && strcmp(a, "-") != 0) {
      int r = parse_option(argc, argv, &i, &parsed, 0);
      if (r == 2) {
        printf("Usage: lzfse bench FILE...\n");
        return EXIT_OK;
      }
      if (r == 1)
        continue;
      errf("unknown option '%s'\n", a);
      return EXIT_USAGE;
    }
    files++;
  }
  if (files == 0) {
    errf("bench: no input files\n");
    return EXIT_USAGE;
  }
  init_presentation(parsed.color_mode, parsed.progress_mode, parsed.quiet);

  end = 0;
  for (i = 2; i < argc; i++) {
    const char *a = argv[i];
    uint8_t *in = 0, *cmp = 0, *out = 0;
    size_t in_size = 0, cmp_size = 0, out_size = 0;
    double t0, t1, t2;
    int rc;
    if (!end && strcmp(a, "--") == 0) {
      end = 1;
      continue;
    }
    if (!end && a[0] == '-' && a[1] != 0 && strcmp(a, "-") != 0) {
      options dummy = parsed;
      (void)parse_option(argc, argv, &i, &dummy, 0);
      continue;
    }
    rc = read_input(a, &in, &in_size, 0, 0);
    if (rc != EXIT_OK) {
      failures++;
      continue;
    }
    t0 = get_time();
    rc = encode_buffer(in, in_size, &cmp, &cmp_size);
    t1 = get_time();
    if (rc != EXIT_OK) {
      free(in);
      failures++;
      continue;
    }
    rc = decode_buffer(cmp, cmp_size, &out, &out_size, 0);
    t2 = get_time();
    if (rc != EXIT_OK || out_size != in_size ||
        (in_size != 0 && memcmp(out, in, in_size) != 0)) {
      errf("%s: round trip mismatch\n", a);
      free(in);
      free(cmp);
      free(out);
      failures++;
      continue;
    }
    printf("%s: " LZFSE_SIZE_FMT " -> " LZFSE_SIZE_FMT " bytes (%.2f%%), "
           "encode %.1f MB/s, decode %.1f MB/s\n",
           a, in_size, cmp_size,
           in_size ? 100.0 * (double)cmp_size / (double)in_size : 0.0,
           t1 > t0 ? (double)in_size / 1048576.0 / (t1 - t0) : 0.0,
           t2 > t1 ? (double)in_size / 1048576.0 / (t2 - t1) : 0.0);
    free(in);
    free(cmp);
    free(out);
  }
  return failures ? EXIT_FILE : EXIT_OK;
}

static int command_selftest(void) {
  static const char *samples[] = {"", "A", "hello hello hello hello\n"};
  int ok = 1;
  for (size_t s = 0; s < sizeof(samples) / sizeof(samples[0]); s++) {
    const uint8_t *in = (const uint8_t *)samples[s];
    size_t in_size = strlen(samples[s]);
    uint8_t *cmp = 0, *out = 0;
    size_t cmp_size = 0, out_size = 0;
    int rc = encode_buffer(in, in_size, &cmp, &cmp_size);
    if (rc != EXIT_OK) {
      ok = 0;
      continue;
    }
    rc = decode_buffer(cmp, cmp_size, &out, &out_size, 0);
    if (rc != EXIT_OK || out_size != in_size ||
        (in_size != 0 && memcmp(out, in, in_size) != 0)) {
      errf("selftest: sample %zu failed\n", s);
      ok = 0;
    }
    free(cmp);
    free(out);
  }
  {
    size_t n = 1u << 20;
    uint8_t *in = (uint8_t *)malloc(n);
    uint8_t *cmp = 0, *out = 0;
    size_t cmp_size = 0, out_size = 0;
    if (in == 0) {
      errf("selftest: out of memory\n");
      return EXIT_BUG;
    }
    for (size_t k = 0; k < n; k++)
      in[k] = (uint8_t)((k * 7u + (k >> 8)) & 0xff);
    if (encode_buffer(in, n, &cmp, &cmp_size) != EXIT_OK ||
        decode_buffer(cmp, cmp_size, &out, &out_size, 0) != EXIT_OK ||
        out_size != n || memcmp(out, in, n) != 0) {
      errf("selftest: 1 MiB round trip failed\n");
      ok = 0;
    }
    free(in);
    free(cmp);
    free(out);
  }
  if (ok)
    printf("selftest: ok\n");
  return ok ? EXIT_OK : EXIT_BUG;
}

//--------------------
// Help and version

static void print_version(void) {
  const char *cc =
#if defined(__clang__)
      "clang";
#elif defined(_MSC_VER)
      "MSVC";
#elif defined(__GNUC__)
      "gcc";
#else
      "unknown compiler";
#endif
  const char *os =
#if defined(_WIN32)
      "Windows";
#elif defined(__APPLE__)
      "macOS";
#elif defined(__linux__)
      "Linux";
#else
      "unknown OS";
#endif
  printf("lzfse-ex %s (%s, %s)\n", LZFSE_VERSION_STRING, cc, os);
}

static void print_help(void) {
  printf(
      "lzfse-ex %s - LZFSE compression (Apple's format)\n"
      "\n"
      "Usage: lzfse <command> [options] [FILE...]\n"
      "       lzfse -encode|-decode [-i FILE] [-o FILE] [-v]\n"
      "\n"
      "Commands:\n"
      "  a FILE...      compress (FILE -> FILE" LZFSE_SUFFIX ")\n"
      "  x FILE...      decompress (FILE" LZFSE_SUFFIX " -> FILE)\n"
      "  t FILE...      test: decode in memory, write nothing\n"
      "  list FILE...   one line per block\n"
      "  info FILE...   describe a file, ours or not\n"
      "  bench FILE...  measure compression and decompression\n"
      "  selftest       internal round trips\n"
      "  --version, -V  build and platform\n"
      "  --help, -h     this help\n"
      "\n"
      "Options:\n"
      "  -o FILE            exact output path\n"
      "  --output-dir=DIR   write outputs into DIR\n"
      "  -f, --force        overwrite an existing output\n"
      "  -q, -qq            hide warnings, then errors too\n"
      "  -n, --dry-run      do not write\n"
      "  --stdout           write to stdout\n"
      "  -                  read from stdin\n"
      "  --no-verify        do not verify 'a' output\n"
      "  --no-sync          skip fsync of the output\n"
      "  --max-output=SIZE  limit the decoded size\n"
      "  --json             machine-readable list/info\n"
      "  --color=WHEN       auto|always|never\n"
      "  --progress=WHEN    auto|always|never\n"
      "  -v                 verbose statistics\n"
      "  --help             usage; COMMAND --help for one command\n",
      LZFSE_VERSION_STRING);
}

// Legacy -encode/-decode mode: same behavior as previous versions, including
// overwriting the output. stdin/stdout by default.
static int run_legacy(int argc, char **argv) {
  const char *in_file = 0, *out_file = 0;
  options o;
  int op = -1;
  int i;
  options_init(&o);
  o.force = 1; // upstream behavior: replace the output

  for (i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (strcmp(a, "-encode") == 0) {
      op = 0;
      continue;
    }
    if (strcmp(a, "-decode") == 0) {
      op = 1;
      continue;
    }
    if (strcmp(a, "-i") == 0 && i + 1 < argc) {
      in_file = argv[++i];
      continue;
    }
    if (strcmp(a, "-o") == 0 && i + 1 < argc) {
      out_file = argv[++i];
      o.out = out_file;
      continue;
    }
    if (strcmp(a, "-h") == 0) {
      print_help();
      return EXIT_OK;
    }
    {
      int r = parse_option(argc, argv, &i, &o, 1);
      if (r == 1)
        continue;
    }
    errf("invalid flag '%s'\n", a);
    return EXIT_USAGE;
  }
  if (op < 0) {
    errf("-encode or -decode required\n");
    return EXIT_USAGE;
  }
  init_presentation(o.color_mode, o.progress_mode, o.quiet);
  if (out_file != 0) {
    o.to_stdout = 0;
  } else {
    o.to_stdout = 1;
  }
  if (op == 0)
    return compress_one(in_file ? in_file : "-", out_file, &o);
  return decompress_one(in_file ? in_file : "-", out_file, &o, 0);
}

//--------------------
// Entry point

static int is_command(const char *s) {
  return strcmp(s, "a") == 0 || strcmp(s, "x") == 0 ||
         strcmp(s, "t") == 0 || strcmp(s, "list") == 0 ||
         strcmp(s, "info") == 0 || strcmp(s, "bench") == 0 ||
         strcmp(s, "selftest") == 0;
}

int main(int argc, char **argv) {
  options o;
  options_init(&o);
  install_signal_handlers();

  if (argc < 2) {
    print_help();
    return EXIT_USAGE;
  }
  if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0 ||
      strcmp(argv[1], "help") == 0) {
    print_help();
    return EXIT_OK;
  }
  if (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-V") == 0) {
    print_version();
    return EXIT_OK;
  }
  if (is_command(argv[1])) {
    const char *cmd = argv[1];
    if (strcmp(cmd, "a") == 0 || strcmp(cmd, "x") == 0 ||
        strcmp(cmd, "t") == 0)
      return command_files(cmd, argc, argv, &o);
    if (strcmp(cmd, "list") == 0)
      return command_list(argc, argv, &o);
    if (strcmp(cmd, "info") == 0)
      return command_info(argc, argv, &o);
    if (strcmp(cmd, "bench") == 0)
      return command_bench(argc, argv, &o);
    if (strcmp(cmd, "selftest") == 0) {
      init_presentation(o.color_mode, o.progress_mode, o.quiet);
      return command_selftest();
    }
  }
  // Legacy mode accepts its flags in any order (-v -encode ...).
  for (int k = 1; k < argc; k++) {
    if (strcmp(argv[k], "-encode") == 0 || strcmp(argv[k], "-decode") == 0)
      return run_legacy(argc, argv);
  }
  errf("unknown command '%s' (try --help)\n", argv[1]);
  return EXIT_USAGE;
}
