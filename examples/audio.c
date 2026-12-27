/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Milan Malich */
/* audio.c -- mixing sound: 16-bit stereo, a volume for each channel.

     ./audio              mixes three voices and checks the result
     ./audio out.wav      also writes two seconds to listen to
                          (IRIX: sfplay out.wav, Linux: aplay out.wav)

   This is what the sound mixer of a game does: for every voice

     buffer[i] = buffer[i] + sample[i] * volume / 256, limited to 16 bits

   Limited, because a sum that is only cut to 16 bits jumps from one end of
   the range to the other, and that is a loud crack.  */
#include <stdio.h>
#include <string.h>
#include "pseudo_simd.h"

#define RATE 22050              /* pairs of samples per second */
#define BLOCK 512               /* pairs mixed at once, as for a sound driver */
#define BLOCKS 86               /* two seconds */

typedef struct {
  unsigned int phase, step;     /* the place in the wave; 2^32 is one period, so it wraps by itself */
  int size;                     /* amplitude, up to 32767 */
  int left, right;              /* volume of each channel, 0..256 */
  int first, last;              /* the blocks in which it plays */
} voice;

/* One block of a tone, the same in both channels.  The wave is made of two
   parabolas, which is close to a sine.  */
static void tone(voice *v, short *out)
{
  int i;
  for (i = 0; i < BLOCK; i++, v->phase += v->step) {
    int x = (int) (v->phase >> 16) - 32768;               /* -32768..32767, once a period */
    int y = x * (32768 - (x < 0 ? -x : x)) >> 13;         /* 0 at the ends and in the middle, +-32768 between */
    if (y > 32767) y = 32767;
    out[2 * i] = out[2 * i + 1] = (short) (y * v->size >> 15);        /* left, right, left, right, ... */
  }
}

static unsigned int step_of(int hz) { return (unsigned int) (((unsigned long long) hz << 32) / RATE); }

/* Two numbers for the header of a WAV file, which is little-endian.  */
static void put(FILE *f, unsigned long x, int bytes)
{ for (; bytes > 0; bytes--, x >>= 8) putc((int) (x & 0xFF), f); }

static void wav_header(FILE *f)
{
  const unsigned long size = 4UL * BLOCK * BLOCKS;        /* two channels, two bytes */
  fputs("RIFF", f); put(f, 36 + size, 4); fputs("WAVEfmt ", f); put(f, 16, 4);
  put(f, 1, 2); put(f, 2, 2); put(f, RATE, 4); put(f, 4 * RATE, 4); put(f, 4, 2); put(f, 16, 2);
  fputs("data", f); put(f, size, 4);
}

static void numbers(const char *what, const short *s)
{ printf("%-30s %7d %7d %7d %7d\n", what, s[0], s[1], s[2], s[3]); }

/* One register: two pairs of samples.  Shows why limiting is needed.  */
static int one_register(void)
{
  static const union { short s[4]; psimd_t v; } buffer = { { 30000, -30000, 1000, -5 } }, sample = { { 20000, -20000, -6000, 14 } };
  union { short s[4]; psimd_t v; } x;
  const psimd_k kk = *psimd_constants, *k = &kk;
  int ok;

  puts("                                  left   right    left   right");
  numbers("in the buffer", buffer.s);
  numbers("new samples", sample.s);

  /* Half the volume.  The products need more than 16 bits, so psimd_scale2
     multiplies two samples at a time.  It takes and gives the sum form.  */
  x.v = psimd_to_memory(k, psimd_scale2(k, psimd_from_memory(k, sample.v), 128, 128));
  numbers("new samples, volume 128 / 256", x.s);
  ok = x.s[0] == 10000 && x.s[1] == -10000 && x.s[2] == -3000 && x.s[3] == 7;

  { /* 30000 + 10000 = 40000 is too large for a `short`.  psimd_add_short must
       not even be used for it: the carry would damage the neighbour.  */
    union { short s[4]; psimd_t v; } cut, sum;
    int i;
    for (i = 0; i < 4; i++) cut.s[i] = (short) (buffer.s[i] + x.s[i]);
    numbers("sum, cut to 16 bits", cut.s);                /* 40000 becomes -25536 */
    sum.v = psimd_add_sat(k, buffer.v, x.v);
    numbers("sum, limited", sum.s);
    ok &= sum.s[0] == 32767 && sum.s[1] == -32768 && sum.s[2] == -2000 && sum.s[3] == 2;
  }
  return ok;
}

/* The left channel as a small oscillogram: every fourth pair of samples.  */
static void draw(const short *s)
{
  int y, i;
  for (y = 4; y >= -4; y--) {
    for (i = 0; i < 64; i++) {
      const int level = (s[2 * 4 * i] + 36864) / 8192 - 4;          /* -4..4 */
      putchar(level == y ? '*' : y == 0 ? '-' : ' ');     /* '-' is silence */
    }
    putchar('\n');
  }
}

int main(int argc, char **argv)
{
  /* psimd_mix_audio takes any address, but it is faster at multiples of 8.
     An array of `short` need not be at one; the union makes sure of it.  */
  static union { psimd_t align; short s[2 * BLOCK]; } b_, p_, s_;
  short *const buffer = b_.s, *const plain = p_.s, *const sample = s_.s;      /* left, right, left, right, ... */
  voice voices[3] = {
    { 0, 0, 20000, 256, 256, 0, BLOCKS },                 /* a deep tone in the middle; full volume, the fast way */
    { 0, 0, 18000, 256, 40, 15, 45 },                     /* one on the left */
    { 0, 0, 24000, 40, 256, 40, 75 },                     /* a louder one on the right */
  };
  int block, i, j, limited = 0, failed = !one_register();
  FILE *f = NULL;

  voices[0].step = step_of(110); voices[1].step = step_of(440); voices[2].step = step_of(660);
  if (argc > 1) {
    f = fopen(argv[1], "wb");
    if (f == NULL) { perror(argv[1]); return 1; }
    wav_header(f);
  }

  for (block = 0; block < BLOCKS; block++) {
    memset(buffer, 0, sizeof b_); memset(plain, 0, sizeof p_);                /* silence */
    for (j = 0; j < 3; j++) {                                                 /* and every voice added to it */
      voice *v = &voices[j];
      if (block < v->first || block >= v->last) continue;
      tone(v, sample);
      psimd_mix_audio(buffer, sample, 2 * BLOCK, v->left, v->right);
      psimd_mix_audio_plain(plain, sample, 2 * BLOCK, v->left, v->right);
    }
    if (memcmp(buffer, plain, sizeof b_)) failed = 1;
    for (i = 0; i < 2 * BLOCK; i++) limited += buffer[i] == 32767 || buffer[i] == -32768;
    if (block == 42) { puts("\nleft channel, all three voices; the flat tops are where it was limited:"); draw(buffer); }
    if (f != NULL) for (i = 0; i < 2 * BLOCK; i++) put(f, (unsigned long) (unsigned short) buffer[i], 2);
  }
  printf("%d of %d samples had to be limited\n", limited, 2 * BLOCK * BLOCKS);
  if (limited == 0) failed = 1;                           /* then the example shows nothing */
  if (f != NULL && fclose(f) != 0) { perror(argv[1]); failed = 1; }

  puts(failed ? "audio: FAILED" : "audio: ok");
  return failed;
}
