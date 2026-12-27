/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Milan Malich */
/* transform.c -- a 4x4 transform: long runs of additions and subtractions.

   This is where the lanes pay most.  A whole row is one register, so adding
   two rows adds four numbers, and the transposition turns columns into rows
   for the second pass.  The Hadamard transform is the simplest transform of
   this kind (H.264 uses it); a DCT has the same structure with a few
   multiplications by constants (psimd_scale) in between.

   Look at psimd_hadamard4x4 in src/pseudo_simd.c for the count of the bias:
   the transposition needs separate lanes, the additions do not.  */
#include <stdio.h>
#include <string.h>
#include "pseudo_simd.h"

/* A 4x4 block, one row on a line.  */
static void show(const char *what, const short *m)
{
  int i;
  puts(what);
  for (i = 0; i < 16; i++) printf("%7d%s", m[i], i % 4 == 3 ? "\n" : "");
}

int main(void)
{
  static union { psimd_t align; short s[16]; } m, plain, first;
  static const short picture[16] = { 52, 55, 61, 66,  70, 61, 64, 73,  63, 59, 55, 90,  67, 61, 68, 104 };
  int i, failed = 0;

  memcpy(m.s, picture, sizeof picture); memcpy(plain.s, picture, sizeof picture); memcpy(first.s, picture, sizeof picture);
  show("a block of a picture:", m.s);

  psimd_transpose4x4(m.s); psimd_transpose4x4_plain(plain.s);
  show("transposed:", m.s);
  if (memcmp(m.s, plain.s, sizeof m.s)) failed = 1;
  psimd_transpose4x4(m.s); psimd_transpose4x4_plain(plain.s);           /* twice: as before */

  psimd_hadamard4x4(m.s); psimd_hadamard4x4_plain(plain.s);
  show("transformed (the first number is the sum of all):", m.s);
  if (memcmp(m.s, plain.s, sizeof m.s)) failed = 1;

  /* The transform is its own inverse, up to the factor 16.  Divide first,
     so that the numbers stay within -2047..2047.  */
  {
    const psimd_k kk = *psimd_constants, *k = &kk;
    /* Row by row: four short from memory to the sum form, / 4, and back.  */
    for (i = 0; i < 16; i += 4)
      PSIMD_STORE(m.s + i, psimd_to_memory(k, psimd_shr(k, psimd_from_memory(k, PSIMD_LOAD(m.s + i)), 2)));
    psimd_hadamard4x4(m.s);
    for (i = 0; i < 16; i += 4)
      PSIMD_STORE(m.s + i, psimd_to_memory(k, psimd_shr(k, psimd_from_memory(k, PSIMD_LOAD(m.s + i)), 2)));
  }
  show("divided by 4, transformed again, divided by 4 (rounding loses a little):", m.s);
  for (i = 0; i < 16; i++) if (m.s[i] - first.s[i] > 2 || first.s[i] - m.s[i] > 2) failed = 1;

  puts(failed ? "transform: FAILED" : "transform: ok");
  return failed;
}
