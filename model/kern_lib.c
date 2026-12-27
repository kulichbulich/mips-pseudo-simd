/* kern_lib.c -- the routines of the library as kernels: what the model is
   checked with.  Nothing in the model was adjusted to them.  Each routine
   comes with its ordinary loop, on data in the first-level cache; some also
   with rows that only fit into the second-level cache or into memory.  */
#include "pseudo_simd.h"
#include "kern.h"

#define A ((short *) bufa)
#define S(off) ((short *) (bufb + (off)))       /* offsets keep the arrays apart in the two-way cache */
#define P(off) (bufb + (off))

static void sprite(int third)                   /* bufa: the picture, bufb: two thirds or none transparent */
{ int i; setup_random(0); for (i = 0; i < 65536; i++) { bufb[i] = (unsigned char) (third && bufb[i] % 3 ? 0 : bufb[i] | 1); } }
static void change(int size)                    /* pixels in bufa; differences in bufb */
{ int i; setup_random(0); for (i = 0; i < 32768; i++) S(0)[i] = (short) ((((unsigned short) S(0)[i]) % (2 * size + 1)) - size); }
static void sound(int size)
{ int i; setup_random(0); for (i = 0; i < 32768; i++) { A[i] = (short) ((((unsigned short) A[i]) % (2 * size + 1)) - size); S(0)[i] = (short) ((((unsigned short) S(0)[i]) % (2 * size + 1)) - size); } }
static void small(int arg) { int i; for (i = 0; i < 32768; i++) A[i] = (short) (i * 7 % 2048 - 1024); (void) arg; }

#define PAIR(name, args) static void name##_p(int n) { psimd_##name##_plain args; } static void name##_l(int n) { psimd_##name args; }
PAIR(fade, (bufa, n, 200))
PAIR(mix, (bufa, P(0), P(8192 + 64), n, 200))
PAIR(average, (bufa, P(0), P(8192 + 64), n))
PAIR(blit_key, (bufa, P(8192), n))
PAIR(add_short, (A, S(8192), n))
PAIR(add_limited, (bufa, S(8192), n))
PAIR(slope, (A, n, 1 << 20, 900))
PAIR(row, (bufa, n, P(8192), 128, 1 << 16, 1 << 16, 900, 700))
static volatile unsigned int sink;
static void sad_p(int n) { sink = psimd_sad_plain(bufa, P(8192), n); }
static void sad_l(int n) { sink = psimd_sad(bufa, P(8192), n); }
static void full_p(int n) { psimd_mix_audio_plain(A, S(8192), n, 256, 256); }
static void full_l(int n) { psimd_mix_audio(A, S(8192), n, 256, 256); }
static void any_l(int n) { psimd_mix_audio(A, S(8192) + 1, n, 256, 256); }
static void vol_p(int n) { psimd_mix_audio_plain(A, S(8192), n, 200, 128); }
static void vol_l(int n) { psimd_mix_audio(A, S(8192), n, 200, 128); }
static void hadamard_p(int n) { int i; for (i = 0; i < n; i += 16) psimd_hadamard4x4_plain(A + i); }
static void hadamard_l(int n) { int i; for (i = 0; i < n; i += 16) psimd_hadamard4x4(A + i); }

#define TWO(what, set, arg, name, n) { what ", plain", n, set, arg, name##_p, n, 0, 0 }, { what ", lanes", n, set, arg, name##_l, n, 0, 0 }
const kernel lib_kernels[] = {
  TWO("fade", setup_random, 0, fade, 4096),
  TWO("mix", setup_random, 0, mix, 4096),
  TWO("average", setup_random, 0, average, 4096),
  TWO("blit_key 2/3", sprite, 1, blit_key, 4096),
  TWO("blit_key 0", sprite, 0, blit_key, 4096),
  TWO("add_short", sound, 0, add_short, 4096),
  TWO("add_limited, quiet", change, 0, add_limited, 2048),
  TWO("add_limited, loud", change, 250, add_limited, 2048),
  TWO("mix_audio full, silent", sound, 0, full, 4096),
  { "mix_audio full any, silent", 4096, sound, 0, any_l, 4096, 0, 0 },
  TWO("mix_audio volumes, silent", sound, 0, vol, 4096),
  TWO("sad", setup_random, 0, sad, 4096),
  TWO("slope", setup_none, 0, slope, 4096),
  TWO("row", setup_random, 0, row, 4096),
  TWO("hadamard4x4", small, 0, hadamard, 1024),
  TWO("fade 192 KB", setup_none, 0, fade, 196608),
  TWO("add_short 128 KB", setup_none, 0, add_short, 65536),
  TWO("fade 4 MB", setup_none, 0, fade, 4194304),
  TWO("average 2 MB", setup_none, 0, average, 2097152),
  TWO("slope 4 MB", setup_none, 0, slope, 2097152),
  { 0, 0, 0, 0, 0, 0, 0, 0 }
};
