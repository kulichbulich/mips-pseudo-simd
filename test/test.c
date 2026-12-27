/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Milan Malich */
/* test.c -- every operation and every routine against plain C.

     ./test [rounds]     each line has to end in "0 wrong"; exit status 0

   Run it on the PC and again on the SGI: the PC checks neither the byte
   order nor the compiler.

   How it works: the same numbers go through the function with lanes and
   through plain C, one number at a time, and the results have to be equal,
   not similar.  The first rounds take the ends of the allowed ranges, where
   lanes overflow first, then numbers around 0, where signs go wrong, then
   random ones.  The routines run on buffers with all lengths and addresses,
   and the bytes around the row are compared as well.  */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pseudo_simd.h"

/* A xorshift generator: the same numbers on every machine, so that an error
   on the SGI can be repeated on the PC.  */
static psimd_t seed = 88172645463325252ULL;
static psimd_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
/* lo..hi, both included.  */
static int range(int lo, int hi) { return lo + (int) (rnd() % (psimd_t) ((long long) hi - lo + 1)); }

static int bad;
static void report(const char *name, int wrong) { printf("%-16s %d wrong\n", name, wrong); bad += wrong; }

/* ---- operations on four 16-bit lanes ------------------------------------ */

enum { SUM, SEP };              /* how the result is read: psimd_get4 or psimd_lane4 */
typedef psimd_t op_t(const psimd_k *, psimd_t, psimd_t);
typedef int plain_t(int, int);

/* The functions take different arguments; these wrappers give all of them the
   same shape, W1 for one operand and W2 for two.  The p_ functions below are
   the same calculations for one number in plain C.  */
#define W1(name) static psimd_t w_##name(const psimd_k *k, psimd_t a, psimd_t b) { (void) b; return psimd_##name(k, a); }
#define W2(name) static psimd_t w_##name(const psimd_k *k, psimd_t a, psimd_t b) { return psimd_##name(k, a, b); }
W1(positive) W1(limit) W1(limit511) W1(abs) W1(mask15)
W2(max) W2(min) W2(ge) W2(ne) W2(avg)
static psimd_t w_shr3(const psimd_k *k, psimd_t a, psimd_t b) { (void) b; return psimd_shr(k, a, 3); }
static psimd_t w_shr9(const psimd_k *k, psimd_t a, psimd_t b) { (void) b; return psimd_shr(k, a, 9); }
static psimd_t w_scale362(const psimd_k *k, psimd_t a, psimd_t b) { (void) b; return psimd_scale(k, a, 362); }
static psimd_t w_scale_m77(const psimd_k *k, psimd_t a, psimd_t b) { (void) b; return psimd_scale(k, a, -77); }
static psimd_t w_scale200(const psimd_k *k, psimd_t a, psimd_t b) { (void) b; return psimd_scale(k, a, 200); }
#define WF(name, c) static psimd_t w_fraction_##name(const psimd_k *k, psimd_t a, psimd_t b) { (void) b; return psimd_fraction(k, a, c); } \
  static int p_fraction_##name(int a, int b) { (void) b; return (a * (c)) >> 8; }
WF(106, 106) WF(1, 1) WF(255, 255) WF(256, 256) WF(m39, -39) WF(m255, -255) WF(m256, -256) WF(0, 0)
/* The middle of psimd_fraction alone, for numbers 0..65535.  */
#define WD(c) static psimd_t w_down_##c(const psimd_k *k, psimd_t a, psimd_t b) { (void) b; return psimd_fraction_down(k, a, c); } \
  static int p_down_##c(int a, int b) { (void) b; return (a * (c)) >> 8; } \
  static psimd_t w_up_##c(const psimd_k *k, psimd_t a, psimd_t b) { (void) b; return psimd_fraction_up(k, a, c); } \
  static int p_up_##c(int a, int b) { (void) b; return (a * (c) + 255) >> 8; }
WD(0) WD(1) WD(21) WD(39) WD(99) WD(106) WD(255) WD(256)
/* A whole number and a fraction: the constants of an inverse DCT.  */
static psimd_t w_whole362(const psimd_k *k, psimd_t a, psimd_t b) { (void) b; return a + psimd_fraction(k, a, 106); }
static psimd_t w_whole473(const psimd_k *k, psimd_t a, psimd_t b) { (void) b; return (a << 1) + psimd_fraction(k, a, -39); }
static psimd_t w_whole669(const psimd_k *k, psimd_t a, psimd_t b) { (void) b; return psimd_mul(a, 3) + psimd_fraction(k, a, -99); }
static psimd_t w_whole_m669(const psimd_k *k, psimd_t a, psimd_t b) { (void) b; return psimd_fraction(k, a, 99) - psimd_mul(a, 3); }
static int p_whole473(int a, int b) { (void) b; return (a * 473) >> 8; }
static int p_whole669(int a, int b) { (void) b; return (a * 669) >> 8; }
static int p_whole_m669(int a, int b) { (void) b; return (a * -669) >> 8; }
static psimd_t w_add(const psimd_k *k, psimd_t a, psimd_t b) { (void) k; return a + b; }
static psimd_t w_sub(const psimd_k *k, psimd_t a, psimd_t b) { (void) k; return a - b; }
static psimd_t w_shl2(const psimd_k *k, psimd_t a, psimd_t b) { (void) k; (void) b; return a << 2; }
static psimd_t w_mul_m5(const psimd_k *k, psimd_t a, psimd_t b) { (void) k; (void) b; return psimd_mul(a, -5); }
/* Choosing moves bits: it needs separate lanes, so the bias goes on first.  */
static psimd_t w_select(const psimd_k *k, psimd_t a, psimd_t b)
{ return psimd_select(psimd_mask(psimd_ge(k, a, b)), a + k->bias, b + k->bias) - k->bias; }

/* Works on numbers as they are in memory: there and back again.  */
static psimd_t w_add_sat(const psimd_k *k, psimd_t a, psimd_t b)
{ return psimd_from_memory(k, psimd_add_sat(k, psimd_to_memory(k, a), psimd_to_memory(k, b))); }

static int p_positive(int a, int b) { (void) b; return a > 0 ? a : 0; }
static int p_limit(int a, int b) { (void) b; return a < 0 ? 0 : a > 255 ? 255 : a; }
static int p_abs(int a, int b) { (void) b; return a < 0 ? -a : a; }
static int p_mask15(int a, int b) { (void) b; return a & 0x8000 ? 0xFFFF : 0; }
static int p_max(int a, int b) { return a > b ? a : b; }
static int p_min(int a, int b) { return a < b ? a : b; }
static int p_ge(int a, int b) { return a >= b; }
static int p_ne(int a, int b) { return a != b; }
static int p_avg(int a, int b) { return (a + b) >> 1; }
static int p_shr3(int a, int b) { (void) b; return a >> 3; }
static int p_shr9(int a, int b) { (void) b; return a >> 9; }
static int p_scale362(int a, int b) { (void) b; return (a * 362) >> 8; }
static int p_scale_m77(int a, int b) { (void) b; return (a * -77) >> 8; }
static int p_scale200(int a, int b) { (void) b; return (a * 200) >> 8; }
static int p_add(int a, int b) { return a + b; }
static int p_add_sat(int a, int b) { return a + b < -32768 ? -32768 : a + b > 32767 ? 32767 : a + b; }
static int p_sub(int a, int b) { return a - b; }
static int p_shl2(int a, int b) { (void) b; return a * 4; }
static int p_mul_m5(int a, int b) { (void) b; return a * -5; }

/* a from lo..hi and b from blo..bhi in each lane; the first rounds take the
   ends of the ranges in all sixteen combinations.  */
static void lanes(const char *name, op_t *op, plain_t *plain, int lo, int hi, int blo, int bhi, int out, int N)
{
  const psimd_k kk = *psimd_constants, *k = &kk;
  int i, j, wrong = 0, x[4], y[4];
  for (i = 0; i < N; i++) {
    psimd_t r;
    for (j = 0; j < 4; j++) {
      x[j] = range(lo, hi); y[j] = range(blo, bhi);
      if (i < 16) { x[j] = i & (1 << j) ? hi : lo; y[j] = i & (8 >> j) ? bhi : blo; }
      else if (i < 64) {                                /* numbers around 0 */
        int v = range(-2, 2), w = range(-2, 2);
        x[j] = v < lo ? lo : v > hi ? hi : v; y[j] = w < blo ? blo : w > bhi ? bhi : w;
      }
    }
    r = op(k, psimd_set4(x[0], x[1], x[2], x[3]), psimd_set4(y[0], y[1], y[2], y[3]));
    for (j = 0; j < 4; j++)
      if ((out == SUM ? psimd_get4(r, j) : (int) psimd_lane4(r, j)) != plain(x[j], y[j])) { wrong++; break; }
  }
  report(name, wrong);
}

/* The ranges are the widest for which the result still fits into a lane: a
   sum of two numbers from -16384..16383, five times 6553, and so on.  */
static void operations(int N)
{
  const psimd_k kk = *psimd_constants, *k = &kk;
  int i, j, wrong;

  lanes("add", w_add, p_add, -16384, 16383, -16384, 16383, SUM, N);
  lanes("subtract", w_sub, p_sub, -16384, 16383, -16384, 16383, SUM, N);
  lanes("shift left 2", w_shl2, p_shl2, -8192, 8191, 0, 0, SUM, N);
  lanes("multiply by -5", w_mul_m5, p_mul_m5, -6553, 6553, 0, 0, SUM, N);
  lanes("shift right 3", w_shr3, p_shr3, -32768, 32767, 0, 0, SUM, N);
  lanes("shift right 9", w_shr9, p_shr9, -32768, 32767, 0, 0, SUM, N);
  lanes("positive", w_positive, p_positive, -32768, 32767, 0, 0, SEP, N);
  lanes("limit", w_limit, p_limit, -32768, 32767, 0, 0, SEP, N);
  lanes("limit, small", w_limit, p_limit, -300, 600, 0, 0, SEP, N);
  lanes("limit511", w_limit511, p_limit, -32768, 511, 0, 0, SEP, N);
  lanes("max", w_max, p_max, -16384, 16383, -16384, 16383, SUM, N);
  lanes("min", w_min, p_min, -16384, 16383, -16384, 16383, SUM, N);
  lanes("abs", w_abs, p_abs, -32768, 32767, 0, 0, SEP, N);
  lanes("scale 362/256", w_scale362, p_scale362, -23170, 23170, 0, 0, SUM, N);
  lanes("scale -77/256", w_scale_m77, p_scale_m77, -32768, 32767, 0, 0, SUM, N);
  lanes("scale 200/256", w_scale200, p_scale200, -32768, 32767, 0, 0, SUM, N);
  lanes("fraction 106", w_fraction_106, p_fraction_106, -32768, 32767, 0, 0, SUM, N);
  lanes("fraction 1", w_fraction_1, p_fraction_1, -32768, 32767, 0, 0, SUM, N);
  lanes("fraction 0", w_fraction_0, p_fraction_0, -32768, 32767, 0, 0, SUM, N);
  lanes("fraction 255", w_fraction_255, p_fraction_255, -32768, 32767, 0, 0, SUM, N);
  lanes("fraction 256", w_fraction_256, p_fraction_256, -32768, 32767, 0, 0, SUM, N);
  lanes("fraction -39", w_fraction_m39, p_fraction_m39, -32768, 32767, 0, 0, SUM, N);
  lanes("fraction -255", w_fraction_m255, p_fraction_m255, -32768, 32767, 0, 0, SUM, N);
  lanes("fraction -256", w_fraction_m256, p_fraction_m256, -32767, 32767, 0, 0, SUM, N);
#define LD(c) lanes("down " #c "/256", w_down_##c, p_down_##c, 0, 65535, 0, 0, SEP, N); \
  lanes("up " #c "/256", w_up_##c, p_up_##c, 0, 65535, 0, 0, SEP, N);
  LD(0) LD(1) LD(21) LD(39) LD(99) LD(106) LD(255) LD(256)
  for (wrong = 0, i = 0; i < 257 * 64; i++) {             /* times: every constant, so every way of writing it */
    int c = i % 257, x[4];
    psimd_t r;
    for (j = 0; j < 4; j++) x[j] = i < 257 ? 255 : i < 514 ? j : range(0, 255);
    r = psimd_times(psimd_set4(x[0], x[1], x[2], x[3]), c);
    for (j = 0; j < 4; j++)
      if ((int) psimd_lane4(r, j) != x[j] * c) { wrong++; break; }
  }
  report("times 0..256", wrong);
  for (wrong = 0, i = 0; i < N / 4 + 100; i++) {          /* times: any register, as one 64-bit number */
    psimd_t x = rnd() << 32 ^ rnd();
    if (psimd_times(x, 3) != x * 3 || psimd_times(x, 39) != x * 39 || psimd_times(x, 99) != x * 99
        || psimd_times(x, 106) != x * 106 || psimd_times(x, 224) != x * 224 || psimd_times(x, 256) != x * 256) wrong++;
  }
  report("times, 64 bits", wrong);
  lanes("1 + 106/256", w_whole362, p_scale362, -23170, 23170, 0, 0, SUM, N);
  lanes("2 - 39/256", w_whole473, p_whole473, -17734, 17734, 0, 0, SUM, N);
  lanes("3 - 99/256", w_whole669, p_whole669, -10922, 10922, 0, 0, SUM, N);
  lanes("99/256 - 3", w_whole_m669, p_whole_m669, -10922, 10922, 0, 0, SUM, N);
  lanes("add_sat", w_add_sat, p_add_sat, -32768, 32767, -32768, 32767, SUM, N);
  lanes("add_sat, near", w_add_sat, p_add_sat, 32700, 32767, -70, 70, SUM, N);
  lanes("average", w_avg, p_avg, 0, 65535, 0, 65535, SEP, N);
  lanes("a >= b", w_ge, p_ge, -16384, 16383, -16384, 16383, SEP, N);
  lanes("a >= b, near", w_ge, p_ge, -3, 3, -3, 3, SEP, N);
  lanes("a != b", w_ne, p_ne, 0, 65535, 0, 65535, SEP, N);
  lanes("a != b, near", w_ne, p_ne, 0, 2, 0, 2, SEP, N);
  lanes("mask15", w_mask15, p_mask15, 0, 65535, 0, 0, SEP, N);
  lanes("select", w_select, p_max, -16384, 16383, -16384, 16383, SUM, N);

  for (wrong = 0, i = 0; i < N; i++) {                    /* scale2: a factor for each pair of lanes */
    int x[4], c[2];
    psimd_t s;
    for (j = 0; j < 4; j++) x[j] = i < 64 ? (i >> j & 1 ? 32767 : -32768) : range(-32768, 32767);
    for (j = 0; j < 2; j++) c[j] = i < 64 ? 256 * (i >> (4 + j) & 1) : range(0, 256);
    s = psimd_scale2(k, psimd_set4(x[0], x[1], x[2], x[3]), c[1], c[0]);
    for (j = 0; j < 4; j++) if (psimd_get4(s, j) != (x[j] * c[j & 1]) >> 8) { wrong++; break; }
  }
  report("scale2", wrong);

  /* memory <-> sum form, through real memory */
  for (wrong = 0, i = 0; i < N; i++) {
    union { psimd_t v; short s[4]; } m, o;
    psimd_t s;
    for (j = 0; j < 4; j++) m.s[j] = (short) range(-32768, 32767);
    s = psimd_from_memory(k, m.v);
    o.v = psimd_to_memory(k, s);
    for (j = 0; j < 4; j++)
      if (psimd_get4(s, PSIMD_BIG_ENDIAN ? 3 - j : j) != m.s[j] || o.s[j] != m.s[j]) { wrong++; break; }
  }
  report("memory forms", wrong);

  for (wrong = 0, i = 0; i < N; i++) {                    /* same4, ramp4 */
    int a = range(-8000, 8000), d = range(-8000, 8000);
    psimd_t s = psimd_same4(a), r = psimd_ramp4(a, d);
    for (j = 0; j < 4; j++) if (psimd_get4(s, j) != a || psimd_get4(r, j) != a + j * d) { wrong++; break; }
  }
  report("same4, ramp4", wrong);

  for (wrong = 0, i = 0; i < N; i++) {                    /* total */
    int x[4], sum = 0;
    for (j = 0; j < 4; j++) { x[j] = i < 2 ? (i ? 16383 : 0) : range(0, 16383); sum += x[j]; }
    if (i == 2) { x[0] = 65535; x[1] = x[2] = x[3] = 0; sum = 65535; }
    if (psimd_total(psimd_set4(x[0], x[1], x[2], x[3])) != (unsigned int) sum) wrong++;
  }
  report("total", wrong);

  for (wrong = 0, i = 0; i < N; i++) {                    /* transpose, on registers */
    psimd_t r[4], t[4];
    for (j = 0; j < 4; j++) t[j] = r[j] = rnd();
    psimd_transpose(k, &t[0], &t[1], &t[2], &t[3]);
    for (j = 0; j < 16; j++)        /* row j / 4, column j % 4; column 0 is lane 3 */
      if (psimd_lane4(t[j % 4], 3 - j / 4) != psimd_lane4(r[j / 4], 3 - j % 4)) { wrong++; break; }
  }
  report("transpose", wrong);

  for (wrong = 0, i = 0; i < N; i++) {                    /* bytes <-> lanes, even and odd bytes */
    unsigned int w = (unsigned int) rnd();
    psimd_t x = psimd_bytes_to_lanes(k, w), e, o, y = rnd();
    for (j = 0; j < 4; j++) if (psimd_lane4(x, j) != ((w >> (8 * j)) & 0xFF)) break;
    e = psimd_even_bytes(k, y); o = psimd_odd_bytes(k, y);
    if (j < 4 || psimd_lanes_to_bytes(k, x) != w || psimd_join_bytes(e, o) != y) wrong++;
    for (j = 0; j < 4; j++)
      if (psimd_lane4(e, j) != ((y >> (16 * j)) & 0xFF) || psimd_lane4(o, j) != ((y >> (16 * j + 8)) & 0xFF)) { wrong++; break; }
  }
  report("bytes and lanes", wrong);

  for (wrong = 0, i = 0; i < N; i++) {                    /* pixels times t, mixing, rgb */
    int a[4], b[4], c[4], t = i < 2 ? 256 * i : range(0, 256);
    psimd_t x, y, z, m, f, p31, p20;
    for (j = 0; j < 4; j++) { a[j] = i < 4 ? 255 * (i & 1) : range(0, 255); b[j] = i < 4 ? 255 * (i >> 1) : range(0, 255); c[j] = range(0, 255); }
    x = psimd_set4(a[0], a[1], a[2], a[3]); y = psimd_set4(b[0], b[1], b[2], b[3]); z = psimd_set4(c[0], c[1], c[2], c[3]);
    f = psimd_scale_pixels(k, x, t); m = psimd_mix_pixels(k, x, y, t);
    psimd_join_rgb(k, x, y, z, &p31, &p20);
    for (j = 0; j < 4; j++) {
      unsigned int pixel = (unsigned int) ((j & 1 ? p31 : p20) >> (j & 2 ? 32 : 0));
      if (psimd_lane4(f, j) != (unsigned int) (a[j] * t >> 8) || psimd_lane4(m, j) != (unsigned int) ((a[j] * t + b[j] * (256 - t)) >> 8)
          || pixel != (unsigned int) (c[j] << 16 | b[j] << 8 | a[j])) { wrong++; break; }
    }
  }
  report("pixels", wrong);

  for (wrong = 0, i = 0; i < N; i++) {                    /* eight lanes of 8 bits */
    psimd_t a = rnd(), b = rnd(), s, v, z, z0, f, e;
    if (i & 1) a &= rnd() & rnd();                        /* many zero bytes */
    if (i & 2) a |= rnd() | rnd();                        /* many bytes 255, or near it */
    if (i & 4) b ^= (a ^ b) & psimd_nonzero8(k, rnd() & rnd() & rnd());   /* many equal bytes, or nearly equal ones */
    if (i < 4) { a = i & 1 ? ~0ULL : 0; b = i & 2 ? ~0ULL : 0; }
    s = psimd_add8(k, a, b); v = psimd_avg8(k, a, b); z = psimd_nonzero8(k, a);
    z0 = psimd_zero8(k, a); f = psimd_full8(k, a); e = psimd_equal8(k, a, b);
    for (j = 0; j < 8; j++) {
      unsigned int x = (unsigned int) (a >> (8 * j)) & 0xFF, y = (unsigned int) (b >> (8 * j)) & 0xFF;
      if (((s >> (8 * j)) & 0xFF) != ((x + y) & 0xFF) || ((v >> (8 * j)) & 0xFF) != ((x + y) >> 1)
          || ((z >> (8 * j)) & 0xFF) != (x ? 0xFFu : 0u) || ((z0 >> (8 * j)) & 0xFF) != (x ? 0u : 0x80u)
          || ((f >> (8 * j)) & 0xFF) != (x == 255 ? 0x80u : 0u) || ((e >> (8 * j)) & 0xFF) != (x == y ? 0x80u : 0u)) { wrong++; break; }
    }
  }
  report("8-bit lanes", wrong);

  for (wrong = 0, i = 0; i < N; i++) {                    /* the first byte at the upper end, from every address */
    static union { psimd_t align; unsigned char c[24]; } m;
    psimd_t x = 0, y;
    int at = i % 9;
    for (j = 0; j < 24; j++) m.c[j] = (unsigned char) rnd();
    for (j = 0; j < 8; j++) x = x << 8 | m.c[at + j];
    y = psimd_load_first_up(m.c + at);
    PSIMD_WILL_WRITE(m.c + at);                           /* changes nothing that can be seen */
#ifdef __sgi
    if (psimd_prefetch_helps())                           /* only a processor that has the instruction may run it */
#endif
      psimd_will_write(m.c + at);
    if (y != x || (PSIMD_BIG_ENDIAN && y != PSIMD_LOAD_ANY(m.c + at)) || psimd_load_first_up(m.c + at) != x) wrong++;
  }
  report("first byte up", wrong);

  for (wrong = 0, i = 0; i < N; i++) {                    /* two lanes of 32 bits */
    int y = range(0, 0x7FFFFFFF), z = range(0, 0x7FFFFFFF);
    int x = range(-(y < z ? y : z), 0x7FFFFFFF - (y > z ? y : z));  /* both sums stay 0..2^31-1 */
    psimd_t p = psimd_pair((unsigned int) y, (unsigned int) z), q;
    q = p + psimd_same2(x);
    if ((unsigned int) (q >> 32) != (unsigned int) (y + x) || (unsigned int) q != (unsigned int) (z + x)) wrong++;
  }
  report("32-bit lanes", wrong);
}

/* ---- numbers as they are in memory, without any limit ------------------- */

/* Every function against plain C for one lane.  w is the width, 8 or 16; the
   numbers come in without a sign, and sx gives them theirs.  */
static int sx(int x, int w) { return x >> (w - 1) & 1 ? x - (1 << w) : x; }
static int between(int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; }
static int m_add(int a, int b, int w) { (void) w; return a + b; }
static int m_sub(int a, int b, int w) { (void) w; return a - b; }
static int m_add_sat(int a, int b, int w) { return between(a + b, 0, (1 << w) - 1); }
static int m_sub_sat(int a, int b, int w) { return between(a - b, 0, (1 << w) - 1); }
static int m_add_sat_s(int a, int b, int w) { return between(sx(a, w) + sx(b, w), -(1 << (w - 1)), (1 << (w - 1)) - 1); }
static int m_sub_sat_s(int a, int b, int w) { return between(sx(a, w) - sx(b, w), -(1 << (w - 1)), (1 << (w - 1)) - 1); }
static int m_avg_up(int a, int b, int w) { (void) w; return (a + b + 1) >> 1; }
static int m_ge(int a, int b, int w) { return a >= b ? 1 << (w - 1) : 0; }
static int m_ge_s(int a, int b, int w) { return sx(a, w) >= sx(b, w) ? 1 << (w - 1) : 0; }
static int m_max(int a, int b, int w) { (void) w; return a > b ? a : b; }
static int m_min(int a, int b, int w) { (void) w; return a < b ? a : b; }
static int m_max_s(int a, int b, int w) { return sx(a, w) > sx(b, w) ? a : b; }
static int m_min_s(int a, int b, int w) { return sx(a, w) < sx(b, w) ? a : b; }
static int m_absdiff(int a, int b, int w) { (void) w; return a > b ? a - b : b - a; }

static int differs(psimd_t got, psimd_t a, psimd_t b, int w, int (*plain)(int, int, int))
{
  const psimd_t m = ((psimd_t) 1 << w) - 1;
  int i;
  for (i = 0; i < 64; i += w)
    if ((got >> i & m) != ((psimd_t) (long long) plain((int) (a >> i & m), (int) (b >> i & m), w) & m)) return 1;
  return 0;
}

/* Bytes: all 65536 pairs.  Each of the eight bytes goes through all of them
   on its own, so every pair comes to every place, beside other ones.  */
static void bytes(const char *name, op_t *op, int (*plain)(int, int, int))
{
  const psimd_k kk = *psimd_constants;
  int i, j, wrong = 0;
  for (i = 0; i < 65536; i++) {
    psimd_t a = 0, b = 0;
    for (j = 0; j < 8; j++) { int pair = (i * (2 * j + 1) + 8191 * j) & 0xFFFF; a = a << 8 | pair >> 8; b = b << 8 | (pair & 0xFF); }
    wrong += differs(op(&kk, a, b), a, b, 8, plain);
  }
  report(name, wrong);
}

/* 16 bits: the ends of the ranges in all pairs, then random numbers, half of
   them close to each other.  */
static void words(const char *name, op_t *op, int (*plain)(int, int, int), int N)
{
  static const int edge[16] = { 0, 1, 2, 0x7F, 0x80, 0xFF, 0x100, 0x7FFD, 0x7FFE, 0x7FFF, 0x8000, 0x8001, 0x8002, 0xFF00, 0xFFFE, 0xFFFF };
  const psimd_k kk = *psimd_constants;
  int i, j, wrong = 0;
  for (i = 0; i < 1024 + N; i++) {
    psimd_t a = rnd(), b = i & 1 ? rnd() : a ^ (rnd() & rnd() & PSIMD_ALL4(3) << (i / 2 % 14));
    if (i < 1024)
      for (a = b = 0, j = 0; j < 4; j++) { int pair = (i * (2 * j + 1) + 83 * j) & 255; a = a << 16 | edge[pair >> 4]; b = b << 16 | edge[pair & 15]; }
    wrong += differs(op(&kk, a, b), a, b, 16, plain);
  }
  report(name, wrong);
}

static void full_lanes(int N)
{
  const psimd_k kk = *psimd_constants, *k = &kk;
  int i, j, n, wrong;

  bytes("add8", psimd_add8, m_add);
  bytes("sub8", psimd_sub8, m_sub);
  bytes("add_sat8", psimd_add_sat8, m_add_sat);
  bytes("sub_sat8", psimd_sub_sat8, m_sub_sat);
  bytes("add_sat8_signed", psimd_add_sat8_signed, m_add_sat_s);
  bytes("sub_sat8_signed", psimd_sub_sat8_signed, m_sub_sat_s);
  bytes("avg8_up", psimd_avg8_up, m_avg_up);
  bytes("ge8", psimd_ge8, m_ge);
  bytes("ge8_signed", psimd_ge8_signed, m_ge_s);
  bytes("max8", psimd_max8, m_max);
  bytes("min8", psimd_min8, m_min);
  bytes("absdiff8", psimd_absdiff8, m_absdiff);
  words("add16", psimd_add16, m_add, N);
  words("sub16", psimd_sub16, m_sub, N);
  words("add_sat, all", psimd_add_sat, m_add_sat_s, N);
  words("sub_sat", psimd_sub_sat, m_sub_sat_s, N);
  words("avg_up", psimd_avg_up, m_avg_up, N);
  words("ge16", psimd_ge16, m_ge_s, N);
  words("max16", psimd_max16, m_max_s, N);
  words("min16", psimd_min16, m_min_s, N);

  for (wrong = 0, i = 0; i < N; i++) {                    /* four or two bytes into one */
    psimd_t v[4], four, three[4];
    v[0] = i < 16 ? (i & 1 ? ~0ULL : 0) : rnd();        /* all full or empty, any, or nearly the same */
    for (j = 1; j < 4; j++) v[j] = i < 16 ? (i >> j & 1 ? ~0ULL : 0) : i & 1 ? rnd() : v[0] ^ (rnd() & PSIMD_ALL8(3));
    four = psimd_avg8_of4(k, v[0], v[1], v[2], v[3]);
    three[0] = psimd_avg8_3to1(k, v[0], v[1], 0); three[1] = psimd_avg8_3to1(k, v[0], v[1], PSIMD_ALL8(1));
    three[2] = psimd_avg8_3to1(k, v[0], v[1], PSIMD_ALL8(2)); three[3] = psimd_avg8_3to1(k, v[0], v[1], PSIMD_ALL8(3));
    for (j = 0; j < 64; j += 8) {
      int x[4];
      for (n = 0; n < 4; n++) x[n] = (int) (v[n] >> j & 0xFF);
      if ((int) (four >> j & 0xFF) != (x[0] + x[1] + x[2] + x[3] + 2) >> 2) break;
      for (n = 0; n < 4; n++) if ((int) (three[n] >> j & 0xFF) != (3 * x[0] + x[1] + n) >> 2) break;
      if (n < 4) break;
    }
    if (j < 64) wrong++;
  }
  report("avg8 of 4, 3to1", wrong);

  for (wrong = 0, i = 0; i < N; i++) {                    /* shifts of bytes, every n */
    psimd_t x = i < 256 ? PSIMD_ALL8(i) : rnd(), l, r, s;
    n = i & 7; if (i < 256) n = i >> 3 & 7;
    l = psimd_shl8(x, n); r = psimd_shr8(x, n); s = psimd_shr8_signed(k, x, n);
    for (j = 0; j < 64; j += 8) {
      int v = (int) (x >> j & 0xFF);
      if ((int) (l >> j & 0xFF) != (v << n & 0xFF) || (int) (r >> j & 0xFF) != v >> n || (int) (s >> j & 0xFF) != ((sx(v, 8) >> n) & 0xFF)) { wrong++; break; }
    }
  }
  report("shifts of bytes", wrong);

  for (wrong = 0, i = 0; i < N; i++) {                    /* one register to one number; flags: all 256 patterns first */
    psimd_t x = rnd(), f = 0, m = 0, f4 = x & k->bias;
    unsigned int pattern = i < 256 ? (unsigned int) i : (unsigned int) (rnd() & rnd() & 0xFF), sum = 0, count = 0, first = 8, four = 0;
    if (i < 2) x = i ? ~0ULL : 0;
    for (j = 0; j < 8; j++) {
      sum += (unsigned int) (x >> (8 * j) & 0xFF);
      if (pattern >> j & 1) { count++; f |= (psimd_t) 0x80 << (8 * j); m |= (psimd_t) 0xFF << (8 * j); }
    }
    for (j = 7; j >= 0; j--) if (pattern >> (PSIMD_BIG_ENDIAN ? 7 - j : j) & 1) first = (unsigned int) j;
    for (j = 0; j < 4; j++) four |= (unsigned int) (f4 >> (16 * j + 15) & 1) << j;
    if (psimd_total8(k, x) != sum || psimd_movemask8(f) != pattern || psimd_count8(f) != count || psimd_first8(k, f) != first
        || psimd_mask8(f) != m || psimd_movemask4(f4) != four) wrong++;
  }
  report("sums and flags", wrong);

  for (wrong = 0, i = 0; i < N; i++) {                    /* other places */
    psimd_t x = rnd(), p = psimd_swap_pairs(k, x), h = psimd_swap_halves(x), r = psimd_reverse4(k, x), b = psimd_swap_bytes16(k, x);
    psimd_t t = psimd_add_pairs(k, x);
    for (j = 0; j < 4; j++) {
      unsigned int v = psimd_lane4(x, j);
      if (psimd_lane4(p, j ^ 1) != v || psimd_lane4(h, j ^ 2) != v || psimd_lane4(r, 3 - j) != v || psimd_lane4(b, j) != (v >> 8 | (v & 0xFF) << 8)) break;
    }
    if (j < 4 || (unsigned int) (t >> 32) != psimd_lane4(x, 3) + psimd_lane4(x, 2) || (unsigned int) t != psimd_lane4(x, 1) + psimd_lane4(x, 0)) wrong++;
  }
  report("rearranging", wrong);

  for (wrong = 0, i = 0; i <= 65025; i++) {               /* div255: every number, in every lane */
    int x[4];
    psimd_t q;
    for (j = 0; j < 4; j++) x[j] = (i * (j + 1) + 16001 * j) % 65026;
    q = psimd_div255(k, psimd_set4(x[0], x[1], x[2], x[3]));
    for (j = 0; j < 4; j++) if ((int) psimd_lane4(q, j) != (x[j] + 127) / 255) { wrong++; break; }
  }
  report("div255", wrong);

  for (wrong = 0, i = 0; i < N; i++) {                    /* eight pixels of 24 bits, to every address */
    static union { psimd_t align; unsigned char c[48]; } m;
    unsigned char colour[3][8];
    psimd_t c[3];
    int at = i % 9;
    for (n = 0; n < 3; n++) {
      for (j = 0; j < 8; j++) colour[n][j] = (unsigned char) rnd();
      c[n] = psimd_load_first_up(colour[n]);
    }
    for (j = 0; j < 48; j++) m.c[j] = 0x5A;
    if (at & 3 || i & 16)
      psimd_store_rgb24_any(k, m.c + at, psimd_odd_bytes(k, c[0]), psimd_odd_bytes(k, c[1]), psimd_odd_bytes(k, c[2]),
                            psimd_even_bytes(k, c[0]), psimd_even_bytes(k, c[1]), psimd_even_bytes(k, c[2]));
    else
      psimd_store_rgb24(k, m.c + at, psimd_odd_bytes(k, c[0]), psimd_odd_bytes(k, c[1]), psimd_odd_bytes(k, c[2]),
                        psimd_even_bytes(k, c[0]), psimd_even_bytes(k, c[1]), psimd_even_bytes(k, c[2]));
    for (j = 0; j < 48; j++)
      if (m.c[j] != (j < at || j >= at + 24 ? 0x5A : colour[(j - at) % 3][(j - at) / 3])) { wrong++; break; }
    PSIMD_STORE32_ANY(m.c + at, 0x12345678u);
    if (PSIMD_LOAD32_ANY(m.c + at) != 0x12345678u || m.c[at + 4] != colour[1][1]) wrong++;
  }
  report("rgb24", wrong);
}

/* ---- complete routines -------------------------------------------------- */

#define SIZE 320
/* Three pairs: 0 and 1, 2 and 3, 4 and 5 have the same contents.  The
   ordinary loop writes into 0, the one with lanes into 1, and afterwards the
   two have to be equal from end to end.  */
static union { psimd_t align; unsigned char c[SIZE]; short s[SIZE / 2]; } buf[6];

/* New contents for all six: noise, hard edges, mostly zero, or very bright.  */
static void fill(void)
{
  int i, j, kind = range(0, 5);
  for (j = 0; j < SIZE; j++) {
    unsigned char v = (unsigned char) rnd();
    if (kind == 1) v = (unsigned char) (v & 1 ? 255 : 0);           /* hard edges */
    if (kind == 2) v = (unsigned char) (v % 5 ? 0 : v);             /* mostly zero */
    if (kind == 3) v = (unsigned char) range(250, 255);
    for (i = 0; i < 6; i++) buf[i].c[j] = v;
  }
  for (j = 0; j < SIZE; j++) buf[2].c[j] = buf[3].c[j] = (unsigned char) (kind == 2 ? ((rnd() & 3) ? 0 : rnd()) : rnd());
  for (j = 0; j < SIZE; j++) buf[4].c[j] = buf[5].c[j] = (unsigned char) rnd();
}

/* n is the length and `at` the place in the buffer; both change in every
   round, so that head and rest get every length there is.  */
static void routines(int N)
{
  int r, j, wrong;
  static unsigned char texture[64 * 700];
  for (j = 0; j < (int) sizeof texture; j++) texture[j] = (unsigned char) rnd();

  for (wrong = 0, r = 0; r < N; r++) {
    int n = range(0, 200), at = range(0, 15), t = r < 2 ? 256 * r : range(0, 256);
    fill();
    psimd_fade_plain(buf[0].c + at, n, t); psimd_fade(buf[1].c + at, n, t);
    if (memcmp(buf[0].c, buf[1].c, SIZE)) wrong++;
  }
  report("fade", wrong);

  for (wrong = 0, r = 0; r < N; r++) {
    int n = range(0, 200), at = range(0, 15), a = range(0, 15), b = range(0, 15), t = r < 2 ? 256 * r : range(0, 256);
    fill();
    psimd_mix_plain(buf[0].c + at, buf[2].c + a, buf[4].c + b, n, t); psimd_mix(buf[1].c + at, buf[3].c + a, buf[5].c + b, n, t);
    if (memcmp(buf[0].c, buf[1].c, SIZE)) wrong++;
    psimd_mix_plain(buf[0].c + at, buf[0].c + at, buf[4].c + b, n, t); psimd_mix(buf[1].c + at, buf[1].c + at, buf[5].c + b, n, t);   /* in place */
    if (memcmp(buf[0].c, buf[1].c, SIZE)) wrong++;
  }
  report("mix", wrong);

  for (wrong = 0, r = 0; r < N; r++) {
    int n = range(0, 200), at = range(0, 15), a = range(0, 15), b = range(0, 15);
    fill();
    psimd_average_plain(buf[0].c + at, buf[2].c + a, buf[4].c + b, n); psimd_average(buf[1].c + at, buf[3].c + a, buf[5].c + b, n);
    if (memcmp(buf[0].c, buf[1].c, SIZE)) wrong++;
  }
  report("average", wrong);

  for (wrong = 0, r = 0; r < N; r++) {
    int n = range(0, 200), at = range(0, 15), a = range(0, 15);
    fill();
    psimd_blit_key_plain(buf[0].c + at, buf[2].c + a, n); psimd_blit_key(buf[1].c + at, buf[3].c + a, n);
    if (memcmp(buf[0].c, buf[1].c, SIZE)) wrong++;
  }
  report("blit_key", wrong);

  for (wrong = 0, r = 0; r < N; r++) {
    int n = range(0, 140), at = 4 * range(0, 3), b = 4 * range(0, 3);
    fill();
    if (range(0, 9) == 0) at += range(1, 3);              /* then the ordinary loop has to take over */
    if (range(0, 9) == 0) b += range(1, 3);
    for (j = 0; j < SIZE / 2; j++) {                      /* the sums go up to both ends of the range */
      int x = range(-32768, 32767), sum = range(0, 7) ? range(-32768, 32767) : r & 1 ? 32767 : -32768;
      if (sum - x < -32768 || sum - x > 32767) sum = x;
      buf[2].s[j] = (short) (sum - x);
      if (j - b + at >= 0 && j - b + at < SIZE / 2) buf[0].s[j - b + at] = buf[1].s[j - b + at] = (short) x;
    }
    if (n > SIZE / 2 - (at > b ? at : b)) n = SIZE / 2 - (at > b ? at : b);
    psimd_add_short_plain(buf[0].s + at, buf[2].s + b, n); psimd_add_short(buf[1].s + at, buf[2].s + b, n);
    if (memcmp(buf[0].c, buf[1].c, SIZE)) wrong++;
  }
  report("add_short", wrong);

  for (wrong = 0, r = 0; r < N; r++) {
    int n = range(0, 140), wide = range(0, 3), at = 4 * range(0, 3), c = 4 * range(0, 3), odd = range(0, 9) == 0;
    fill();
    for (j = 0; j < SIZE / 2; j++) buf[2].s[j] = (short) (wide == 0 ? range(-32000, 32000) : wide == 1 ? range(-300, 300) : range(-20, 20));
    if (odd) at += range(1, 3);                           /* then the ordinary loop has to take over */
    psimd_add_limited_plain(buf[0].c + at, buf[2].s + c, n); psimd_add_limited(buf[1].c + at, buf[2].s + c, n);
    if (memcmp(buf[0].c, buf[1].c, SIZE)) wrong++;
  }
  report("add_limited", wrong);

  for (wrong = 0, r = 0; r < N; r++) {
    int n = range(0, 140), at = range(0, 9), b = range(0, 9), loud = range(0, 2);
    int left = range(0, 3) ? range(0, 256) : 256 * range(0, 1), right = range(0, 3) ? range(0, 256) : 256 * range(0, 1);
    if (r % 3 == 0) left = right = 256;                   /* full volume has its own loops */
    if (r % 4 == 0) { at = 2 * range(0, 4); b = (at & 2) + 4 * range(0, 1); }         /* both at a multiple of 4 or 8 */
    fill();
    for (j = 0; j < SIZE / 2; j++) {                      /* loud 0: quiet, 1: anything, 2: only the ends */
      buf[0].s[j] = buf[1].s[j] = (short) (loud == 0 ? range(-9000, 9000) : loud == 1 ? range(-32768, 32767) : range(0, 1) ? 32767 : -32768);
      buf[2].s[j] = (short) (loud == 0 ? range(-9000, 9000) : loud == 1 ? range(-32768, 32767) : range(0, 1) ? 32767 : -32768);
    }
    psimd_mix_audio_plain(buf[0].s + at, buf[2].s + b, n, left, right); psimd_mix_audio(buf[1].s + at, buf[2].s + b, n, left, right);
    if (memcmp(buf[0].c, buf[1].c, SIZE)) wrong++;
  }
  report("mix_audio", wrong);

  for (wrong = 0, r = 0; r < N; r++) {
    int n = r < 4 ? 300 : range(0, 300), a = range(0, 15), b = range(0, 15);
    fill();
    if (r < 2) { memset(buf[2].c, r ? 255 : 0, SIZE); memset(buf[4].c, r ? 0 : 255, SIZE); }   /* the largest sum */
    if (psimd_sad_plain(buf[2].c + a, buf[4].c + b, n) != psimd_sad(buf[2].c + a, buf[4].c + b, n)) wrong++;
  }
  { static unsigned char big[2][70000]; memset(big[0], 255, sizeof big[0]);
    if (psimd_sad(big[0] + 1, big[1] + 2, 69990) != 69990u * 255) wrong++; }
  report("sad", wrong);

  for (wrong = 0, r = 0; r < N; r++) {
    int n = range(0, 140), at = range(0, 9), dz = range(-600000, 600000), z, kind = range(0, 9);
    long long last;
    z = range(0, 0x7FFFFFFF);
    last = (long long) z + (long long) (n > 0 ? n - 1 : 0) * dz;
    if (kind && (last < 0 || last > 0x7FFFFFFF)) dz = -dz;            /* kind 0: lines that leave the range */
    last = (long long) z + (long long) n * dz;
    if (last < -0x7FFFFFFFLL || last > 0x7FFFFFFFLL) { z = 1 << 20; dz /= 1024; }   /* no overflow of int, ever */
    if (r < 2) { z = r ? 0x7FFFFFFF - 140 * 4096 : 0; dz = 4096; n = 140; }
    if (r == 2) { z = 139 * 70000; dz = -70000; n = 140; }
    fill();
    psimd_slope_plain(buf[0].s + at, n, z, dz); psimd_slope(buf[1].s + at, n, z, dz);
    if (memcmp(buf[0].c, buf[1].c, SIZE)) wrong++;
  }
  report("slope", wrong);

  for (wrong = 0, r = 0; r < N; r++) {
    int n = range(0, 200), w = range(1, 64), s = range(0, 20 << 16), t = range(0, 20 << 16);
    int ds = range(-(s / 256), 3 << 16), dt = range(-(t / 256), 3 << 16), at = range(0, 15);
    if (((long long) s + 200LL * ds) >> 16 >= 620 || ((long long) t + 200LL * dt) >> 16 >= 620) { ds /= 8; dt /= 8; }
    fill();
    psimd_row_plain(buf[0].c + at, n, texture, w, s, t, ds, dt); psimd_row(buf[1].c + at, n, texture, w, s, t, ds, dt);
    if (memcmp(buf[0].c, buf[1].c, SIZE)) wrong++;
  }
  report("row", wrong);

  for (wrong = 0, r = 0; r < N; r++) {
    int at = 4 * range(0, 3) + (range(0, 9) ? 0 : 1);     /* sometimes not a multiple of 8 */
    fill();
    psimd_transpose4x4_plain(buf[0].s + at); psimd_transpose4x4(buf[1].s + at);
    if (memcmp(buf[0].c, buf[1].c, SIZE)) wrong++;
  }
  report("transpose4x4", wrong);

  for (wrong = 0, r = 0; r < N; r++) {
    int at = 4 * range(0, 3) + (range(0, 9) ? 0 : 1);
    fill();
    for (j = 0; j < 16; j++) buf[0].s[at + j] = buf[1].s[at + j] = (short) (r < 2 ? (r ? 2047 : -2047) : r < 18 ? (j == r - 2 ? 2047 : -2047) : range(-2047, 2047));
    psimd_hadamard4x4_plain(buf[0].s + at); psimd_hadamard4x4(buf[1].s + at);
    if (memcmp(buf[0].c, buf[1].c, SIZE)) wrong++;
  }
  report("hadamard4x4", wrong);
}

int main(int argc, char **argv)
{
  int N = argc > 1 ? atoi(argv[1]) : 1000000;
  union { psimd_t v; unsigned char c[8]; } order;
  char version[40];
  order.v = 1;                                          /* its byte with the 1 is the last one on an SGI */
  printf("pseudo-simd %s test: %d-bit registers used, %s-endian, %d rounds\n", PSIMD_VERSION,
         PSIMD_FAST ? 64 : 32, PSIMD_BIG_ENDIAN ? "big" : "little", N);
  sprintf(version, "%d.%d", PSIMD_VERSION_MAJOR, PSIMD_VERSION_MINOR);
  report("version", strcmp(version, PSIMD_VERSION) != 0);
  report("byte order", (order.c[7] == 1) != PSIMD_BIG_ENDIAN);
  report("sizes", sizeof (psimd_t) != 8 || sizeof (psimd_packed) != 8 || sizeof (psimd_packed32) != 4 || sizeof (psimd_k) != 104);
  operations(N);
  full_lanes(N);
  routines(N / 20 + 50);
  printf(bad ? "FAILED\n" : "all right\n");
  return bad != 0;
}
