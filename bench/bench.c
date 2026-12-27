/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Milan Malich */
/* bench.c -- ns per number: the ordinary loop against the pseudo-SIMD one.

   Run it on the SGI.  On a PC the compiler uses real SIMD for the ordinary
   loops, and the numbers say nothing about MIPS.  The functions are called
   through volatile pointers with variables as arguments, so that the
   compiler cannot simplify the loop it is compared with.  (It once did: with
   a constant texture width it replaced the multiplication of the ordinary
   `row` by a shift, and pseudo-SIMD looked slower than it is.)

   Differences below 5 % mean nothing.  The same code linked to another
   address varies by that much; link with a few different paddings and take
   the median if it matters.  */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include "pseudo_simd.h"

#define N 4096                  /* numbers per call; they stay in the cache */

static double now(void) { struct timeval t; gettimeofday(&t, NULL); return t.tv_sec + t.tv_usec / 1e6; }

/* Runs `call`, which handles `units` numbers, 300 times and puts the ns for
   one number into `ns`.  Best of five, because everything that disturbs a
   measurement makes it longer, never shorter.  */
#define TIME(units, call) { double best = 1e9, t0; int r_, i_; \
  for (r_ = 0; r_ < 5; r_++) { t0 = now(); for (i_ = 0; i_ < 300; i_++) { call; } t0 = now() - t0; if (t0 < best) best = t0; } \
  ns = best * 1e9 / (300.0 * (units)); }

/* The union with a psimd_t puts the arrays at a multiple of 8.  */
static union { psimd_t align; unsigned char c[N + 64]; short s[N + 32]; } a, b, c, d;
static union { psimd_t align; short s[N + 32]; } zero;
static short change[2][N + 8];                  /* [0] small, nothing to limit; [1] large, limiting often */
static unsigned char texture[128 * 128];

/* Of each pair [0] is the ordinary loop and [1] the one with lanes.  */
static void (*volatile fade[2])(unsigned char *, int, int) = { psimd_fade_plain, psimd_fade };
static void (*volatile mix[2])(unsigned char *, const unsigned char *, const unsigned char *, int, int) = { psimd_mix_plain, psimd_mix };
static void (*volatile average[2])(unsigned char *, const unsigned char *, const unsigned char *, int) = { psimd_average_plain, psimd_average };
static void (*volatile blit[2])(unsigned char *, const unsigned char *, int) = { psimd_blit_key_plain, psimd_blit_key };
static void (*volatile add_short[2])(short *, const short *, int) = { psimd_add_short_plain, psimd_add_short };
static void (*volatile add_limited[2])(unsigned char *, const short *, int) = { psimd_add_limited_plain, psimd_add_limited };
static void (*volatile mix_audio[2])(short *, const short *, int, int, int) = { psimd_mix_audio_plain, psimd_mix_audio };
static unsigned int (*volatile sad[2])(const unsigned char *, const unsigned char *, int) = { psimd_sad_plain, psimd_sad };
static void (*volatile slope[2])(short *, int, int, int) = { psimd_slope_plain, psimd_slope };
static void (*volatile row[2])(unsigned char *, int, const unsigned char *, int, int, int, int, int) = { psimd_row_plain, psimd_row };
static void (*volatile hadamard[2])(short *) = { psimd_hadamard4x4_plain, psimd_hadamard4x4 };
static psimd_t sound_[2][N / 4], voice_[2][N / 4];      /* at multiples of 8 */
#define sound(q) ((short *) sound_[q])
#define voice(q) ((short *) voice_[q])                  /* [0] quiet, nothing to limit; [1] loud, limiting often */
static volatile int n = N, width = 128, t = 200, full = 256;        /* variables, as in a real program */
static volatile unsigned int sink;                      /* a result that is used cannot be left out */

static void line(const char *what, double plain, double fast)
{ printf("%-34s %8.1f %8.1f %7.2f\n", what, plain, fast, plain / fast); }

int main(void)
{
  double ns, r[2];
  int i, v;
  psimd_t seed = 88172645463325252ULL;

  /* Noise from a xorshift generator: the same data in every run.  */
  for (i = 0; i < N + 64; i++) {
    seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
    a.c[i] = (unsigned char) seed; b.c[i] = (unsigned char) (seed >> 8); c.c[i] = (unsigned char) (seed >> 16);
    d.c[i] = (unsigned char) ((seed >> 24) % 3 ? 0 : seed >> 32);     /* a sprite: two thirds transparent */
    if (i < N) { change[0][i] = (short) ((seed >> 40) % 31 - 15); change[1][i] = (short) ((seed >> 40) % 501 - 250); }
    if (i < N) for (v = 0; v < 2; v++) {
      const int size = v ? 60001 : 12001;                 /* -6000..6000 or -30000..30000 */
      sound(v)[i] = (short) ((int) ((seed >> 20) % size) - size / 2); voice(v)[i] = (short) ((int) ((seed >> 9) % size) - size / 2);
    }
  }
  for (i = 0; i < (int) sizeof texture; i++) texture[i] = (unsigned char) (i * 7);

  printf("%-34s %8s %8s %7s\n", "ns per number", "ordinary", "lanes", "speed");
  for (v = 0; v < 2; v++) { TIME(N, fade[v](a.c, n, t)); r[v] = ns; }
  line("fade", r[0], r[1]);
  for (v = 0; v < 2; v++) { TIME(N, mix[v](c.c, a.c, b.c, n, t)); r[v] = ns; }
  line("mix", r[0], r[1]);
  for (v = 0; v < 2; v++) { TIME(N, average[v](c.c, a.c, b.c, n)); r[v] = ns; }
  line("average", r[0], r[1]);
  for (v = 0; v < 2; v++) { TIME(N, blit[v](c.c, d.c, n)); r[v] = ns; }
  line("blit_key, 2/3 transparent", r[0], r[1]);
  for (v = 0; v < 2; v++) { TIME(N, blit[v](c.c, a.c, n)); r[v] = ns; }
  line("blit_key, nothing transparent", r[0], r[1]);
  memset(c.c, 0, sizeof c.c);
  for (v = 0; v < 2; v++) { TIME(N, add_short[v](c.s, zero.s, n)); r[v] = ns; }
  line("add_short", r[0], r[1]);
  for (i = 0; i < 2; i++) {
    for (v = 0; v < 2; v++) { TIME(N, (memset(c.c, 128, N), add_limited[v](c.c, change[i], n))); r[v] = ns; }
    line(i ? "add_limited, limiting often" : "add_limited, nothing to limit", r[0], r[1]);
  }
  for (i = 0; i < 2; i++) {                               /* the copy brings the buffer back to its first state */
    for (v = 0; v < 2; v++) { TIME(N, (memcpy(c.s, sound(i), 2 * N), mix_audio[v](c.s, voice(i), n, full, full))); r[v] = ns; }
    line(i ? "mix_audio, full volume, loud" : "mix_audio, full volume, quiet", r[0], r[1]);
    if (i == 0) {                                         /* a voice that begins at an odd place, as a sound effect may */
      for (v = 0; v < 2; v++) { TIME(N - 4, (memcpy(c.s, sound(i), 2 * N), mix_audio[v](c.s, voice(i) + 1, n - 4, full, full))); r[v] = ns; }
      line("the same, not at a multiple of 8", r[0], r[1]);
    }
    for (v = 0; v < 2; v++) { TIME(N, (memcpy(c.s, sound(i), 2 * N), mix_audio[v](c.s, voice(i), n, t, 128))); r[v] = ns; }
    line(i ? "mix_audio, two volumes, loud" : "mix_audio, two volumes, quiet", r[0], r[1]);
  }
  for (v = 0; v < 2; v++) { TIME(N, sink += sad[v](a.c, b.c, n)); r[v] = ns; }
  line("sad", r[0], r[1]);
  for (v = 0; v < 2; v++) { TIME(N, slope[v](c.s, n, 1 << 20, 3000)); r[v] = ns; }
  line("slope", r[0], r[1]);
  for (v = 0; v < 2; v++) { TIME(N, row[v](c.c, n, texture, width, 1 << 16, 1 << 16, 900, 700)); r[v] = ns; }
  line("row", r[0], r[1]);
  for (i = 0; i < 16; i++) a.s[i] = (short) (a.s[i] % 2048);            /* the transform takes -2047..2047 */
  for (v = 0; v < 2; v++) {
    TIME(16 * 64, { int j; for (j = 0; j < 64; j++) { memcpy(c.s + 16 * j, a.s, 32); hadamard[v](c.s + 16 * j); } });
    r[v] = ns;
  }
  line("hadamard4x4 (with a copy)", r[0], r[1]);
#if !defined(__mips)
  puts("not a MIPS processor: these times say nothing about one");
#endif
  return 0;
}
