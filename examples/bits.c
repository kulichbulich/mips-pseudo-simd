/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Milan Malich */
/* bits.c -- the bits of a compressed stream, eight bytes at a time.

   A decoder of pictures or video spends much of its time taking numbers of
   a few bits each out of a stream of bytes.  The usual reader moves one
   byte at a time into a buffer of bits.  With 64-bit registers the buffer
   can take eight at once, but JPEG stands in the way: in its data a byte
   255 is followed by a 0 that does not belong to the picture, and 255
   followed by anything else ends the data.  So every byte has to be looked
   at.  psimd_full8 looks at eight of them with four instructions, and only
   the rare group that has a 255 goes the slow way.

   The buffer: the next bits of the stream are at the upper end of `bits`,
   and `left` says how many of them count.  Whatever lies below them is 0
   or a copy of bits that will be loaded again.  */
#include <stdio.h>
#include <string.h>
#include "pseudo_simd.h"

typedef struct {
  const unsigned char *next, *end;
  psimd_t bits;
  int left;                             /* 0 to 64 */
  long fast, slow;                      /* how often each way was taken */
} reader;

/* One byte at a time, as libjpeg does it.  */
static void fill_plain(reader *r)
{
  while (r->left <= 56 && r->next < r->end) {
    unsigned int c = *r->next++;
    if (c == 255 && r->next < r->end && *r->next == 0) r->next++;       /* the 0 after a 255 is dropped */
    r->bits |= (psimd_t) c << (56 - r->left);
    r->left += 8;
  }
}

/* Eight bytes at a time.  With left = 13, and the bytes 12 34 56 78 9a bc
   de f0 next in the stream:

     bits                  a5b8 0000 0000 0000    13 bits count
     w >> left             0000 91a2 b3c4 d5e6    all of w that has room
     bits | that           a5b8 91a2 b3c4 d5e6    61 bits count: 13 + 6 bytes

   The last three bits are the start of the seventh byte.  They do not
   count and do no harm: that byte is loaded again next time, and the same
   bits are ORed onto themselves.  That is why nothing has to be masked.  */
static void fill(const psimd_k *k, reader *r)
{
  if (r->left < 56 && r->end - r->next >= 8) {
    psimd_t w = psimd_load_first_up(r->next);
    if (psimd_full8(k, w) == 0) {       /* no 255 among the eight */
      r->bits |= w >> r->left;
      r->next += (63 - r->left) >> 3;   /* the whole bytes that had room: 6 of them */
      r->left |= 56;                    /* left + 8 * that number: 13 | 56 = 61 */
      r->fast++;
      return;
    }
  }
  r->slow++;
  fill_plain(r);
}

/* The next n bits as a number, n from 1 to 32.  */
static unsigned int take(reader *r, int n)
{
  unsigned int x = (unsigned int) (r->bits >> (64 - n));
  r->bits <<= n;
  r->left -= n;
  return x;
}

#define SIZE 200000

int main(void)
{
  static unsigned char stream[SIZE + 8];
  const psimd_k kk = *psimd_constants, *k = &kk;
  reader a, b;
  psimd_t seed = 88172645463325252ULL;
  long numbers = 0, stuffed = 0;
  int i, failed = 0;

  /* Random bytes; after each 255 comes the 0 that JPEG puts there.  */
  for (i = 0; i < SIZE; i++) {
    seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
    stream[i] = (unsigned char) (seed >> 24);
    if (stream[i] == 255 && i + 1 < SIZE) { stream[++i] = 0; stuffed++; }
  }
  if (stream[SIZE - 1] == 255) stream[SIZE - 1] = 254;

  /* The picture of the comment above.  */
  {
    static const unsigned char eight[8] = { 0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf0 };
    reader r;
    r.next = eight; r.end = eight + 8; r.bits = 0xa5b8000000000000ULL; r.left = 13; r.fast = r.slow = 0;
    fill(k, &r);
    printf("13 bits and eight bytes: %016llx, %d bits count, %d bytes taken\n", r.bits, r.left, (int) (r.next - eight));
    if (r.bits != 0xa5b891a2b3c4d5e6ULL || r.left != 61 || r.next != eight + 6) failed = 1;
  }

  /* Both readers take the same numbers of 1 to 16 bits until the stream ends.  */
  a.next = b.next = stream; a.end = b.end = stream + SIZE; a.bits = b.bits = 0; a.left = b.left = 0;
  a.fast = a.slow = b.fast = b.slow = 0;
  for (;;) {
    int n = 1 + (int) (numbers * 7 % 16);
    if (a.left < 16) fill_plain(&a);
    if (b.left < 16) fill(k, &b);
    if (a.left < n) break;
    if (b.left < n || take(&a, n) != take(&b, n)) { failed = 1; break; }
    numbers++;
  }
  if (b.left >= 16 || a.next != b.next) failed = 1;

  printf("%d bytes with %ld times 255: %ld numbers of 1 to 16 bits, the same from both readers\n", SIZE, stuffed, numbers);
  printf("eight bytes at once in %ld of %ld fillings\n", b.fast, b.fast + b.slow);
  if (b.fast < 9 * b.slow) failed = 1;
  puts(failed ? "bits: FAILED" : "bits: ok");
  return failed;
}
