/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Milan Malich */
/* decoder.c -- the two inner loops of a video codec.

   A decoder adds differences to a predicted block and limits the result to
   0..255 (psimd_add_limited).  An encoder looks for the place where a block
   fits best by the sum of absolute differences (psimd_sad).  */
#include <stdio.h>
#include <string.h>
#include "pseudo_simd.h"

int main(void)
{
  static union { psimd_t align; unsigned char c[64]; } block, plain;
  static union { psimd_t align; short s[64]; } change;
  static unsigned char line[96], pattern[16];
  int i, x, best = -1, failed = 0;
  unsigned int least = ~0u;

  /* An 8x8 block: a soft gradient as the prediction, and differences that
     push a few pixels below 0 and above 255.  */
  for (i = 0; i < 64; i++) {
    block.c[i] = plain.c[i] = (unsigned char) (16 + 3 * (i % 8) + 28 * (i / 8));
    change.s[i] = (short) (i % 9 == 0 ? -40 : i % 7 == 3 ? 90 : (i * 5) % 7 - 3);
  }
  /* The unions put both arrays at multiples of 8, so the fast loop runs.  */
  psimd_add_limited(block.c, change.s, 64);
  psimd_add_limited_plain(plain.c, change.s, 64);
  puts("prediction + differences, limited to 0..255:");
  for (i = 0; i < 64; i++) printf("%4d%s", block.c[i], i % 8 == 7 ? "\n" : "");
  if (memcmp(block.c, plain.c, 64)) failed = 1;

  /* The test that makes it fast: one AND tells for four numbers whether
     any is outside 0..255.  Only then is the limiting code run.  */
  {
    const psimd_k kk = *psimd_constants, *k = &kk;
    psimd_t inside = psimd_set4(0, 255, 17, 128), outside = psimd_set4(3, 256, 9, 100), below = psimd_set4(3, 25, -1, 100);
    printf("outside 0..255?  %s %s %s\n", psimd_outside255(k, inside) ? "yes" : "no",
           psimd_outside255(k, outside) ? "yes" : "no", psimd_outside255(k, below) ? "yes" : "no");
    if (psimd_outside255(k, inside) || !psimd_outside255(k, outside) || !psimd_outside255(k, below)) failed = 1;
  }

  /* Motion search in one line: where in `line` is `pattern`?  The smallest
     sum of absolute differences wins.  Every place is tried, so the addresses
     take all values.  */
  for (i = 0; i < 96; i++) line[i] = (unsigned char) ((i * i) % 251);
  for (i = 0; i < 16; i++) pattern[i] = (unsigned char) (line[37 + i] + (i % 3) - 1);     /* the place 37, with a little noise */
  for (x = 0; x + 16 <= 96; x++) {
    unsigned int sad = psimd_sad(line + x, pattern, 16);
    if (sad != psimd_sad_plain(line + x, pattern, 16)) failed = 1;
    if (sad < least) { least = sad; best = x; }
  }
  printf("the pattern fits best at %d (sum of absolute differences %u)\n", best, least);
  if (best != 37) failed = 1;

  puts(failed ? "decoder: FAILED" : "decoder: ok");
  return failed;
}
