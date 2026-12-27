/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Milan Malich */
/* own_loop.c -- how to bring a loop of your own into lanes, step by step.

   The task: change the contrast of a row of pixels,

     p[i] = (p[i] - 128) * c / 64 + 128, limited to 0..255

   with c from 0 (everything grey) over 64 (unchanged) to 255 (four times).  */
#include <stdio.h>
#include <string.h>
#include "pseudo_simd.h"

/* Step 1: write the ordinary loop, and keep it.  It does the last pixels of
   a row, and it says what is right.  */
static void contrast_plain(unsigned char *p, int n, int c)
{
  for (; n > 0; n--, p++) {
    int x = ((*p - 128) * c >> 6) + 128;
    *p = (unsigned char) (x < 0 ? 0 : x > 255 ? 255 : x);
  }
}

/* Step 2: write down the range of every intermediate result.  It has to be
   within -32768..32767.

     p - 128         -128 ..   127
     * c           -32640 .. 32385     fits, but only just
     >> 6            -510 ..   506
     + 128           -382 ..   634     has to be limited; can be above 511

   That is why the formula divides by 64.  With / 256 and c up to 1020 for
   the same contrast, the products would need 18 bits.  The way out would be
   psimd_scale, which splits the lanes and takes many more instructions.

   Step 3: write down the form at each step.

     bytes in lanes          never negative, so both forms at once
     - 128, psimd_mul        sum form
     psimd_shr               sum form in and out; adds and removes the bias itself
     + 128                   sum form
     psimd_limit             sum form in, 0..255 out

   Step 4: write the loop.  Eight pixels a round, the even bytes and the odd
   bytes in one register each.  */
static void contrast(unsigned char *p, int n, int c)
{
#if PSIMD_FAST
  const psimd_k kk = *psimd_constants, *k = &kk;          /* the constants, once per function */
  const psimd_t middle = psimd_same4(128);
  for (; n >= 8; n -= 8, p += 8) {
    psimd_t x = PSIMD_LOAD_ANY(p);                        /* p can be at any address */
    psimd_t even = psimd_even_bytes(k, x), odd = psimd_odd_bytes(k, x);
    even = psimd_shr(k, psimd_mul(even - middle, c), 6) + middle;
    odd = psimd_shr(k, psimd_mul(odd - middle, c), 6) + middle;
    if (psimd_outside255(k, even | odd)) {                /* one test for eight pixels */
      even = psimd_limit(k, even);
      odd = psimd_limit(k, odd);
    }
    PSIMD_STORE_ANY(p, psimd_join_bytes(even, odd));
  }
#endif
  contrast_plain(p, n, c);                                /* up to 7 are left */
}

/* Step 5: compare with the ordinary loop, for equality.  This task is small
   enough to try everything: each pixel value with each c, in every place of
   the register, beside different neighbours.  The bytes around the row must
   not change.  */
static int compare(void)
{
  unsigned char a[280], b[280];
  int c, i, shift, wrong = 0;
  for (c = 0; c <= 255; c++)
    for (shift = 0; shift < 8; shift++) {
      const int at = 8 + (c + shift) % 8, n = 256 - shift % 3;
      for (i = 0; i < 280; i++) a[i] = b[i] = (unsigned char) ((i + shift) * (2 * (c % 5) + 1));
      contrast_plain(a + at, n, c);
      contrast(b + at, n, c);
      if (memcmp(a, b, sizeof a)) wrong++;
    }
  return wrong;
}

static void show(const char *what, const unsigned char *p, int n)
{
  printf("%-14s", what);
  for (; n > 0; n--) printf(" %3d", *p++);
  putchar('\n');
}

int main(void)
{
  static const unsigned char row[15] = { 0, 30, 60, 90, 110, 120, 128, 136, 146, 166, 196, 226, 240, 250, 255 };
  static const int factors[4] = { 0, 32, 64, 160 };
  unsigned char p[15];
  int i, wrong;

  show("pixels", row, 15);
  for (i = 0; i < 4; i++) {
    char what[32];
    memcpy(p, row, 15);
    contrast(p, 15, factors[i]);
    sprintf(what, "c = %d / 64", factors[i]);
    show(what, p, 15);
  }

  wrong = compare();
  printf("256 pixel values, 256 factors, 8 places: %d rows wrong\n", wrong);

  /* Step 6: time it on the SGI, with the arguments a real program would
     give.  bench/bench.c shows how.  */
  puts(wrong ? "own_loop: FAILED" : "own_loop: ok");
  return wrong != 0;
}
