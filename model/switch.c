/* switch.c -- what does it cost a loop when another process runs beside it?

     ./switch work KB PASSES    adds up KB kilobytes PASSES times and prints its own cycles and
                                L2 misses (user mode only, from the processor's counters)
     ./switch hog KB SECONDS    walks KB kilobytes again and again (0: only counts in a register)
                                and ends after SECONDS

   Built like the other programs (gcc -march=mips4 -O2 switch.c -o switch), and run on the SGI:

     ./switch work 512 6000                                      alone
     ./switch hog 0 120 &    ./switch work 512 6000; kill $!     beside a process that only counts
     ./switch hog 2048 120 & ./switch work 512 6000; kill $!     beside one that walks 2 MB

   On the O2 (R10000, 195 MHz, 1 MB L2) the three gave 198535, 198950 and 290337 cycles a
   pass, and 1.5, 3.2 and 646 L2 misses a pass.  With 16 KB and 600000 passes: 6151, 6151
   and 6223 cycles.  "Switches against its will" counts the interrupts too: about 134 a
   second with nothing else running.  */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dlfcn.h>
#include <sys/time.h>
#include <sys/resource.h>

static unsigned char buf[4 << 20] __attribute__((aligned(4096)));
static double now(void) { struct timeval t; gettimeofday(&t, NULL); return t.tv_sec + t.tv_usec * 1e-6; }

int main(int argc, char **argv)
{
  const long kb = argc > 2 ? atol(argv[2]) : 0, n = argc > 3 ? atol(argv[3]) : 0;
  static volatile unsigned long long sink;
  if (argc != 4 || kb < 0 || kb > 4096 || n <= 0) { fprintf(stderr, "usage: switch work|hog KB N\n"); return 2; }
  memset(buf, 1, sizeof buf);
  if (!strcmp(argv[1], "hog")) {
    alarm((unsigned) n);                                  /* SIGALRM ends it, whatever else happens */
    for (;;) {
      long i;
      if (kb == 0) { unsigned long long x = 0; for (i = 0; i < 100000000; i++) x += i; sink += x; }
      else for (i = 0; i < kb * 1024; i += 32) buf[i]++;
    }
  } else {
    void *const lib = dlopen("libperfex.so", RTLD_NOW);
    int (*start)(int, int) = lib ? (int (*)(int, int)) dlsym(lib, "start_counters") : NULL;
    int (*read2)(int, long long *, int, long long *) = lib ? (int (*)(int, long long *, int, long long *)) dlsym(lib, "read_counters") : NULL;
    const unsigned long long *const first = (const unsigned long long *) buf, *const end = first + kb * 128;
    long long cycles = 0, misses = 0;
    struct rusage a, b;
    unsigned long long s = 0;
    double t;
    long pass;
    if (!start || !read2) { fprintf(stderr, "no libperfex\n"); return 1; }
    for (pass = 0; pass < 3; pass++) { const unsigned long long *p; for (p = first; p < end; p++) s += *p; }   /* warm */
    getrusage(RUSAGE_SELF, &a); t = now(); start(0, 26);
    for (pass = 0; pass < n; pass++) { const unsigned long long *p; for (p = first; p < end; p++) s += *p; sink = s; }
    read2(0, &cycles, 26, &misses); t = now() - t; getrusage(RUSAGE_SELF, &b);
    printf("%4ld KB: %.0f cycles a pass, %.1f L2 misses a pass, %.2f s, %ld switches against its will, %ld of its own; %.3f G cycles, %lld misses, sum %llx\n",
           kb, (double) cycles / n, (double) misses / n, t, (long) (b.ru_nivcsw - a.ru_nivcsw), (long) (b.ru_nvcsw - a.ru_nvcsw), cycles * 1e-9, misses, (unsigned long long) sink);
  }
  return 0;
}
