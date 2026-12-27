/* example.c -- C functions as input of the model:  python3 model.py try example.c

   A comment that begins with an at sign stands before every function that is a loop of the
   model: its name, and what is not as usual.

       n       the argument of the function (4096)
       units   what the result is divided by (n)
       setup   what is in bufa and bufb before: none, random, float ... (random; see kmain.c)

   A comment that begins with a percent sign is a set of options to compile it with; there
   may be several.  Without one, and without `-o "OPTIONS"`, model.py takes four usual ones.

   The functions may not call libc: the simulator has none.  bufa and bufb (kern.h) are 8 MB each.  */
#include "kern.h"
#include "pseudo_simd.h"

/*% -O2 */
/*% -O3 */
/*% -march=mips4 -mtune=r10000 -O3 -funroll-loops */
/*% -march=mips4 -mtune=r5000 -fno-schedule-insns -O3 -funroll-loops -mno-shared -ffp-contract=off */

/*@ add shorts, one by one */
void add_plain(int n)
{
  short *const restrict a = (short *) bufa; const short *const restrict b = (const short *) bufb;
  int i;
  for (i = 0; i < n; i++) a[i] = (short) (a[i] + b[i]);
}

/*@ add shorts, four lanes */
void add_lanes(int n)
{
  const unsigned long long top = 0x8000800080008000ULL;
  unsigned long long *const restrict a = (unsigned long long *) bufa; const unsigned long long *const restrict b = (const unsigned long long *) bufb;
  int i;
  for (i = 0; i < n / 4; i++) a[i] = ((a[i] & ~top) + (b[i] & ~top)) ^ ((a[i] ^ b[i]) & top);      /* the top bits apart: no carry leaves a lane */
}

/*@ dot product, double | setup float | n 1024 */
void dot(int n)
{
  const double *const a = (const double *) bufa, *const b = (const double *) bufb;
  static volatile double result;
  double s = 0;
  int i;
  for (i = 0; i < n; i++) s += a[i] * b[i];
  result = s;
}

/*@ sum of 4 MB, a word a line | n 65536 */
void far(int n)
{
  static volatile int result;
  const int *const a = (const int *) bufa;
  int i, s = 0;
  for (i = 0; i < n; i++) s += a[i * 16];
  result = s;
}
