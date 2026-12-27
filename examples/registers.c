/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Milan Malich */
/* registers.c -- the pictures of doc/pseudo-simd.md, calculated on this machine.

   Read it beside the text.  Each line of the output is one register after
   one step, cut into its lanes: four hexadecimal digits are one number.
   Every result is compared with the same calculation in plain C.  */
#include <stdio.h>
#include "pseudo_simd.h"

static int failed;

/* A headline and the names of the lanes above the columns.  */
static void title(const char *what)
{ printf("\n-- %s\n%24s   lane 3   lane 2   lane 1   lane 0\n", what, ""); }

/* One register as four lanes of 16 bits.  psimd_lane4 takes out one of them,
   as it is: no sign, no bias removed.  */
static void lanes(const char *step, psimd_t x, const char *note)
{
  printf("%-24s |  %04x  |  %04x  |  %04x  |  %04x  |  %s\n", step,
         psimd_lane4(x, 3), psimd_lane4(x, 2), psimd_lane4(x, 1), psimd_lane4(x, 0), note);
}

/* The same register as eight bytes.  */
static void bytes(const char *step, psimd_t x, const char *note)
{
  int i;
  printf("%-24s ", step);
  for (i = 7; i >= 0; i--) printf(i & 1 ? "| %02x" : "  %02x ", (unsigned int) (x >> (8 * i)) & 0xFF);
  printf("|  %s\n", note);
}

/* Lane 3 first, as the lines are read.  The numbers of a sum form.  */
static void expect(psimd_t s, int e3, int e2, int e1, int e0)
{
  int ok = psimd_get4(s, 3) == e3 && psimd_get4(s, 2) == e2 && psimd_get4(s, 1) == e1 && psimd_get4(s, 0) == e0;
  printf("%-24s |%6d  |%6d  |%6d  |%6d  |%s\n", "  the numbers", psimd_get4(s, 3), psimd_get4(s, 2), psimd_get4(s, 1), psimd_get4(s, 0), ok ? "" : "  WRONG");
  if (!ok) failed = 1;
}

int main(void)
{
  const psimd_k kk = *psimd_constants, *k = &kk;          /* the masks */
  psimd_t a, b, x, y, u, t;

  /* psimd_set4 takes lane 0 first, the pictures show lane 3 first: read its
     arguments from right to left.  The + is one `daddu`.  */
  title("Four additions with one instruction");
  a = psimd_set4(5, 100, 300, 7); b = psimd_set4(10, 20, 30, 40);
  lanes("a", a, ""); lanes("b", b, "");
  lanes("a + b", a + b, "");
  expect(a + b, 47, 330, 120, 15);

  /* 65530 + 10 = 65540 = 10004 in hexadecimal: five digits, a lane has four.
     The fifth goes to the neighbour.  Nothing repairs this afterwards.  */
  title("What goes wrong 1: a result that needs more than 16 bits");
  x = 0x0007012CFFFA0005ULL; y = 0x00000000000A0000ULL;
  lanes("a", x, "lane 1 is 65530"); lanes("b", y, "lane 1 is 10");
  lanes("a + b", x + y, "lane 1 is wrong, and lane 2 is 301 instead of 300");
  if (x + y != 0x0007012D00040005ULL) failed = 1;

  /* >> 4 moves every hexadecimal digit one place to the right, also across
     the borders of the lanes.  The mask 0fff clears what came in.  */
  title("What goes wrong 2: a right shift without a mask");
  lanes("a", a, "");
  lanes("a >> 4", a >> 4, "the first digit of a lane came from its neighbour");
  lanes("(a >> 4) & 0fff each", (a >> 4) & PSIMD_ALL4(0x0FFF), "");
  expect((a >> 4) & PSIMD_ALL4(0x0FFF), 0, 18, 6, 0);

  /* This is one round of psimd_fade.  A product needs 16 bits, so the eight
     bytes are spread over two registers first.  */
  title("Eight pixels times 160 / 256, with two multiplications");
  x = 0x3C005A0A80FF28C8ULL;                              /* 60 0 90 10 128 255 40 200 */
  bytes("x", x, "eight pixels");
  a = psimd_even_bytes(k, x); lanes("even = x & LOW", a, "four of them, each with a free byte above it");
  a = psimd_mul(a, 160);      lanes("even * 160", a, "");
  a = (a >> 8) & k->low;      lanes("(that >> 8) & LOW", a, "divided by 256");
  b = psimd_odd_bytes(k, x);  lanes("odd = (x >> 8) & LOW", b, "the other four");
  b = psimd_mul(b, 160);      lanes("odd * 160", b, "");
  b &= k->high;               lanes("that & HIGH", b, "divided by 256, and already in the right place");
  y = a | b;                  bytes("both joined", y, "");
  { int i; for (i = 0; i < 8; i++) if ((int) (y >> (8 * i) & 0xFF) != (int) (x >> (8 * i) & 0xFF) * 160 / 256) failed = 1; }

  /* The three states of the same four numbers.  Only the first can be
     calculated with, only the second can be shifted, masked and compared,
     and the third is what `short` looks like in memory.  */
  title("Negative numbers: -7, 300, -1, 5");
  x = psimd_set4(5, -1, 300, -7);
  lanes("sum form", x, "012b is 299: the -1 beside it has borrowed 1");
  lanes("+ BIAS: separate form", x + k->bias, "every lane is its number + 8000");
  lanes("^ BIAS: as in memory", (x + k->bias) ^ k->bias, "012c is 300, ffff is -1");
  expect(x, -7, 300, -1, 5);

  /* One round of psimd_add_short.  */
  title("Adding numbers from memory: + 40, 30, 20, 10");
  x = psimd_to_memory(k, psimd_set4(5, -1, 300, -7)); y = psimd_to_memory(k, psimd_set4(10, 20, 30, 40));
  lanes("x", x, "as four short in memory"); lanes("y", y, "");
  u = (x ^ k->bias) + (y ^ k->bias); lanes("(x ^ BIAS) + (y ^ BIAS)", u, "BIAS is in it twice: not readable, but exact");
  u -= k->bias;                      lanes("- BIAS", u, "once: every lane is its number + 8000");
  lanes("^ BIAS", u ^ k->bias, "as four short in memory");
  expect(psimd_from_memory(k, u ^ k->bias), 33, 330, 19, 15);

  /* psimd_limit511, step by step.  The trick in both halves: a single bit
     minus itself shifted down is a run of ones below it, that is a mask.  */
  title("Limiting 255, 300, 100, -20 to 0..255");
  x = psimd_set4(-20, 100, 300, 255);
  u = x + k->bias;     lanes("f = a + BIAS", u, "");
  t = u & k->bias;     lanes("t = f & BIAS", t, "8000 where the number is not negative");
  t = t - (t >> 15);   lanes("t - (t >> 15)", t, "8000 - 1 = 7fff: a mask");
  u &= t;              lanes("f &= that", u, "the bias is gone, the negative number is 0");
  t = u & k->k0100;    lanes("t = f & 0100 each", t, "0100 where the number is above 255");
  t = t - (t >> 8);    lanes("t - (t >> 8)", t, "0100 - 1 = 00ff");
  u = (u | t) & k->low; lanes("(f | that) & LOW", u, "");
  expect(u, 255, 255, 100, 0);
  if (u != psimd_limit511(k, x) || u != psimd_limit(k, x)) failed = 1;

  /* a >= b becomes bit 15, bit 15 becomes 1, 1 becomes ffff, and that
     chooses.  Every lane decides for itself.  */
  title("Choosing the larger of a and b without a jump");
  a = psimd_set4(0, 90, 200, 10); b = psimd_set4(255, 90, 100, 50);
  lanes("a", a, ""); lanes("b", b, "");
  lanes("a - b + BIAS", a - b + k->bias, "8000 and more where a >= b");
  t = psimd_ge(k, a, b);  lanes("(that >> 15) & ONE", t, "1 where a >= b");
  t = psimd_mask(t);      lanes("m = (that << 16) - that", t, "ffff where a >= b");
  u = psimd_select(t, a, b); lanes("b ^ ((a ^ b) & m)", u, "a where m is ffff, otherwise b");
  expect(u, 50, 200, 90, 255);

  puts(failed ? "registers: FAILED" : "registers: ok");
  return failed;
}
