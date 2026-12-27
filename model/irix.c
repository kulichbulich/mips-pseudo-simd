/* irix.c -- a part of r10k.c: enough of the IRIX kernel to run a whole program (r10k -x).

   The program is real, and so are rld and the libraries it loads: they come from the sysroot
   of the cross toolchain (the directory ROOT, option -r).  Only what a system call does is
   written here: files, memory and the time.  There are no other processes, no threads, no
   signals and no network; a call that is missing is named once and fails with ENOSYS.

   Files: a name that begins with / is looked for in ROOT first, then on the PC.  A program may
   read and write files of the PC like any other program; it cannot delete or rename any.

   A long program cannot be followed cycle by cycle.  Like an opinion poll, only samples are:
   of every PERIOD instructions, SAMPLE go through the pipeline.  All the others are executed,
   too, and they do to the caches, the TLB and the table of predictions what they always do:
   a sample therefore begins with the caches the program would really have there.  The method
   is that of SMARTS (Wunderlich et al., ISCA 2003).  */
#include <errno.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

static const char *root = ""; static int show_calls;       /* -r, -y */
static struct { u32 lo, hi; } used_memory[256]; static int areas;       /* what is taken, for new mappings */
static u32 break_; static int exited, exit_code; static double executed;       /* instructions so far */
static struct { const char *name; u32 bias; u8 *image; } objects[64]; static int loaded;        /* for the names of the functions */
static struct { u32 *cycles; } profile;                   /* of every instruction of the address space, only of the samples */

static int is_free(u32 lo, u32 hi) { int i; for (i = 0; i < areas; i++) if (lo < used_memory[i].hi && used_memory[i].lo < hi) return 0; return hi > lo && hi < 0x7F000000; }
static void take_memory(u32 lo, u32 hi)
{
  int i;
  for (i = 0; i < areas; i++) if (lo <= used_memory[i].hi && used_memory[i].lo <= hi) { if (lo < used_memory[i].lo) used_memory[i].lo = lo; if (hi > used_memory[i].hi) used_memory[i].hi = hi; return; }
  if (areas == 256) { fprintf(stderr, "r10k: too many mappings\n"); exit(5); }
  used_memory[areas].lo = lo; used_memory[areas++].hi = hi;
}
static u32 find_memory(u32 size)
{
  u32 a = 0x04000000; int i, again = 1;
  while (again) for (again = 0, i = 0; i < areas; i++) if (a < used_memory[i].hi && used_memory[i].lo < a + size) { a = (used_memory[i].hi + 0xFFFF) & ~0xFFFFu; again = 1; }
  return a;
}

/* The path of a file on the PC.  */
static const char *path_of(u32 name, int reading)
{
  static char p[4096]; const char *const n = (const char *) AT(name);
  if (*n == '/' && reading) { snprintf(p, sizeof p, "%s%s", root, n); if (!access(p, F_OK)) return p; }
  return n;
}

static u8 *read_file(const char *path, long *size)
{
  FILE *f = fopen(path, "rb"); u8 *p; long n;
  if (!f) return NULL;
  fseek(f, 0, SEEK_END); n = ftell(f); rewind(f); p = malloc((size_t) n + 1);
  if (fread(p, 1, (size_t) n, f) != (size_t) n) n = 0;
  fclose(f); if (size) *size = n;
  return p;
}

/* Puts the parts of an ELF file into the memory, at their own addresses if those are free.  -> what was added to them */
static u32 map_elf(const u8 *image, const char *name, const u8 *ph, int n)
{
  u32 lo = 0xFFFFFFFF, hi = 0, bias = 0; int i;
  for (i = 0; i < n; i++) if (word(ph + 32 * i) == 1) { const u32 a = word(ph + 32 * i + 8), e = a + word(ph + 32 * i + 20); if (a < lo) lo = a; if (e > hi) hi = e; }
  lo &= ~0xFFFu; hi = (hi + 0xFFF) & ~0xFFFu;
  if (!is_free(lo, hi)) bias = find_memory(hi - lo) - lo;
  for (i = 0; i < n; i++) if (word(ph + 32 * i) == 1) {
    const u32 a = word(ph + 32 * i + 8) + bias, e = a + word(ph + 32 * i + 20);
    memcpy(AT(a), image + word(ph + 32 * i + 4), word(ph + 32 * i + 16)); take_memory(a & ~0xFFFu, (e + 0xFFF) & ~0xFFFu);
  }
  if (loaded < 64) { objects[loaded].name = strdup(name); objects[loaded].bias = bias; objects[loaded++].image = (u8 *) image; }
  return bias;
}

/* The name of the function at address a.  -> also where it begins */
static const char *function_at(u32 a, u32 *start, const char **file)
{
  int k; const char *best = "?"; u32 at = 0;
  *file = "?";
  for (k = 0; k < loaded; k++) {
    const u8 *const o = objects[k].image; const u32 sh = word(o + 32), n = half(o + 48); u32 i, j; int inside = 0;
    for (i = 0; i < half(o + 44); i++) { const u8 *p = o + word(o + 28) + 32 * i; if (word(p) == 1 && a - objects[k].bias - word(p + 8) < word(p + 20)) inside = 1; }
    if (!inside) continue;
    *file = objects[k].name;
    for (i = 0; i < n; i++) {
      const u8 *s = o + sh + 40 * i;
      if (word(s + 4) != 2 && word(s + 4) != 11) continue;
      for (j = 0; j < word(s + 20) / 16; j++) {
        const u8 *y = o + word(s + 16) + 16 * j; const u32 v = word(y + 4) + objects[k].bias;
        if ((y[12] & 15) == 2 && half(y + 14) != 0 && v <= a && v > at) { at = v; best = (const char *) o + word(o + sh + 40 * word(s + 24) + 16) + word(y); }
      }
    }
  }
  *start = at;
  return best;
}

/* ---- system calls -------------------------------------------------------- */

static void fill_stat(u32 to, const struct stat *s)       /* struct stat of N32, _STAT_VER 2 */
{
  memset(AT(to), 0, 152);
  put(to, 4, s->st_dev); put(to + 16, 8, s->st_ino); put(to + 24, 4, s->st_mode); put(to + 28, 4, s->st_nlink); put(to + 32, 4, s->st_uid); put(to + 36, 4, s->st_gid);
  put(to + 40, 4, s->st_rdev); put(to + 56, 8, (u64) s->st_size); put(to + 68, 4, (u64) s->st_atime); put(to + 76, 4, (u64) s->st_mtime); put(to + 84, 4, (u64) s->st_ctime);
  put(to + 92, 4, (u64) s->st_blksize); put(to + 96, 8, (u64) s->st_blocks);
}

/* The time a program sees passes with its instructions, one in a cycle of 195 MHz: every run is the same.  */
static double seconds(void) { return executed / 195e6; }

static void system_call(void)
{
  if (R[2] == 1000) { int i; R[2] = R[4]; for (i = 4; i < 11; i++) R[i] = R[i + 1]; }     /* syscall(number, ...) */
  { const int nr = (int) R[2] - 1000; const u32 a = (u32) R[4], b = (u32) R[5], c = (u32) R[6]; s64 r = 0, second = 0; int error = 0; struct stat st;
#define HOST(call) { errno = 0; r = (s64) (call); if (r < 0) error = errno ? errno : 5; }
  switch (nr) {
  case 1: exited = 1; exit_code = (int) a; fflush(stdout); return;
  case 3: HOST(read((int) a, AT(b), c)) break;
  case 4: HOST(write((int) a, AT(b), c)) break;
  case 5: {
    const int w = (int) b & 3; int f = w == 1 ? O_WRONLY : w == 2 ? O_RDWR : O_RDONLY; const char *p = path_of(a, w == 0);
    if (b & 0x100) f |= O_CREAT;
    if (b & 0x200) f |= O_TRUNC;
    if (b & 0x400) f |= O_EXCL;
    if (b & 8) f |= O_APPEND;
    HOST(open(p, f, (mode_t) c & 0777)) break; }
  case 6: if (a > 2) HOST(close((int) a)) break;
  case 8: HOST(open(path_of(a, 0), O_WRONLY | O_CREAT | O_TRUNC, (mode_t) b & 0777)) break;
  case 9: case 10: case 79: case 114: case 115: error = 1; break;         /* link, unlink, rmdir, rename, symlink: not allowed here */
  case 13: r = 1000000000 + (s64) seconds(); break;                       /* time */
  case 15: case 16: case 30: case 152: case 153: break;                   /* chmod, chown, utime and the like: nothing happens */
  case 17: take_memory(break_ & ~0xFFFu, (a + 0xFFF) & ~0xFFFu); break_ = a; break;
  case 19: HOST(lseek((int) a, (off_t) (int) b, (int) c)) break;
  case 78: HOST(lseek((int) a, (off_t) R[5], (int) c)) break;             /* lseek64 */
  case 20: r = 1000; second = 1; break;                                   /* getpid, getppid */
  case 24: case 47: r = second = 1001; break;
  case 27: case 34: case 36: case 60: case 82: case 218: break;           /* alarm, nice, sync, umask, sginap, sched_yield */
  case 33: HOST(access(path_of(a, 1), (int) b & 7)) break;
  case 41: HOST(dup((int) a)) break;
  case 43: { const u32 t = (u32) (seconds() * 100); if (a) { put(a, 4, t); put(a + 4, 4, 0); put(a + 8, 4, 0); put(a + 12, 4, 0); } r = t; break; }       /* times */
  case 54: error = 25; break;                                             /* ioctl: ENOTTY */
  case 56: r = a == 14 ? 4096 : a == 1 || a == 2 ? 1 : 0; break;          /* sysmp: the size of a page, the number of processors */
  case 62: r = b == 3 ? 2 : 0; if (b == 0) HOST(dup((int) a)) break;      /* fcntl */
  case 75: case 148: put(b, 8, a == 8 ? 1024 : 0x20000000); put(b + 8, 8, a == 8 ? 1024 : 0x20000000); break;       /* getrlimit; 8: threads */
  case 63: r = 0x20000; break;                                            /* ulimit */
  case 76: case 149: break;
  case 128: { const double t = seconds(); put(a, 4, 1000000000u + (u32) t); put(a + 4, 4, (u32) ((t - floor(t)) * 1e6)); break; }        /* gettimeofday */
  case 130: r = a == 1 ? 1 : 0; break;                                    /* prctl */
  case 134: case 185: {                                                   /* mmap */
    const u32 size = (b + 0xFFF) & ~0xFFFu; const int flags = (int) R[7]; u32 at = flags & 16 ? a : a && is_free(a, a + size) ? a : find_memory(size); u32 done = 0;
    take_memory(at, at + size); memset(AT(at), 0, size);
    while (done < b) { const ssize_t n = pread((int) R[8], AT(at + done), b - done, (off_t) R[9] + done); if (n <= 0) break; done += (u32) n; }
    if (flags & 1 && c & 2) fprintf(stderr, "r10k: a shared mapping that is written: the file will not change\n");
    r = (s64) (int) at; break; }
  case 135: madvise(AT(a), b, MADV_DONTNEED); { int i; for (i = 0; i < areas; i++) if (used_memory[i].lo == a && used_memory[i].hi == ((a + b + 0xFFF) & ~0xFFFu)) used_memory[i] = used_memory[--areas]; } break;
  case 136: case 137: case 138: case 139: case 150: case 151: break;      /* mprotect, msync, madvise, pagelock, cacheflush, cachectl */
  case 140: r = 4096; break;
  case 146: case 189: break;                                              /* fsync */
  case 156: { const char *v = a == 1 ? "IRIX" : a == 3 ? "6.5" : a == 109 ? "R10000 2.7" : ""; strncpy((char *) AT(b), v, c); r = (s64) strlen(v) + 1; break; }         /* sysinfo */
  case 157: {                                                             /* uname: five fields of 257 */
    static const char *const u[5] = { "IRIX", "model", "6.5", "10070055", "IP32" }; int i; for (i = 0; i < 5; i++) strcpy((char *) AT(a + 257 * (u32) i), u[i]); r = 1; break; }
  case 158: case 159: HOST(stat(path_of(b, 1), &st)) if (!error) fill_stat(c, &st); break;
  case 160: HOST(fstat((int) b, &st)) if (!error) fill_stat(c, &st); break;
  case 162: case 164: if (c) memset(AT(c), 0, nr == 162 ? 32 : 16); break;                /* sigaction, sigprocmask: there are no signals */
  case 172: case 231: break;
  case 182: { u32 i; for (i = 0; i < c; i++) { const s64 n = write((int) a, AT(get(b + 8 * i, 4)), (size_t) get(b + 8 * i + 4, 4)); if (n < 0) { error = errno; break; } r += n; } break; }
  case 187: HOST(pread((int) a, AT(b), c, (off_t) R[7])) break;
  case 188: HOST(pwrite((int) a, AT(b), c, (off_t) R[7])) break;
  case 40:                                                                /* syssgi */
    if (a == 68) {                                                        /* SGI_ELFMAP: this is how rld maps a library */
      char link[64], name[4096]; ssize_t n; long size; u8 *image; u32 bias;
      snprintf(link, sizeof link, "/proc/self/fd/%d", (int) b); n = readlink(link, name, sizeof name - 1); if (n < 0) { error = 9; break; }
      name[n] = 0; image = read_file(name, &size); if (!image) { error = 9; break; }
      bias = map_elf(image, strrchr(name, '/') ? strrchr(name, '/') + 1 : name, AT(c), (int) R[7]);
      { int i; u32 lo = 0xFFFFFFFF; for (i = 0; i < (int) R[7]; i++) if (word(AT(c) + 32 * i) == 1 && word(AT(c) + 32 * i + 8) < lo) lo = word(AT(c) + 32 * i + 8); r = (s64) (int) ((lo & ~0xFFFu) + bias); }
      break;
    }
    if (a == 22) {                                                        /* SGI_SYSCONF: numbers as in sysconf(3) */
      r = b == 1 ? 20480 : b == 2 ? 100 : b == 3 ? 100 : b == 5 ? 200 : b == 11 ? 4096 : b == 14 || b == 15 ? 1 : 0; break; }
    if (a == 85) { memset(AT(c), 0, 24); break; }                         /* SGI_PROC_ATTR_GET: a process without special rights */
    if (a == 108 || a == 129) break;                                      /* SGI_TOSSTSAVE; may bcopy use the floating-point registers: no */
    error = 22; break;
  default: {
    static u8 told[300];
    if (nr >= 0 && nr < 300 && !told[nr]) { told[nr] = 1; fprintf(stderr, "r10k: system call %d is missing (at %08x)\n", nr + 1000, pc); }
    error = 89; }                                                         /* ENOSYS */
  }
  if (show_calls) fprintf(stderr, "[%d %x %x %x %x -> %llx error %d, at %08x]\n", nr + 1000, a, b, c, (u32) R[7], (unsigned long long) r, error, pc);
  R[7] = error != 0; R[2] = error ? (u64) error : (u64) r; if (!error && second) R[3] = (u64) second;      /* sbrk relies on it that $3 stays otherwise */
  }
}

/* ---- the program --------------------------------------------------------- */

static void start_program(int argc, char **argv)
{
  long size; u8 *const image = read_file(argv[0], &size), *ph; char path[4096]; const char *interpreter = NULL; u32 entry, base = 0, phdr = 0, sp = 0x7FFF8000, where[256]; int i, n, count = 0;
  static const char *const names[] = { "LD_LIBRARYN32_PATH", "LD_LIBRARY_PATH", "HOME" };
  static char environment[4][4096] = { "PATH=/usr/bin:/bin", "", "", "" };
  if (!image || size < 52 || memcmp(image, "\177ELF\1\2", 6)) { fprintf(stderr, "%s: not a big-endian 32-bit ELF file\n", argv[0]); exit(1); }
  if (!(word(image + 36) & 0x20)) { fprintf(stderr, "%s: not an N32 program\n", argv[0]); exit(1); }
  profile.cycles = mmap(NULL, 1UL << 31, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (profile.cycles == MAP_FAILED) { perror("mmap"); exit(1); }
  take_memory(0x7F000000, 0x7FFF8000); take_memory(0x200000, 0x201000);   /* the stack; the PRDA, a page that belongs to the process */
  put(0x200E00, 4, 1000); put(0x200E40, 4, 1000);
  ph = image + word(image + 28); n = half(image + 44); map_elf(image, strrchr(argv[0], '/') ? strrchr(argv[0], '/') + 1 : argv[0], ph, n);
  for (i = 0; i < n; i++) {
    const u32 type = word(ph + 32 * i), a = word(ph + 32 * i + 8), e = a + word(ph + 32 * i + 20);
    if (type == 3) interpreter = (const char *) image + word(ph + 32 * i + 4);
    if (type == 6) phdr = a;
    if (type == 1 && e > break_) break_ = e;
  }
  entry = word(image + 24);
  if (interpreter) {
    u8 *rld; snprintf(path, sizeof path, "%s%s", root, interpreter); rld = read_file(path, &size);
    if (!rld) { fprintf(stderr, "r10k: %s is missing; -r tells the directory of the IRIX libraries\n", path); exit(1); }
    base = map_elf(rld, strrchr(interpreter, '/') + 1, rld + word(rld + 28), half(rld + 44)); entry = word(rld + 24) + base;
    for (i = 0; i < (int) half(rld + 44); i++) { const u8 *p = rld + word(rld + 28) + 32 * i; if (word(p) == 1) { base += word(p + 8) & ~0xFFFu; break; } }
  }
#define PUSH(s) { const size_t l = strlen(s) + 1; sp -= (u32) l; memcpy(AT(sp), s, l); where[count++] = sp; }
  for (i = 0; i < argc && count < 240; i++) PUSH(argv[i])
  where[count++] = 0; PUSH(environment[0])
  for (i = 0; i < 3; i++) if (getenv(names[i])) { snprintf(environment[1 + i], 4096, "%s=%s", names[i], getenv(names[i])); PUSH(environment[1 + i]) }
  where[count++] = 0;
  { const u32 aux[] = { 3, phdr ? phdr : word(ph + 8) + word(image + 28), 4, 32, 5, (u32) n, 6, 4096, 7, base, 8, 0, 9, word(image + 24), 11, 1001, 12, 1001, 13, 1001, 14, 1001, 0, 0 };
    const u32 words = (u32) (1 + count) + sizeof aux / 4; u32 p;
    sp = (sp - 4 * words) & ~15u; p = sp; put(p, 4, (u64) argc); p += 4;
    for (i = 0; i < count; i++, p += 4) put(p, 4, where[i]);
    for (i = 0; i < (int) (sizeof aux / 4); i++, p += 4) put(p, 4, aux[i]); }
  memset(R, 0, sizeof R); R[29] = sp; R[25] = entry; pc = entry; npc = pc + 4;
}

/* An instruction that is not followed through the pipeline still leaves its traces.  */
static void leave_traces(insn *x)
{
  static u32 last_line = 0xFFFFFFFF; const u32 group = LINE(x->pc);
  if (group != last_line) {
    line *l = lookup(&IC[0][group & 255], &IC[1][group & 255], group); last_line = group;
    if (!l) { l = older(&IC[0][group & 255], &IC[1][group & 255]); l->tag = group; l->valid = 1; c_code++; }
    l->used = ++use;
    if (!in_itlb(x->pc)) { fill_itlb(x->pc); if (!in_tlb(x->pc)) fill_tlb(x->pc); }
  }
  if (x->kind == LOAD || x->kind == STORE || (x->kind == PREFETCH && in_tlb(x->addr))) {
    s64 t;
    if (!in_tlb(x->addr)) fill_tlb(x->addr);
    now += 2; t = cache_access(x->addr + (u32) x->first, x->kind == STORE || (x->kind == PREFETCH && x->hint & 1), now, 2);
    if (t > now + 2) now = t + 8;
  } else if (x->kind == BRANCH && x->conditional && !x->likely) { x->bits = BHT(x->pc); write_bht(x); }
}

/* Runs the program and tells what it cost.  `sample` of every `period` instructions are timed; the 1000 before them only fill the pipeline.  */
static int whole_program(int argc, char **argv, double sample, double period, int top)
{
  double cycles = 0, timed = 0, wrong = 0, kernel = 0, sum = 0, squares = 0, samples = 0, next = 0, counted = 0; insn x; FILE *const o = stderr;
  start_program(argc, argv);
  while (!exited) {
    if (sample > 0 && executed >= next) {                 /* a sample */
      double left = 1000, c = 0, g = 0; int part;
      for (part = 0; part < 2 && !exited; part++, left = sample)
        while (left > 0 && !exited) {
          if (get(pc, 4) == 12) { execute(&x); executed++; counted++; left--; continue; }
          memset(&T, 0, sizeof T); profiling = part; window = left; timing(); profiling = 0;
          executed += left - window; counted += T.graduated;
          if (part) { c += T.cycles; g += left - window; wrong += T.wrong; kernel += T.kernel; }
          left = window;
        }
      if (g > 0) { cycles += c; timed += g; samples++; sum += c / g; squares += c / g * (c / g); }
      /* Not at equal distances: a loop of the program must not always be met at the same place.  */
      next += period * (.5 + (random_number() & 1023) / 1024.);
      if (next < executed) next = executed;
      continue;
    }
    execute(&x); executed++; counted += 1 + (x.kind == MULT); if (x.w != 12) leave_traces(&x);
  }
  if (timed < 1) { fprintf(o, "\nr10k: the program ended before the first sample\n"); return exit_code; }
  /* The uncertainty is that of a poll; what was followed is known, so with every instruction followed nothing is left of it.  */
  { const double cpi = cycles / timed, all = cpi * executed, spread = samples > 1 ? 2 * sqrt((squares / samples - sum / samples * (sum / samples)) / samples * (1 - timed / executed)) / (sum / samples) : 0;
    fprintf(o, "\n%.1f million instructions, about %.1f million cycles (+- %.1f %%): %.2f instructions a cycle\n", executed / 1e6, all / 1e6, 100 * spread, 1 / cpi);
    fprintf(o, "the counter of the processor would show %.1f million instructions: it counts a multiplication or a division twice\n", counted / 1e6);
    fprintf(o, "a thousand instructions: %.1f misses of the L1, %.2f of the L2, %.2f of the instruction cache, %.2f of the TLB, %.1f branches predicted wrongly\n",
            1000 * c_l1 / executed, 1000 * c_l2 / executed, 1000 * c_code / executed, 1000 * c_tlb / executed, 1000 * wrong / timed);
    fprintf(o, "at 195 MHz %.3f s, and %.3f s in the system for the misses of the TLB; time of other system calls is not known\n", all / 195e6, kernel / timed * executed / 195e6);
    fprintf(o, "followed: %.1f %% of the instructions, in %.0f samples\n", 100 * timed / executed, samples); }
  /* Where the cycles went: every instruction gets those since the one before it graduated.  */
  { static struct place { const char *name, *file; u32 start; double cycles; } f[4096]; int n = 0, i, k; u32 a, end = 0; const char *name = "?", *file = "?"; u32 start = 0; double total = 0;
    for (i = 0; i < areas; i++) for (end = 0, a = used_memory[i].lo; a < used_memory[i].hi && a < 0x7F000000; a += 4) {
      const u32 v = profile.cycles[a >> 2]; if (!v) continue;
      if (a >= end) { name = function_at(a, &start, &file); end = (a & ~63u) + 64; }
      for (k = n - 1; k >= 0 && !(f[k].start == start && f[k].file == file); k--) { }
      if (k < 0) { if (n == 4096) continue; k = n++; f[k].name = name; f[k].file = file; f[k].start = start; f[k].cycles = 0; }
      f[k].cycles += v; total += v;
    }
    fprintf(o, "\n  cycles  function\n");
    for (i = 0; i < top && i < n; i++) {
      for (k = i, a = (u32) i; k < n; k++) if (f[k].cycles > f[a].cycles) a = (u32) k;
      { const struct place t = f[a]; f[a] = f[i]; f[i] = t; }
      if (f[i].cycles < .001 * total) break;
      fprintf(o, "  %5.1f %%  %s (%s, %08x)\n", 100 * f[i].cycles / total, f[i].name, f[i].file, f[i].start);
    } }
  return exit_code;
}
