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

/* ---- single operations ---------------------------------------------------
   Each pair does the same work on a row: [0] is the ordinary loop, with `int`
   for everything that is not in memory, and [1] the one with lanes.  The
   rows are at multiples of 8 and n is a multiple of 8, so that nothing but
   the operation is measured.  The data are noise: half of the sums go over
   the limit, and a comparison is a coin toss.  That is the worst case for an
   ordinary loop with jumps; most data are kinder to it.  */
typedef void row_t(void *dst, const void *x, const void *y, int count);
#define BYTES(name, expression) \
  static void name##_plain(void *dst, const void *x, const void *y, int count) \
  { unsigned char *d = (unsigned char *) dst; const unsigned char *p = (const unsigned char *) x, *q = (const unsigned char *) y; int j; \
    for (j = 0; j < count; j++) { int v = p[j], w = q[j]; d[j] = (unsigned char) (expression); } }
#define SHORTS(name, expression) \
  static void name##_plain(void *dst, const void *x, const void *y, int count) \
  { short *d = (short *) dst; const short *p = (const short *) x, *q = (const short *) y; int j; \
    for (j = 0; j < count; j++) { int v = p[j], w = q[j]; d[j] = (short) (expression); } }
#define LANES(name, bytes, expression) \
  static void name##_lanes(void *dst, const void *x, const void *y, int count) \
  { const psimd_k kk = *psimd_constants, *k = &kk; psimd_word *d = (psimd_word *) dst; int j; \
    const psimd_word *p = (const psimd_word *) x, *q = (const psimd_word *) y; \
    for (j = 0; j < count * (bytes) / 8; j++) { psimd_t v = p[j], w = q[j]; d[j] = (expression); } }
#define NEVER(w) (void) (w)
#define S8(x) ((signed char) (x))
BYTES(add_sat8, v + w > 255 ? 255 : v + w)                              LANES(add_sat8, 1, psimd_add_sat8(k, v, w))
BYTES(sub_sat8, v > w ? v - w : 0)                                      LANES(sub_sat8, 1, psimd_sub_sat8(k, v, w))
BYTES(add_sat8s, S8(v) + S8(w) > 127 ? 127 : S8(v) + S8(w) < -128 ? -128 : v + w)
                                                                        LANES(add_sat8s, 1, psimd_add_sat8_signed(k, v, w))
BYTES(avg8_up, (v + w + 1) >> 1)                                        LANES(avg8_up, 1, psimd_avg8_up(k, v, w))
BYTES(max8, v > w ? v : w)                                              LANES(max8, 1, psimd_max8(k, v, w))
BYTES(absdiff8, v > w ? v - w : w - v)                                  LANES(absdiff8, 1, psimd_absdiff8(k, v, w))
BYTES(ge8, v >= w ? 255 : 0)                                            LANES(ge8, 1, psimd_mask8(psimd_ge8(k, v, w)))
BYTES(three, (3 * v + w + 2) >> 2)                                      LANES(three, 1, psimd_avg8_3to1(k, v, w, PSIMD_ALL8(2)))
BYTES(shr8s, (NEVER(w), S8(v) >> 3))                                    LANES(shr8s, 1, (NEVER(w), psimd_shr8_signed(k, v, 3)))
SHORTS(sub_sat, v - w > 32767 ? 32767 : v - w < -32768 ? -32768 : v - w) LANES(sub_sat, 2, psimd_sub_sat(k, v, w))
SHORTS(max16, v > w ? v : w)                                            LANES(max16, 2, psimd_max16(k, v, w))
SHORTS(swap16, (NEVER(w), (v >> 8 & 0xFF) | v << 8))                    LANES(swap16, 2, (NEVER(w), psimd_swap_bytes16(k, v)))

/* Two rows of twice the length become one: four bytes into one.  Here only
   the average itself; the bytes come from four rows.  */
static void four_plain(void *dst, const void *x, const void *y, int count)
{
  unsigned char *d = (unsigned char *) dst; const unsigned char *p = (const unsigned char *) x, *q = (const unsigned char *) y; int j;
  for (j = 0; j < count / 2; j++) d[j] = (unsigned char) ((p[j] + p[j + N / 2] + q[j] + q[j + N / 2] + 2) >> 2);
}
static void four_lanes(void *dst, const void *x, const void *y, int count)
{
  const psimd_k kk = *psimd_constants, *k = &kk; int j;
  psimd_word *d = (psimd_word *) dst; const psimd_word *p = (const psimd_word *) x, *q = (const psimd_word *) y;
  for (j = 0; j < count / 16; j++) d[j] = psimd_avg8_of4(k, p[j], p[j + N / 16], q[j], q[j + N / 16]);
}
/* Two pictures mixed with an alpha of 77 / 255.  */
static void alpha_plain(void *dst, const void *x, const void *y, int count)
{
  unsigned char *d = (unsigned char *) dst; const unsigned char *p = (const unsigned char *) x, *q = (const unsigned char *) y; int j;
  const int alpha = full - 179;
  for (j = 0; j < count; j++) d[j] = (unsigned char) ((p[j] * alpha + q[j] * (255 - alpha) + 127) / 255);
}
static void alpha_lanes(void *dst, const void *x, const void *y, int count)
{
  const psimd_k kk = *psimd_constants, *k = &kk; int j;
  psimd_word *d = (psimd_word *) dst; const psimd_word *p = (const psimd_word *) x, *q = (const psimd_word *) y;
  const psimd_t alpha = (psimd_t) (full - 179), rest = 255 - alpha;
  for (j = 0; j < count / 8; j++) {
    psimd_t v = p[j], w = q[j];
    d[j] = psimd_join_bytes(psimd_div255(k, psimd_even_bytes(k, v) * alpha + psimd_even_bytes(k, w) * rest),
                            psimd_div255(k, psimd_odd_bytes(k, v) * alpha + psimd_odd_bytes(k, w) * rest));
  }
}
/* Red, green and blue from three rows to pixels of 24 bits.  */
static unsigned char rgb[3 * N + 8];
static void rgb_plain(void *dst, const void *x, const void *y, int count)
{
  unsigned char *d = rgb; const unsigned char *p = (const unsigned char *) x, *q = (const unsigned char *) y, *o = (const unsigned char *) dst; int j;
  for (j = 0; j < count; j++, d += 3) { d[0] = p[j]; d[1] = q[j]; d[2] = o[j]; }
}
static void rgb_lanes(void *dst, const void *x, const void *y, int count)
{
  const psimd_k kk = *psimd_constants, *k = &kk; int j;
  unsigned char *d = rgb; const unsigned char *p = (const unsigned char *) x, *q = (const unsigned char *) y, *o = (const unsigned char *) dst;
  for (j = 0; j < count; j += 8, d += 24) {
    psimd_t r = psimd_load_first_up(p + j), g = psimd_load_first_up(q + j), b8 = psimd_load_first_up(o + j);
    psimd_store_rgb24_any(k, d, psimd_odd_bytes(k, r), psimd_odd_bytes(k, g), psimd_odd_bytes(k, b8),
                          psimd_even_bytes(k, r), psimd_even_bytes(k, g), psimd_even_bytes(k, b8));
  }
}

/* units: numbers that are written; part: which part of n the loops get as their count.  */
static const struct { const char *name; row_t *loop[2]; int units, part; } operation[] = {
  { "add_sat8", { add_sat8_plain, add_sat8_lanes }, N, 1 }, { "sub_sat8", { sub_sat8_plain, sub_sat8_lanes }, N, 1 },
  { "add_sat8_signed", { add_sat8s_plain, add_sat8s_lanes }, N, 1 }, { "avg8_up", { avg8_up_plain, avg8_up_lanes }, N, 1 },
  { "avg8_of4", { four_plain, four_lanes }, N / 2, 1 }, { "avg8_3to1", { three_plain, three_lanes }, N, 1 },
  { "max8", { max8_plain, max8_lanes }, N, 1 }, { "absdiff8", { absdiff8_plain, absdiff8_lanes }, N, 1 },
  { "ge8 and mask8", { ge8_plain, ge8_lanes }, N, 1 }, { "shr8_signed", { shr8s_plain, shr8s_lanes }, N, 1 },
  { "sub_sat", { sub_sat_plain, sub_sat_lanes }, N / 2, 2 }, { "max16", { max16_plain, max16_lanes }, N / 2, 2 },
  { "swap_bytes16", { swap16_plain, swap16_lanes }, N / 2, 2 }, { "div255, mixing two pictures", { alpha_plain, alpha_lanes }, N, 1 },
  { "store_rgb24, for one pixel", { rgb_plain, rgb_lanes }, N, 1 }
};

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
  puts("");
  for (i = 0; i < (int) (sizeof operation / sizeof operation[0]); i++) {
    row_t *volatile loop;
    memcpy(c.c, d.c, sizeof c.c);
    for (v = 0; v < 2; v++) {
      loop = operation[i].loop[v];
      TIME(operation[i].units, loop(c.c, a.c, b.c, n / operation[i].part)); r[v] = ns;
    }
    line(operation[i].name, r[0], r[1]);
  }
#if !defined(__mips)
  puts("not a MIPS processor: these times say nothing about one");
#endif
  return 0;
}
