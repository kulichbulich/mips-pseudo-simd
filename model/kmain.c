/* kmain.c -- runs the loops on an SGI and writes down how long they took.

     ./kern MHZ [-r12k] [-mips3] [-l2] [part of a name | -lib]    run.sh calls it like this
         -lib      only the library
         -mips3    without the loops an R4x00 cannot run
         -l2       only the loops that miss the L1 cache: where the system puts the pages matters for them

   On an R10000 (R12000, R14000) the processor's own counters give the cycles
   and 31 other events, through libperfex.  Other processors have no such
   counters: the system's note of how long the process ran gives the time, and
   MHZ turns it into cycles.

   One line per loop, for one call of it; the line "# columns:" names the values:
     name | units  e0 e1 ... e31  clock  busy        with counters; e0 is event 0 of `man perfex`
     name | units  cycles  clock  busy               without
   `clock` is the time in cycles.  It is more than the cycles where the system had to
   work: the counters stop there, as in every TLB miss.
   `busy` tells how much of the time went to something else (interrupts, other processes), in
   percent.  The counters do not see that time, but they see what it does to the caches.

   What the measuring itself costs is taken off: starting and reading the
   counters, and the call.  It is measured with a routine that does nothing.  */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/time.h>
#include <sys/procfs.h>
#include "kern.h"

static int (*start_counters)(int e0, int e1);             /* libperfex, if the machine has it */
static int (*read_counters)(int e0, long long *c0, int e1, long long *c1);
static double now(void) { struct timeval t; gettimeofday(&t, NULL); return t.tv_sec * 1e6 + t.tv_usec; }         /* us */

#ifdef __GNUC__
unsigned char bufa[BIG + 4096] __attribute__((aligned(4096))), bufb[BIG + 4096] __attribute__((aligned(4096)));
#else                                                     /* MIPSpro */
unsigned char bufa[BIG + 4096], bufb[BIG + 4096];
#pragma align_symbol (bufa, 4096)
#pragma align_symbol (bufb, 4096)
#endif

static unsigned int next(unsigned int s) { return s * 1103515245u + 12345u; }
void setup_none(int arg) { int i; for (i = 0; i < 65536; i++) { bufa[i] = (unsigned char) (i & 7); bufb[i] = (unsigned char) (i & 3); } (void) arg; }
void setup_random(int arg)
{ int i; unsigned int s = 1; for (i = 0; i < 65536; i++) { s = next(s); bufa[i] = (unsigned char) (s >> 16); s = next(s); bufb[i] = (unsigned char) (s >> 16); } (void) arg; }

/* For floating point.  bufa is all zeros: whatever a loop adds and multiplies, the result is zero, and never
   a denormal number, which the R10000 leaves to the system.  bufb holds random numbers from 0 to 7, to compare.  */
void setup_float(int arg)
{
  static const unsigned int high[8] = { 0, 0x3ff00000, 0x40000000, 0x40080000, 0x40100000, 0x40140000, 0x40180000, 0x401c0000 };
  unsigned int *const a = (unsigned int *) bufa, *const b = (unsigned int *) bufb, s = 1;
  int i;
  for (i = 0; i < 16384; i += 2) { s = next(s); a[i] = a[i + 1] = b[i + 1] = 0; b[i] = high[s >> 16 & 7]; }
  (void) arg;
}

/* Every element points to another one, all in one ring, in random order, so
   that nothing can guess the next address.  bufb serves as the list.  */
void setup_chase(int arg)
{
  const unsigned int stride = (unsigned int) (arg & 255) * 4, count = (unsigned int) (arg >> 8) * 1024 / stride;
  unsigned int *const order = (unsigned int *) bufb, i, s = 1;
  for (i = 0; i < count; i++) order[i] = i;
  for (i = count - 1; i > 0; i--) { unsigned int j, t; s = next(s); j = (s >> 8) % (i + 1); t = order[i]; order[i] = order[j]; order[j] = t; }
  for (i = 0; i < count; i++) *(unsigned char **) (bufa + order[i] * stride) = bufa + order[i + 1 < count ? i + 1 : 0] * stride;
}

/* The same ring, but it leaves a page of 4 KB only when all of its 64 lines were read.  */
void setup_pages(int arg)
{
  unsigned int page, i, s = 1; unsigned char **last = NULL;
  for (page = 0; page < BIG / 2; page += 4096) {
    unsigned int order[64];
    for (i = 0; i < 64; i++) order[i] = i;
    for (i = 63; i > 0; i--) { unsigned int j, t; s = next(s); j = (s >> 8) % (i + 1); t = order[i]; order[i] = order[j]; order[j] = t; }
    for (i = 0; i < 64; i++) if (order[i] == 0) { order[i] = order[0]; order[0] = 0; }             /* each page begins at its first line */
    for (i = 0; i < 64; i++) { unsigned char *const p = bufa + page + order[i] * 64; if (last) *last = p; last = (unsigned char **) p; }
  }
  *last = bufa; (void) arg;
}

/* ---- with the counters of the processor ----------------------------------- */

/* A window counts two events while the loop is called `calls` times.  On the
   R10000 events 0 to 15 belong to one counter and 16 to 31 to the other, and
   0 and 16 are both the cycles: every window can count the cycles beside its
   event.  On the R12000 the cycles are event 0 only.  */
static int pair[32][2], pairs, r12k;
static void plan(void)
{
  int i;
  for (i = 17 - r12k; i < 32; i++) { pair[pairs][0] = 0; pair[pairs++][1] = i; }
  for (i = 1; i < 16; i++) { pair[pairs][0] = i; pair[pairs++][1] = 16; }
}

/* The least of every event, and of the time, over the windows.  Something disturbed a
   window whose cycles are 1 % more than those of the fastest one, or whose time is 2 % more:
   it is repeated, up to four times.  The return value is `busy`: of the time of all windows,
   also of the repeated ones, the part that their cycles do not explain.  */
static double measure(const kernel *k, int calls, double *value, double *clock)
{
  double fastest = -1, sum = 0, own = 0;                  /* own: the cycles of the windows; with the least time of one, their time */
  int p, e, i, uncounted = 0;
  for (e = 0; e < 32; e++) value[e] = -1;
  *clock = 1e30;
  for (p = 0; p < pairs; p++) {
    const int e0 = pair[p][0], e1 = pair[p][1], with_cycles = e0 == 0 || (e1 == 16 && !r12k);
    int windows = p ? 1 : 5, again = 4;
    while (windows-- > 0) {
      long long c0 = 0, c1 = 0;
      double t, cycles;
      start_counters(e0, e1);
      t = now(); for (i = 0; i < calls; i++) k->run(k->n); t = now() - t;
      read_counters(e0, &c0, e1, &c1);
      cycles = (double) (e0 == 0 ? c0 : c1);
      sum += t; if (with_cycles) own += cycles; else uncounted++;
      if (((with_cycles && fastest > 0 && cycles > fastest * 1.01) || t > *clock * 1.02) && again-- > 0) { windows++; continue; }
      if (with_cycles && (fastest < 0 || cycles < fastest)) fastest = cycles;
      if (t < *clock) *clock = t;
      if (value[e0] < 0 || c0 < value[e0]) value[e0] = (double) c0;
      if (value[e1] < 0 || c1 < value[e1]) value[e1] = (double) c1;
    }
  }
  value[0] = fastest;
  if (!r12k) value[16] = fastest;
  own = (own / fastest + uncounted) * *clock;
  return sum > own ? 100 * (sum - own) / sum : 0;
}

static void nothing(int n) { (void) n; }
static const kernel empty = { "", 1, setup_none, 0, nothing, 0, 0, 0 };
static double window_costs[32], call_costs[32], clock_window, clock_call;     /* of the measuring itself */

static int calls_in_window(const kernel *k)               /* so many that a window takes at least 2 ms */
{
  long long c0, c1;
  int calls = 1;
  start_counters(0, 17 - r12k); k->run(k->n); read_counters(0, &c0, 17 - r12k, &c1);
  while (calls * c0 < 400000 && calls < 1024) calls *= 2;
  return calls;
}

static void with_counters(const kernel *k, double mhz)
{
  double value[32], clock, busy;
  const int calls = calls_in_window(k);
  int e;
  busy = measure(k, calls, value, &clock);
  printf("%-34s | %d", k->name, k->units);
  for (e = 0; e < 32; e++) { const double v = (value[e] - window_costs[e] - calls * call_costs[e]) / calls; printf(" %.1f", v > 0 ? v : 0); }
  clock = (clock * mhz - clock_window - calls * clock_call) / calls;
  printf(" %.1f %.1f\n", clock > 0 ? clock : 0, busy);
}

/* Does the loop use what lies behind the L1 cache?  One miss in 5000 cycles, at 100 cycles each, is 2 %.
   The misses of the measuring itself do not count, and an interrupt can only add some: one window
   without misses is enough for a no.  */
static int leaves_l1(const kernel *k)
{
  const int calls = calls_in_window(k);
  int again, i;
  for (again = 0; again < 3; again++) {
    long long cycles, none, code, data;
    start_counters(0, 17 - r12k); for (i = 0; i < calls; i++) k->run(k->n); read_counters(0, &cycles, 17 - r12k, &none);
    start_counters(9, 25); for (i = 0; i < calls; i++) k->run(k->n); read_counters(9, &code, 25, &data);
    if ((code + data - window_costs[9] - window_costs[25]) * 5000 < cycles) return 0;
  }
  return 1;
}

/* What a window and a call cost when the routine does nothing: from windows of 1 and of 1024 calls.  */
static void costs_of_measuring(double mhz)
{
  double one[32], many[32], v[32], c1 = 1e30, c2 = 1e30, c;
  int e, r;
  for (e = 0; e < 32; e++) one[e] = many[e] = 1e30;
  for (r = 0; r < 3; r++) {
    measure(&empty, 1, v, &c); if (c < c1) c1 = c;
    for (e = 0; e < 32; e++) if (v[e] < one[e]) one[e] = v[e];
    measure(&empty, 1024, v, &c); if (c < c2) c2 = c;
    for (e = 0; e < 32; e++) if (v[e] < many[e]) many[e] = v[e];
  }
  for (e = 0; e < 32; e++) { call_costs[e] = (many[e] - one[e]) / 1023; if (call_costs[e] < 0) call_costs[e] = 0; window_costs[e] = one[e] - call_costs[e]; }
  clock_call = (c2 - c1) * mhz / 1023; if (clock_call < 0) clock_call = 0;
  clock_window = c1 * mhz - clock_call;
  printf("# overhead: a window %.0f cycles and %.0f instructions, a call %.1f cycles and %.1f instructions\n",
         window_costs[0], window_costs[r12k ? 15 : 17], call_costs[0], call_costs[r12k ? 15 : 17]);
}

/* ---- without counters: the time of the process ---------------------------- */

/* IRIX notes for every process how long it ran in its own code, and stops that clock while an
   interrupt or the system works (PIOCUSAGE of /proc).  The counter of the cycles does the same
   on an R10000.  An O2 has an interrupt every millisecond, 1 to 2 % of the time; no window of a
   useful length falls between two of them.

   That clock runs at a wrong rate: 0.903 of the true time on an O2 with an R5000, 0.980 with an
   R10000 (measured).  CLOCK_SGI_CYCLE runs at the right one, so the two are compared first, in
   windows short enough to see no interrupt.  gettimeofday is of no use for this: between two
   ticks of the system it runs at the wrong rate too, and it jumps at the tick.

   What the system does for the program without leaving its fast path counts as the program's
   own time: a TLB miss, above all.  The counters of an R10000 leave that out.  */
static int proc = -1;                                     /* /proc/pinfo/PID */
static double rate;                                       /* the time of the process for 1 us of true time; 0: it is of no use here */

static double cycle_clock(void) { struct timespec t; clock_gettime(CLOCK_SGI_CYCLE, &t); return t.tv_sec * 1e6 + t.tv_nsec * 1e-3; }      /* us */
static double own_time(void)
{
  prusage_t u;
  if (rate == 0) return cycle_clock();
  ioctl(proc, PIOCUSAGE, &u); return (u.pu_utime.tv_sec * 1e6 + u.pu_utime.tv_nsec * 1e-3) / rate;
}

/* The time of `calls` calls by both clocks, in us.  */
static double window(const kernel *k, int calls, double *real)
{
  double own, t;
  int i;
  own = own_time(); t = cycle_clock(); for (i = 0; i < calls; i++) k->run(k->n); t = cycle_clock() - t; own = own_time() - own;
  *real = t; return own;
}

static void spin(int n) { volatile int i; for (i = 0; i < n; i++) ; }

/* A window is thrown away when the two times differ by more than a fifth.
   - The process got less than its true time: another process ran, too, or an interrupt fell
     into a very short window.
   - CLOCK_SGI_CYCLE is wrong now and then.  On the O2 a reading can be 64.4 s too low.  That is
     2^32 steps of 15 ns: the counter seems to have 32 bits, and the upper half comes late.  A
     window that ends in such a reading seems to take less than no time.  About one window in
     10000 did (8 of 86000 on an R5000).  */
static int useless(double own, double real) { return own < .8 * real || real < .8 * own; }

/* The same work in windows of 0.1 and of 0.4 ms: by how much more time of the process, for how much more true time?  */
static void find_rate(void)
{
  kernel s = { "", 1, setup_none, 0, spin, 64, 0, 0 };
  double least[2][2], own, real;
  int w, i, again;
  char name[40];
  sprintf(name, "/proc/pinfo/%d", (int) getpid()); proc = open(name, O_RDONLY);
  { prusage_t u; if (proc < 0 || ioctl(proc, PIOCUSAGE, &u) < 0) return; }
  rate = 1;
  do { s.n *= 2; window(&s, 1, &real); } while ((real < 100 || real > 1e6) && s.n < (1 << 24));
  for (again = 0; again < 5; again++) {
    for (w = 0; w < 2; w++) {
      s.n = w ? s.n * 4 : s.n;
      least[w][0] = least[w][1] = 1e30;
      for (i = 0; i < 500; i++) {
        own = window(&s, 1, &real);
        if (own < .5 * real || real < .5 * own) continue; /* the rate is not known yet, but it is not that far off */
        if (own < least[w][0]) least[w][0] = own;
        if (real < least[w][1]) least[w][1] = real;
      }
    }
    s.n /= 4;
    rate = (least[1][0] - least[0][0]) / (least[1][1] - least[0][1]);
    if (rate > .5 && rate < 2) return;
    rate = 1;
  }
  rate = 0;                                               /* a clock that counts in ticks of 10 ms, for one */
}

static double least_time(const kernel *k, int calls, int windows, double *clock, double *busy)
{
  double own, real, least = 1e30, all = 0, mine = 0;
  int r, more = windows;
  *clock = 1e30;
  for (r = 0; r < windows; r++) {
    own = window(k, calls, &real);
    if (useless(own, real) && more-- > 0) { r--; continue; }
    all += real; mine += own;
    if (own < least) least = own;
    if (real < *clock) *clock = real;
  }
  *busy = all > mine ? 100 * (all - mine) / all : 0;
  return least;
}

static void costs_by_time(double mhz)
{
  double one, many, clock, busy;
  find_rate();
  one = least_time(&empty, 1, 200, &clock, &busy); many = least_time(&empty, 1024, 200, &clock, &busy);
  clock_call = (many - one) * mhz / 1023; if (clock_call < 0) clock_call = 0;
  clock_window = one * mhz - clock_call;
  if (rate > 0) printf("# rate: %.4f (the time of the process for 1 of CLOCK_SGI_CYCLE)\n", rate);
  else printf("# rate: none (no time of the process; CLOCK_SGI_CYCLE is used, with the interrupts in it)\n");
  printf("# overhead: a window %.0f cycles, a call %.1f cycles\n", clock_window, clock_call);
}

static void with_time(const kernel *k, double mhz)
{
  double own, real, clock, busy, a, b, c;
  int calls = 1;
  window(k, 1, &a); window(k, 1, &b); window(k, 1, &c);   /* the middle one: the clock may be wrong in one of them */
  real = a < b ? (b < c ? b : a < c ? c : a) : (a < c ? a : b < c ? c : b);
  while (calls * real < 2000 && calls < 1024) calls *= 2; /* a window of 2 ms at least */
  own = (least_time(k, calls, 9, &clock, &busy) * mhz - clock_window - calls * clock_call) / calls;
  printf("%-34s | %d %.1f %.1f %.1f\n", k->name, k->units, own > 0 ? own : 0, clock * mhz / calls, busy);
}

int main(int argc, char **argv)
{
  const kernel *const tables[3] = { micro_kernels, combo_kernels, lib_kernels };
  const double mhz = argc > 1 ? atof(argv[1]) : 0;
  void *const lib = dlopen("libperfex.so", RTLD_NOW);
  long long c0 = 0, c1 = 0;
  int t, e, only_lib = 0, only_l2 = 0, mips3 = 0;
  if (mhz <= 0) { fprintf(stderr, "usage: kern MHZ [-r12k] [-mips3] [-l2] [-lib | part of a name]\n"); return 2; }
  if (argc > 2 && !strcmp(argv[2], "-r12k")) { r12k = 1; argv++; argc--; }
  if (argc > 2 && !strcmp(argv[2], "-mips3")) { mips3 = 1; argv++; argc--; }
  if (argc > 2 && !strcmp(argv[2], "-l2")) { only_l2 = 1; argv++; argc--; }
  if (lib != NULL) {
    start_counters = (int (*)(int, int)) dlsym(lib, "start_counters");
    read_counters = (int (*)(int, long long *, int, long long *)) dlsym(lib, "read_counters");
    if (start_counters != NULL && read_counters != NULL && (start_counters(0, 17) < 0 || read_counters(0, &c0, 17, &c1) < 0 || c0 <= 0)) start_counters = NULL;
  }
  if (start_counters != NULL) {
    printf("# method: counters\n# columns: units");
    for (e = 0; e < 32; e++) printf(" e%d", e);
    printf(" clock busy\n");
    plan(); costs_of_measuring(mhz);
  } else {
    printf("# method: time of the process\n# columns: units cycles clock busy\n");
    costs_by_time(mhz);
  }
  if (argc > 2 && !strcmp(argv[2], "-lib")) { only_lib = 1; argc = 2; }
  for (t = only_lib ? 2 : 0; t < 3; t++) {
    const kernel *k;
    for (k = tables[t]; k->name; k++) {
      if ((argc > 2 && strstr(k->name, argv[2]) == NULL) || (mips3 && k->isa > 3)) continue;
      k->setup(k->arg);
      k->run(k->n); k->run(k->n);                         /* caches, TLB and branch prediction warm */
      if (only_l2 && start_counters != NULL && !leaves_l1(k)) continue;
      if (start_counters != NULL) with_counters(k, mhz); else with_time(k, mhz);
      fflush(stdout);
    }
  }
  puts("# complete");
  return 0;
}
