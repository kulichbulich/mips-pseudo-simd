/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Milan Malich */
/* pixels.c -- eight pixels in one register: fading, mixing, averaging.

   Bytes are never negative, so they need no bias, and eight of them need no
   unpacking: the even bytes and the odd bytes are four 16-bit lanes each.  */
#include <stdio.h>
#include <string.h>
#include "pseudo_simd.h"

#define N 21                    /* not a multiple of 8: the routines have a head and a rest */

/* A row of pixels in hexadecimal, in the order of the memory.  */
static void show(const char *what, const unsigned char *p)
{
  int i;
  printf("%-24s", what);
  for (i = 0; i < N; i++) printf(" %02x", p[i]);
  putchar('\n');
}

int main(void)
{
  unsigned char a[N], b[N], out[N], plain[N];
  int i, failed = 0;

  for (i = 0; i < N; i++) { a[i] = (unsigned char) (i * 255 / (N - 1)); b[i] = (unsigned char) (i & 4 ? 0xF0 : 0x10); }
  show("a: a gradient", a);
  show("b: stripes", b);

  /* One operation by hand, on the first eight pixels of a: times 160 / 256.  */
  {
    const psimd_k kk = *psimd_constants, *k = &kk;
    psimd_t x = PSIMD_LOAD_ANY(a);                                      /* eight pixels, from any address */
    psimd_t even = psimd_scale_pixels(k, psimd_even_bytes(k, x), 160);  /* four of them in lanes, times 160 / 256 */
    psimd_t odd = psimd_scale_pixels(k, psimd_odd_bytes(k, x), 160);    /* the other four */
    memcpy(out, a, N);
    PSIMD_STORE_ANY(out, psimd_join_bytes(even, odd));                  /* eight bytes again */
    for (i = 0; i < 8; i++) if (out[i] != a[i] * 160 >> 8) failed = 1;
    show("first 8 of a * 160 / 256", out);
  }

  memcpy(out, a, N); memcpy(plain, a, N);
  psimd_fade(out, N, 128); psimd_fade_plain(plain, N, 128);
  show("a faded to a half", out);
  if (memcmp(out, plain, N)) failed = 1;

  /* t = 64 of 256: a quarter of a, the rest of b.  */
  psimd_mix(out, a, b, N, 64); psimd_mix_plain(plain, a, b, N, 64);
  show("1/4 of a, 3/4 of b", out);
  if (memcmp(out, plain, N)) failed = 1;

  /* Half and half has its own routine: eight lanes of 8 bits, no
     multiplication.  */
  psimd_average(out, a, b, N); psimd_average_plain(plain, a, b, N);
  show("average of a and b", out);
  if (memcmp(out, plain, N)) failed = 1;

  /* A fade to black in eight steps, as a game does it with a whole screen.  */
  for (i = 256; i >= 0; i -= 64) {
    char what[32];
    memcpy(out, b, N); memcpy(plain, b, N);
    psimd_fade(out, N, i); psimd_fade_plain(plain, N, i);
    sprintf(what, "b * %d / 256", i);
    show(what, out);
    if (memcmp(out, plain, N)) failed = 1;
  }

  puts(failed ? "pixels: FAILED" : "pixels: ok");
  return failed;
}
