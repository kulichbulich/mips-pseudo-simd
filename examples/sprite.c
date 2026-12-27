/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Milan Malich */
/* sprite.c -- drawing a sprite whose colour 0 is transparent.

   The ordinary loop decides for every pixel with a jump.  Here a mask is
   made of the eight source bytes at once (0xFF where a byte is not 0), and
   the mask chooses between sprite and background without a jump.  Runs of
   eight transparent pixels cost one load and one test.  */
#include <stdio.h>
#include <string.h>
#include "pseudo_simd.h"

#define W 48
#define H 12
#define SW 20
#define SH 7

/* A blank in the drawing is a transparent pixel.  */
static const char *const ship[SH] = {
  "        /\\          ",
  "       /  \\         ",
  "  /\\  / () \\  /\\    ",
  " /  \\/______\\/  \\   ",
  "/____/|    |\\____\\  ",
  "     \\|____|/       ",
  "      ^^  ^^        ",
};

int main(void)
{
  static unsigned char screen[H][W], plain[H][W], sprite[SH][SW];
  int x, y, failed = 0;

  /* The background, twice: one for the routine, one for the ordinary loop.  */
  for (y = 0; y < H; y++)
    for (x = 0; x < W; x++) screen[y][x] = plain[y][x] = (unsigned char) ((x + 2 * y) % 6 ? '.' : ':');
  for (y = 0; y < SH; y++)
    for (x = 0; x < SW; x++) sprite[y][x] = (unsigned char) (ship[y][x] == ' ' ? 0 : ship[y][x]);   /* 0 is transparent */

  /* Twice, at addresses that are not multiples of 8.  One call for each row
     of the sprite: 20 pixels are two rounds of eight and four single ones.  */
  for (y = 0; y < SH; y++) {
    psimd_blit_key(&screen[y + 1][3], sprite[y], SW);
    psimd_blit_key(&screen[y + 4][25], sprite[y], SW);
    psimd_blit_key_plain(&plain[y + 1][3], sprite[y], SW);
    psimd_blit_key_plain(&plain[y + 4][25], sprite[y], SW);
  }
  for (y = 0; y < H; y++) { fwrite(screen[y], 1, W, stdout); putchar('\n'); }
  if (memcmp(screen, plain, sizeof screen)) failed = 1;

  /* The mask by itself, for one register: ff where the byte is not 0.  */
  {
    const psimd_k kk = *psimd_constants, *k = &kk;
    const psimd_t s = 0x0041000000FF0100ULL;
    printf("source bytes  %016llx\nmask          %016llx\n", s, psimd_nonzero8(k, s));
    if (psimd_nonzero8(k, s) != 0x00FF000000FFFF00ULL) failed = 1;
  }

  puts(failed ? "sprite: FAILED" : "sprite: ok");
  return failed;
}
