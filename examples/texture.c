/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Milan Malich */
/* texture.c -- stepping through a texture and down a slope.

   psimd_row: the place in the texture and the fraction of the coordinate
   share one register, and the fraction's carry moves the place.  No
   multiplication for a pixel, and no jump.  This draws a turned and
   enlarged chessboard.

   psimd_slope: two 16.16 fixed-point numbers per register, four whole
   parts per store.  A line of a z buffer.  */
#include <stdio.h>
#include <string.h>
#include "pseudo_simd.h"

#define TW 64                   /* the texture, TW x TW */
#define W 64
#define H 20

int main(void)
{
  static unsigned char texture[TW * TW], out[W], plain[W];
  static union { psimd_t align; short s[40]; } z, zplain;
  /* All in 16.16 fixed point: 65536 is one texel.
     One step to the right on the screen is 0.80 to the right and 0.30 down
     in the texture; one step down is the same turned by a right angle.  */
  const int ds = 52429, dt = 19661;
  int x, y, failed = 0;

  for (y = 0; y < TW; y++)
    for (x = 0; x < TW; x++) texture[y * TW + x] = (unsigned char) (((x >> 3) + (y >> 3)) & 1 ? '#' : (x & 7) == 0 || (y & 7) == 0 ? '+' : ' ');

  for (y = 0; y < H; y++) {
    const int s = (7 << 16) - y * dt, t = (1 << 16) + y * ds;         /* where this row starts in the texture */
    /* psimd_row does not check the borders of the texture: these numbers
       stay inside.  */
    psimd_row(out, W, texture, TW, s, t, ds, dt);
    psimd_row_plain(plain, W, texture, TW, s, t, ds, dt);
    fwrite(out, 1, W, stdout); putchar('\n');
    if (memcmp(out, plain, W)) failed = 1;
  }

  /* 40 depths, from 1000.0 down in steps of 12.5: 25 << 15 is 12.5 in 16.16.
     Both ends are positive, so the fast loop runs.  */
  psimd_slope(z.s, 40, 1000 << 16, -(25 << 15));
  psimd_slope_plain(zplain.s, 40, 1000 << 16, -(25 << 15));
  printf("z:");
  for (x = 0; x < 40; x += 3) printf(" %d", z.s[x]);
  putchar('\n');
  if (memcmp(z.s, zplain.s, sizeof z.s)) failed = 1;

  puts(failed ? "texture: FAILED" : "texture: ok");
  return failed;
}
