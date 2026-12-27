/* kern.h -- one table of loops, used by two programs:
     kmain.c   runs them on the SGI and reads the processor's own counters,
     r10k.c    loads the same binary on the PC and calculates the same numbers.
   A call should take a few thousand cycles at least: then the call itself,
   and what the measuring program does between two calls, do not matter.  */
typedef struct {
  const char *name;
  int units;                    /* what one call handles: numbers, or rounds of the loop */
  void (*setup)(int);           /* fills the data; not timed; must not call libc */
  int arg;                      /* for setup */
  void (*run)(int);             /* the loop; must not call libc */
  int n;                        /* for run.  A loop in assembly repeats itself n times in one call, */
  int per;                      /* and handles `per` units each time; 0: a routine in C */
  int isa;                      /* 4: it has instructions an R4x00 does not know; else 0 or 3 */
} kernel;

extern const kernel micro_kernels[], combo_kernels[], lib_kernels[];  /* each ends with a name of 0 */

#define BIG (8 * 1024 * 1024)
extern unsigned char bufa[BIG + 4096], bufb[BIG + 4096];  /* at multiples of 4096 */

void setup_none(int arg);       /* small numbers in the first 64 KB */
void setup_random(int arg);     /* random bytes in the first 64 KB */
void setup_float(int arg);      /* for floating point: zeros in bufa, 0.0 to 7.0 in bufb */
void setup_pages(int arg);      /* a ring through 4 MB, page after page */
void setup_chase(int arg);      /* a ring of pointers in bufa: size = (arg >> 8) KB, stride = arg & 255 words */
