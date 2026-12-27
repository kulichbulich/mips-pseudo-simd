/* tlbtime.c -- tlbcap.c for a machine without counters: it times itself.

   tlbtime MHZ [SPACING]

   For N = 1 .. 72 pages it prints the cycles a step when N pages of data are read (d), N
   routines on N pages of code are called (c), or both (b), as tlbcap.c does it.  The time
   is that of the process (PIOCUSAGE), scaled with CLOCK_SGI_CYCLE as in kmain.c.
   SPACING is the number of bytes between two neighbours: 8224 (the default) gives every
   one its own entry of the TLB, with 4128 two share one.

     mips-sgi-irix6n32-gcc -O3 -march=mips4 -mno-shared -o tlbtime tlbtime.c
     ./tlbtime 200

   On an O2 with an R5000 and IRIX 6.5.22 a step took 6.4 cycles with d and 8.3 with c up
   to N = 36, and 7.6 with b up to 18.  From 37 and 20 on it rises by 1 to 6 cycles for
   every page more, to about 40: by then every step misses.  With 4128 bytes d stays at
   6.3 up to N = 68.  So a program has 36 entries besides its own, of the 48.  */
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/time.h>
#include <sys/procfs.h>
#define PLACES 128
__asm__ ("\t.text\n\t.set\tpush\n\t.set\tnoreorder\n\t.align\t6\n\t.globl\thop\nhop:\n"
         "\t.rept\t128\n\tjr\t$31\n\tnop\n\t.space\t8248\n\t.endr\n\t.set\tpop\n");
extern char hop[];
static char data[PLACES * 8224 + 8192];
static int proc;
static double cyc(void) { struct timespec t; clock_gettime(CLOCK_SGI_CYCLE, &t); return t.tv_sec * 1e6 + t.tv_nsec * 1e-3; }
static double own(void) { prusage_t u; ioctl(proc, PIOCUSAGE, &u); return u.pu_utime.tv_sec * 1e6 + u.pu_utime.tv_nsec * 1e-3; }
static unsigned sum;
static void rounds_of(char mode, int n, long rounds, int space, int cspace)
{
  volatile unsigned char *const d = (volatile unsigned char *) data; long r; int i;
  for (r = 0; r < rounds; r++) {
    if (mode != 'c') for (i = 0; i < n; i++) sum += d[i * space];
    if (mode != 'd') for (i = 0; i < n; i++) ((void (*)(void)) (hop + i * cspace))();
  }
}
static void spin(long n) { volatile long i; for (i = 0; i < n; i++) ; }
int main(int argc, char **argv)
{
  const double mhz = argc > 1 ? atof(argv[1]) : 200; const int space = argc > 2 ? atoi(argv[2]) : 8224;
  char name[40]; int n, m, i; double rate, u1 = 1e30, e1 = 1e30, u2 = 1e30, e2 = 1e30;
  sprintf(name, "/proc/pinfo/%d", (int) getpid()); proc = open(name, O_RDONLY);
  for (i = 0; i < PLACES; i++) data[i * 8224] = (char) i;
  for (i = 0; i < PLACES; i++) ((void (*)(void)) (hop + i * 8256))();
  for (i = 0; i < 400; i++) { double u = own(), e = cyc(); spin(2000); e = cyc() - e; u = own() - u; if (u < u1) u1 = u; if (e < e1) e1 = e; }
  for (i = 0; i < 400; i++) { double u = own(), e = cyc(); spin(8000); e = cyc() - e; u = own() - u; if (u < u2) u2 = u; if (e < e2) e2 = e; }
  rate = (u2 - u1) / (e2 - e1);
  printf("# rate %.4f, spacing %d bytes; cycles a step for d, c, b\n", rate, space);
  for (n = 1; n <= 72; n += n < 12 ? 1 : n < 36 ? 2 : n < 52 ? 1 : 4) {
    printf("%3d", n);
    for (m = 0; m < 3; m++) {
      const long rounds = 1200000 / n; double best = 1e30; int again;
      rounds_of("dcb"[m], n, 2000 / n + 1, space, 8256);
      for (again = 0; again < 3; again++) { double u = own(); rounds_of("dcb"[m], n, rounds, space, 8256); u = own() - u; if (u < best) best = u; }
      printf(" %8.3f", best / rate * mhz / ((double) rounds * n * (m == 2 ? 2 : 1)));
    }
    printf("\n"); fflush(stdout);
  }
  return (int) (sum & 0);
}
