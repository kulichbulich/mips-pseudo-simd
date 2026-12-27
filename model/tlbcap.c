/* tlbcap.c -- how many entries of the TLB a program has, and what a page of code costs.

   tlbcap d|c|b N ROUNDS

   In every round N pages of data are read (d), N routines on N pages of code are
   called (c), or both (b).  Neighbours are 8 KB and one cache line apart: each has
   its own entry of the TLB (an entry holds two pages of 4 KB) and its own set of
   the first-level cache.

   Build it with the cross compiler (GCC only) and run it on the SGI under perfex,
   with N from 0 to 128 and about 4.8 million steps (N times ROUNDS) each:

     mips-sgi-irix6n32-gcc -O3 -march=mips4 -mno-shared -o tlbcap tlbcap.c
     perfex -e 0 -e 23 ./tlbcap c 54 88888

   Event 23 is the TLB miss; take away what N = 0 shows.  The loop itself needs an
   entry or two besides the N: one for its code (the first routine may lie on the
   same pages) and one for the stack, if the compiler keeps a variable there.

   On an O2 with an R10000 and IRIX 6.5.22 there were no misses up to N = 53, with
   d and with c, and up to 26 with b; from 54 and 28 on they rise.  A program has 54
   entries; the system keeps the other 10 of the 64.  Below that, c takes 3 cycles
   more a call from N = 12 on: the fetch stage knows 8 pages by itself and has to
   ask the TLB about any other.  `model.py run ./tlbcap c 54 88888` calculates the
   same program.  */
#include <stdio.h>
#include <stdlib.h>
#define PLACES 128

/* PLACES routines, 8256 bytes apart; each only returns.  */
__asm__ ("\t.text\n\t.set\tpush\n\t.set\tnoreorder\n\t.align\t6\n\t.globl\thop\nhop:\n"
         "\t.rept\t128\n\tjr\t$31\n\tnop\n\t.space\t8248\n\t.endr\n\t.set\tpop\n");
extern char hop[];
static char data[PLACES * 8224 + 8192];

int main(int argc, char **argv)
{
  const char mode = argc > 3 ? argv[1][0] : 'd'; const int n = argc > 3 ? atoi(argv[2]) : 0; const long rounds = argc > 3 ? atol(argv[3]) : 0;
  volatile unsigned char *const d = (volatile unsigned char *) data; long r; int i; unsigned sum = 0;
  if (n > PLACES) return 1;
  for (i = 0; i < PLACES; i++) data[i * 8224] = (char) i;       /* the pages are made here, not in the loop */
  for (i = 0; i < PLACES; i++) ((void (*)(void)) (hop + i * 8256))();
  for (r = 0; r < rounds; r++) {
    if (mode != 'c') for (i = 0; i < n; i++) sum += d[i * 8224];
    if (mode != 'd') for (i = 0; i < n; i++) ((void (*)(void)) (hop + i * 8256))();
  }
  printf("%u\n", sum);
  return 0;
}
