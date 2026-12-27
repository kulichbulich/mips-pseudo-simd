/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Milan Malich */
/* forms.c -- the two ways to hold four numbers, and the single operations.

   Prints every step for the numbers 5, -1, 300, -7 (lane 0 first), and
   checks each result.  Start here.  */
#include <stdio.h>
#include "pseudo_simd.h"

static int failed;

/* Prints a register in hexadecimal, four digits for each lane, lane 3 first,
   and compares it with what the text says.  */
static void hex(const char *what, psimd_t x, psimd_t want)
{
  printf("%-36s %016llx%s\n", what, x, x == want ? "" : "   WRONG");
  if (x != want) failed = 1;
}

/* Prints a register in sum form and compares it with four numbers.  */
static void sum(const char *what, psimd_t s, int e0, int e1, int e2, int e3)
{
  int ok = psimd_get4(s, 0) == e0 && psimd_get4(s, 1) == e1 && psimd_get4(s, 2) == e2 && psimd_get4(s, 3) == e3;
  printf("%-36s %6d %6d %6d %6d%s\n", what, psimd_get4(s, 0), psimd_get4(s, 1), psimd_get4(s, 2), psimd_get4(s, 3), ok ? "" : "   WRONG");
  if (!ok) failed = 1;
}

/* The same for the separate form: every lane is 0..65535.  */
static void separate(const char *what, psimd_t u, unsigned e0, unsigned e1, unsigned e2, unsigned e3)
{
  int ok = psimd_lane4(u, 0) == e0 && psimd_lane4(u, 1) == e1 && psimd_lane4(u, 2) == e2 && psimd_lane4(u, 3) == e3;
  printf("%-36s %6u %6u %6u %6u%s\n", what, psimd_lane4(u, 0), psimd_lane4(u, 1), psimd_lane4(u, 2), psimd_lane4(u, 3), ok ? "" : "   WRONG");
  if (!ok) failed = 1;
}

int main(void)
{
  /* Once per function: copy the constants from the table the compiler
     cannot see through.  All operations take them from k.  */
  const psimd_k kk = *psimd_constants, *k = &kk;
  psimd_t s = psimd_set4(5, -1, 300, -7), ten = psimd_same4(10), u, m;

  puts("-- the two forms");
  hex("sum form", s, 0xfff9012bffff0005ULL);              /* 300 shows as 012b: the -1 below borrowed */
  hex("separate form: + bias", s + k->bias, 0x7ff9812c7fff8005ULL);
  hex("as four short in memory", psimd_to_memory(k, s), 0xfff9012cffff0005ULL);
  sum("read back with psimd_get4", s, 5, -1, 300, -7);

  /* One ordinary instruction each (the multiplication two).  Borrows between
     the lanes come and go by themselves.  */
  puts("-- sum form: + - << * need no masks");
  sum("s + 10", s + ten, 15, 9, 310, 3);
  sum("s - 10", s - ten, -5, -11, 290, -17);
  sum("s << 2", s << 2, 20, -4, 1200, -28);
  sum("s * -3", psimd_mul(s, -3), -15, 3, -900, 21);
  sum("ramp from 10 in steps of 3", psimd_ramp4(10, 3), 10, 13, 16, 19);

  /* These add the bias, do their work on separate lanes and take the bias
     off again.  The arguments are in sum form.  sum() prints results that are
     in sum form too, separate() those that have no sign any more.  */
  puts("-- operations that go through the separate form");
  sum("s >> 1, rounding down", psimd_shr(k, s, 1), 2, -1, 150, -4);
  sum("s * 362 / 256", psimd_scale(k, s, 362), 7, -2, 424, -10);
  sum("larger of s and 10", psimd_max(k, s, ten), 10, 10, 300, 10);
  sum("smaller of s and 10", psimd_min(k, s, ten), 5, -1, 10, -7);
  separate("negative numbers become 0", psimd_positive(k, s), 5, 0, 300, 0);
  separate("limited to 0..255", psimd_limit(k, s), 5, 0, 255, 0);
  separate("absolute value", psimd_abs(k, s), 5, 1, 300, 7);
  printf("%-36s %6u%s\n", "sum of the absolute values", psimd_total(psimd_abs(k, s)),
         psimd_total(psimd_abs(k, s)) == 313 ? "" : "   WRONG");
  if (psimd_total(psimd_abs(k, s)) != 313) failed = 1;

  /* A comparison gives 1 or 0 in each lane, psimd_mask makes ffff or 0 of
     it, and psimd_select takes the bits of one or the other register.  */
  puts("-- comparing and choosing");
  m = psimd_ge(k, s, ten);
  separate("1 where s >= 10", m, 0, 0, 1, 0);
  m = psimd_mask(m);
  separate("as a mask", m, 0, 0, 0xFFFF, 0);
  /* Choosing moves bits, so it needs separate lanes: with the bias.  */
  u = psimd_select(m, s + k->bias, ten + k->bias) - k->bias;
  sum("s where s >= 10, otherwise 10", u, 10, 10, 300, 10);

  puts("-- what a missing bias does");
  /* The classic mistake: a right shift in sum form.  The lane above a
     negative number comes out wrong, and nothing warns.  */
  printf("%-36s %6d %6d %6d %6d   (300 >> 1 is 150)\n", "(s >> 1) & mask, without the bias",
         (int) (short) psimd_lane4((s >> 1) & PSIMD_ALL4(0x7FFF), 0), (int) (short) psimd_lane4((s >> 1) & PSIMD_ALL4(0x7FFF), 1),
         (int) (short) psimd_lane4((s >> 1) & PSIMD_ALL4(0x7FFF), 2), (int) (short) psimd_lane4((s >> 1) & PSIMD_ALL4(0x7FFF), 3));

  puts(failed ? "forms: FAILED" : "forms: ok");
  return failed;
}
