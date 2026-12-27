# mips-pseudo-simd

A small C library for MIPS III and MIPS IV processors: R4000, R4400, R5000, R10000, as in an SGI Indy or O2. They have 64-bit registers but no integer SIMD. The library holds four 16-bit numbers, eight bytes or two 32-bit numbers in one register and works on all of them with ordinary instructions. The technique is also called SWAR.

```
                 lane 3    lane 2    lane 1    lane 0
              ┌─────────┬─────────┬─────────┬─────────┐
a             │      1  │      2  │      3  │      4  │
b             │     10  │     20  │     30  │     40  │
              ├─────────┼─────────┼─────────┼─────────┤
daddu a, b    │     11  │     22  │     33  │     44  │  one instruction, four sums
              └─────────┴─────────┴─────────┴─────────┘
```

**New to this? Read [doc/pseudo-simd.md](doc/pseudo-simd.md)** ([PDF](doc/pseudo-simd.pdf)). It explains the technique from the beginning, with a picture of the register after every step. Then run `registers`, which prints the same pictures, and `own_loop`, which changes an ordinary loop in six steps.

It is plain C, with one routine of two instructions in assembler that a program can leave out. It needs the N32 or 64 ABI to be fast. With O32 the routines use their ordinary loops.

This is version 0.2. New in it are the operations on eight full bytes (adding with a limit, comparing, larger and smaller, distance, averages), the same for any four `short`, and 24-bit pixels. Everything of 0.1 works as before. The licence is MIT: [LICENSE](LICENSE).

## What is here

| Path | Contents |
|---|---|
| [doc/pseudo-simd.md](doc/pseudo-simd.md) | How it works, every operation explained, and when it pays |
| [src/pseudo_simd.h](src/pseudo_simd.h) | The operations, as inline functions |
| [src/version.h](src/version.h) | `PSIMD_VERSION`, "0.2"; the header includes it |
| [src/pseudo_simd.c](src/pseudo_simd.c) | The table of constants and twelve complete routines, each with its ordinary loop as a twin |
| [src/will_write.s](src/will_write.s) | `psimd_will_write`: the instruction `pref` as a routine, for programs built for MIPS III and for MIPSpro |
| [src/prefetch.c](src/prefetch.c) | `psimd_prefetch_helps`: is this a processor on which calling that routine pays? |
| [examples/](examples/) | Ten small programs. Each prints what it does, checks its own results and ends with `ok` |
| [test/test.c](test/test.c) | Every operation and routine against plain C, with random numbers |
| [bench/bench.c](bench/bench.c) | Times of the routines and of single operations against ordinary loops |
| [model/](model/) | Timing models of the R10000 and the R5000, their caches and memory: try instructions without an SGI, measure another SGI, collect the results |

## Building

```sh
make check                    # build for this PC, run the test and the examples
make mips3                    # IRIX N32, MIPS III: runs on every 64-bit SGI       -> build/mips3
make mips4                    # IRIX N32, MIPS IV: R5000, R8000, R10000 and newer  -> build/mips4
make irix TOOL=/opt/irix-gcc-16.2.0-n32       # both, with the cross toolchain in that directory
```

Each directory gets `libpseudosimd.a`, all programs and `run-all.sh`. `TOOL` is an installed [SGI_Toolchain](https://github.com/kulichbulich/SGI_Toolchain); by default it is looked for beside this repository.

Copy `build/mips3` or `build/mips4` to the SGI and run `sh run-all.sh` there. It has to end with `ALL RIGHT`. `./bench` prints the times.

MIPSpro compiles it too, on the SGI:

```sh
cc -n32 -mips3 -O3 -OPT:alias=any:wrap_around_unsafe=off -woff 3970 -INLINE:all -Isrc \
   src/pseudo_simd.c src/prefetch.c src/will_write.s test/test.c -o test
```

- `alias=any` is required: the code reads `short` and `char` data through 64-bit pointers. `wrap_around_unsafe=off` is what it was tested with.
- The assembler warns about a `.word` in `will_write.s`. That line is the `pref`, written as a number: the assembler of the GCC toolchain refuses the instruction in a file for MIPS III.
- **`-INLINE:all`, or `-INLINE:must=` with the names, is for your own files.** Without it MIPSpro decides by itself which functions of the header it puts into the calling code, and it leaves some as calls. A call costs more than most of these operations. In the library's own routines it inlined everything without the option; in a file of seven functions of one line each it inlined nothing. `-INLINE:must=psimd_fraction_down,psimd_times` names the functions that have to go in, with those they call themselves, and leaves the rest of the file alone. `nm -B file.o | grep ' t psimd_'` prints the ones that are still called: it should print nothing.
- Use `-O3` with it. At `-O2` MIPSpro inlines `psimd_times` and `psimd_fraction` without working out which of their ways the constant takes, and one call becomes over a thousand instructions.

## Using it

```c
#include "pseudo_simd.h"

/* p[i] = p[i] + change[i], limited to 0..255, four pixels a round */
void add_limited(unsigned char *p, const short *change, int n)
{
  const psimd_k kk = *psimd_constants, *k = &kk;            /* once per function */
  for (; n >= 4; n -= 4, p += 4, change += 4) {
    psimd_t x = psimd_bytes_to_lanes(k, PSIMD_LOAD32(p));   /* four bytes to four lanes */
    x += psimd_from_memory(k, PSIMD_LOAD(change));          /* add four short */
    if (psimd_outside255(k, x))                             /* is any below 0 or above 255? */
      x = psimd_limit(k, x);
    PSIMD_STORE32(p, psimd_lanes_to_bytes(k, x));
  }
}
```

The first line of the function matters. Every operation takes its constants from `k`. The copy from `psimd_constants`, a pointer the compiler cannot see through, makes GCC load each constant once before the loop. Without it GCC builds every 64-bit constant from three to six instructions each time it is used.

Link with `libpseudosimd.a`, or compile `src/pseudo_simd.c` into the program. The table of constants and the complete routines are in it.

Or copy `src/` into your project. It is the whole library, and the licence is at the top of `pseudo_simd.h`:

| You use | You need |
|---|---|
| the operations, with a table of constants of your own (`PSIMD_VALUES`) | `pseudo_simd.h` and `version.h` |
| `psimd_constants`, or the complete routines | also `pseudo_simd.c` |
| `psimd_will_write` | also `prefetch.c` and `will_write.s` |

## The two forms

Most mistakes come from mixing them up. [examples/forms.c](examples/forms.c) prints both for the same four numbers.

| Form | What the register is | Use it for |
|---|---|---|
| sum | `a3 * 2^48 + a2 * 2^32 + a1 * 2^16 + a0`, each number from -32768 to 32767 | `+`, `-`, `<<`, `psimd_mul` |
| separate | four fields of their own, each 0 to 65535 | shifting right, masking, comparing, choosing, transposing, storing |

`s + k->bias` turns the sum form into the separate form, and `u - k->bias` turns it back. Numbers that are never negative, such as pixels, are in both forms at once.

Each function's comment in the header says which form it takes and gives.

## Operations

| Group | Functions |
|---|---|
| In and out | `psimd_set4`, `psimd_same4`, `psimd_ramp4`, `psimd_get4`, `psimd_lane4`, `psimd_from_memory`, `psimd_to_memory` |
| Arithmetic | `+`, `-`, `<<`, `psimd_mul`, `psimd_shr`, `psimd_scale` (times a constant, divided by 256), `psimd_scale2` (the same with two factors, for stereo), `psimd_times` (times a constant up to 256, as shifts and additions), `psimd_fraction` (times a constant up to 256, divided by 256, without leaving the register), `psimd_fraction_down` and `psimd_fraction_up` (its middle, for numbers that already have the bias), `psimd_avg` and `psimd_avg_up` (rounded down, up), `psimd_div255`, `psimd_total`, `psimd_add_pairs` (sums of neighbours), `psimd_add16` and `psimd_sub16` (any numbers, modulo 65536) |
| Limits | `psimd_add_sat` and `psimd_sub_sat` (add, subtract and limit to 16 bits), `psimd_positive`, `psimd_limit`, `psimd_limit511`, `psimd_outside255`, `psimd_max`, `psimd_min`, `psimd_abs`, `psimd_max16` and `psimd_min16` (for any numbers) |
| Comparing and choosing | `psimd_ge`, `psimd_ge16` (for any numbers), `psimd_ne`, `psimd_mask`, `psimd_mask15`, `psimd_movemask4` (four bits, one for each lane), `psimd_select` |
| Rearranging | `psimd_transpose`, `psimd_transpose_rows`, `psimd_swap_pairs`, `psimd_swap_halves`, `psimd_reverse4`, `psimd_swap_bytes16` |
| Bytes and pixels | `psimd_bytes_to_lanes`, `psimd_lanes_to_bytes`, `psimd_even_bytes`, `psimd_odd_bytes`, `psimd_join_bytes`, `psimd_scale_pixels`, `psimd_mix_pixels`, `psimd_join_rgb` (32-bit pixels), `psimd_store_rgb24` and `psimd_store_rgb24_any` (eight 24-bit pixels) |
| Eight lanes of 8 bits: calculating | `psimd_add8`, `psimd_sub8` (modulo 256), `psimd_add_sat8`, `psimd_sub_sat8` (limited to 0..255), `psimd_add_sat8_signed`, `psimd_sub_sat8_signed` (limited to -128..127), `psimd_avg8`, `psimd_avg8_up`, `psimd_avg8_of4`, `psimd_avg8_3to1` (3a + b), `psimd_max8`, `psimd_min8`, `psimd_absdiff8`, `psimd_shl8`, `psimd_shr8`, `psimd_shr8_signed`, `psimd_total8` |
| Eight lanes of 8 bits: asking | `psimd_ge8`, `psimd_ge8_signed`, `psimd_zero8`, `psimd_equal8`, `psimd_full8`, `psimd_nonzero8` (which bytes are larger, 0, the same, 255, not 0), and what to do with the answer: `psimd_mask8` (a mask for `psimd_select`), `psimd_movemask8` (eight bits), `psimd_count8` (how many), `psimd_first8` (which is the first) |
| Full lanes of any width | `psimd_any_carry`, `psimd_any_ge`, `psimd_any_ge_signed`: the bit that has no room in the lane |
| Two lanes of 32 bits | `psimd_pair`, `psimd_same2` |
| Memory | `PSIMD_LOAD`, `PSIMD_STORE` (addresses that are multiples of 8), `PSIMD_LOAD32`, `PSIMD_STORE32`, `PSIMD_LOAD_ANY`, `PSIMD_STORE_ANY`, `PSIMD_LOAD32_ANY`, `PSIMD_STORE32_ANY` (any address), `psimd_load_first_up` (any address, the first byte at the upper end on every machine), `PSIMD_WILL_WRITE` (`pref` for a line that will be written, GCC with `-march=mips4`), `psimd_will_write` (the same as a routine, for every compiler and for MIPS III) with `psimd_prefetch_helps` (1 on an R10000 or later, where calling it pays) |
| Constants | `psimd_constants` (the table of masks, through a pointer the compiler cannot see through), `PSIMD_VALUES` (its numbers, to put first in a table of your own) |

## Routines and examples

| Routine | What it does | Shown in |
|---|---|---|
| `psimd_fade` | pixels times t / 256 | `examples/pixels.c` |
| `psimd_mix` | two pictures mixed, t / 256 of one and the rest of the other | `examples/pixels.c` |
| `psimd_average` | the average of two pictures | `examples/pixels.c` |
| `psimd_blit_key` | copies a sprite, colour 0 is transparent | `examples/sprite.c` |
| `psimd_add_short` | adds two arrays of `short` | `examples/registers.c`, one round of it |
| `psimd_mix_audio` | mixes 16-bit stereo sound, a volume for each channel, limited to 16 bits | `examples/audio.c` |
| `psimd_add_limited` | adds differences to pixels and limits to 0..255 | `examples/decoder.c` |
| `psimd_sad` | sum of absolute differences of two rows | `examples/decoder.c` |
| `psimd_slope` | a line of a z buffer, 16.16 fixed point | `examples/texture.c` |
| `psimd_row` | a row of a turned or scaled texture | `examples/texture.c` |
| `psimd_transpose4x4` | transposes a 4x4 block of `short` | `examples/transform.c` |
| `psimd_hadamard4x4` | the 4x4 Hadamard transform | `examples/transform.c` |

The examples in a good order:

1. `registers` prints the register pictures of the text and checks them.
2. `forms` goes through the single operations and shows what goes wrong without a mask or with a number that is too large.
3. `own_loop` changes an ordinary loop, the contrast of a picture, in six steps, and compares every possible input.
4. `bits` reads a stream of bits eight bytes at a time, as a JPEG decoder can (`psimd_load_first_up`, `psimd_full8`).
5. `pixels`, `sprite`, `decoder`, `audio`, `texture` and `transform` use the complete routines. `./audio out.wav` also writes two seconds of sound; play them with `sfplay` on IRIX or `aplay` on Linux.

Every routine `psimd_x` has a twin `psimd_x_plain` with the ordinary loop. The test compares the two, and `bench` times them.

## Times

An O2 with an R10000 at 195 MHz, in ns per number (pixel, sample, `short`): **ordinary loop / four lanes**. Medians of several runs of `bench`; the data are in the cache, the sound is quiet.

| Routine | GCC 16, MIPS III | GCC 16, MIPS IV | MIPSpro, `-mips3` | MIPSpro, `-mips4` |
|---|---:|---:|---:|---:|
| `psimd_fade` | 33.1 / **14.0** | 32.7 / **13.9** | 34.4 / **15.2** | 34.5 / **15.2** |
| `psimd_mix` | 68.7 / **23.7** | 69.2 / **23.5** | 65.5 / **24.5** | 63.2 / **24.5** |
| `psimd_average` | 21.0 / **10.3** | 20.9 / **10.3** | 19.7 / **7.2** | 19.7 / **7.2** |
| `psimd_blit_key`, 2 of 3 transparent | 29.0 / **12.2** | 29.1 / **12.2** | 25.7 / **10.2** | 26.0 / **9.9** |
| `psimd_blit_key`, nothing transparent | 20.8 / **4.0** | 20.8 / **4.0** | 18.2 / **6.4** | 26.0 / **4.5** |
| `psimd_add_short` | 15.9 / **6.2** | 15.9 / **6.2** | 19.3 / **7.4** | 19.2 / **7.2** |
| `psimd_add_limited`, nothing to limit | 32.4 / **16.4** | 27.9 / **16.1** | 26.9 / **17.8** | 27.8 / 27.4 |
| `psimd_add_limited`, limiting often | 51.4 / **26.8** | 39.9 / **26.9** | 48.8 / **26.8** | 27.5 / 27.4 |
| `psimd_mix_audio`, full volume | 48.9 / **15.9** | 46.8 / **15.7** | 70.3 / **16.3** | 56.5 / **20.6** |
| the same, not at a multiple of 8 | 48.3 / **25.5** | 46.8 / **25.4** | 68.2 / **26.7** | 57.0 / **34.2** |
| `psimd_mix_audio`, two volumes | 48.7 / 47.4 | 46.9 / 47.1 | 68.5 / **51.7** | 56.1 / 54.9 |
| `psimd_sad` | 20.8 / **12.1** | 20.8 / **12.1** | 26.0 / **9.7** | 23.7 / **9.7** |
| `psimd_slope` | 15.6 / **5.2** | 15.6 / **5.2** | 12.1 / **8.6** | 12.2 / **8.6** |
| `psimd_row` | 33.7 / **26.7** | 33.7 / **27.2** | 35.9 / **29.4** | 35.9 / **29.2** |
| `psimd_hadamard4x4` | 46.9 / **20.4** | 46.2 / **19.9** | 37.3 / 37.8 | 38.8 / 38.5 |

An O2 with an R5000 at 200 MHz and 1 MB of second-level cache, the same programs:

| Routine | GCC 16, MIPS III | GCC 16, MIPS IV | MIPSpro, `-mips3` | MIPSpro, `-mips4` |
|---|---:|---:|---:|---:|
| `psimd_fade` | 50.7 / **18.3** | 50.7 / **18.3** | 55.7 / **20.6** | 55.9 / **20.7** |
| `psimd_mix` | 92.1 / **23.8** | 92.2 / **23.9** | 107.2 / **28.4** | 107.1 / **28.4** |
| `psimd_average` | 45.6 / **9.5** | 45.7 / **9.5** | 45.5 / **10.7** | 45.5 / **10.7** |
| `psimd_blit_key`, 2 of 3 transparent | 36.9 / **12.7** | 36.9 / **12.7** | 32.3 / **13.3** | 37.7 / **13.3** |
| `psimd_blit_key`, nothing transparent | 35.3 / **4.6** | 35.3 / **4.6** | 30.0 / **5.3** | 37.7 / **5.3** |
| `psimd_add_short` | 35.6 / **13.6** | 35.6 / **13.6** | 35.9 / **16.8** | 35.9 / **16.8** |
| `psimd_add_limited`, nothing to limit | 67.6 / **34.3** | 67.6 / **34.4** | 77.3 / **37.8** | 67.3 / **49.8** |
| `psimd_add_limited`, limiting often | 66.0 / **46.7** | 65.0 / **46.8** | 74.2 / **50.1** | 67.6 / **49.9** |
| `psimd_mix_audio`, full volume | 99.1 / **37.6** | 100.4 / **38.4** | 129.9 / **32.7** | 119.3 / **40.5** |
| the same, not at a multiple of 8 | 98.2 / **41.1** | 99.5 / **42.3** | 129.9 / **36.2** | 119.3 / **44.0** |
| `psimd_mix_audio`, two volumes | 99.3 / **75.5** | 100.6 / **76.3** | 129.8 / **76.1** | 119.0 / **81.5** |
| `psimd_sad` | 55.5 / **18.6** | 50.8 / **18.6** | 66.1 / **19.4** | 56.1 / **19.3** |
| `psimd_slope` | 25.3 / **11.2** | 25.3 / **11.2** | 27.7 / **17.9** | 27.7 / **17.9** |
| `psimd_row` | 60.8 / 60.8 | 60.8 / 60.8 | 76.2 / **66.1** | 76.2 / **66.1** |
| `psimd_hadamard4x4` | 69.5 / **35.8** | 69.5 / **35.8** | 70.3 / 68.0 | 70.3 / 69.2 |

- Bold: the lanes are at least 5 % faster. Smaller differences say nothing.
- **R10000:** the routines gain a factor of 1.2 to 5. Three gain nothing somewhere: sound with two volumes, where two `dmult` cost as much as four `mult`; `psimd_hadamard4x4` with MIPSpro, whose ordinary version is already good; and `psimd_add_limited` with MIPSpro `-mips4`.
- **R5000:** a factor of 1.15 to 7.7. `psimd_row` gains nothing with GCC, and `psimd_hadamard4x4` nothing with MIPSpro. Sound with two volumes gains here too (1.3 to 1.7).
- **One against the other** (GCC, MIPS III): an ordinary loop takes 1.3 to 2.7 times as long on the R5000 as on the R10000, the lanes 0.9 to 2.4 times. With lanes, `psimd_mix`, `psimd_average` and `psimd_blit_key` (two of three pixels transparent) take the same time on both, within 8 %.
- GCC: `-march=mips3` or `-march=mips4`, `-mtune=r5000 -O2 -fno-schedule-insns -mno-shared`. MIPSpro 7.4.4m: `-n32 -O3 -OPT:Olimit=0:alias=any:wrap_around_unsafe=off`.
- The R4400 has not been measured. `bench` runs on it; please measure before you rely on it there.

**Single operations.** `bench` also times loops around one operation: they load, calculate and store. The numbers are ns per byte or `short`, again **ordinary loop / lanes**, on the same two machines. The ordinary loops are plain C with `?:` for the limits. The data are noise: half of the sums go over the limit, and every comparison is a coin toss. That is the worst case for an ordinary loop with jumps, so with a real picture its times can be shorter. The lanes, except `psimd_sub_sat`, take the same time for all data.

| Loop around | R10000, GCC 16, MIPS III | R10000, MIPSpro, `-mips3` | R5000, GCC 16, MIPS III | R5000, MIPSpro, `-mips3` |
|---|---:|---:|---:|---:|
| `psimd_add_sat8`: light | 26.2 / **7.1** | 36.6 / **6.9** | 66.6 / **14.4** | 66.5 / **14.2** |
| `psimd_sub_sat8`: shadow | 26.1 / **7.2** | 28.2 / **6.9** | 66.6 / **14.9** | 71.9 / **14.3** |
| `psimd_add_sat8_signed` | 42.8 / **9.0** | 48.2 / **8.8** | 97.5 / **18.0** | 97.3 / **17.9** |
| `psimd_avg8_up` | 26.4 / **3.9** | 28.5 / **3.9** | 56.6 / **9.1** | 61.0 / **9.0** |
| `psimd_avg8_of4` | 33.8 / **9.9** | 37.7 / **10.1** | 84.5 / **21.0** | 101.3 / **23.1** |
| `psimd_avg8_3to1` | 30.2 / **7.9** | 32.9 / **8.4** | 66.6 / **16.3** | 76.5 / **16.2** |
| `psimd_max8` | 26.4 / **6.6** | 31.3 / **6.6** | 66.6 / **13.8** | 61.2 / **13.6** |
| `psimd_absdiff8` | 24.8 / **7.5** | 26.5 / **7.7** | 66.6 / **15.7** | 71.2 / **14.8** |
| `psimd_ge8` with `psimd_mask8` | 21.1 / **5.9** | 29.5 / **6.2** | 51.2 / **12.6** | 71.2 / **12.5** |
| `psimd_shr8_signed` | 15.7 / **4.2** | 16.0 / **4.1** | 30.7 / **9.1** | 35.5 / **9.0** |
| `psimd_sub_sat`, `short` | 36.6 / **12.0** | 40.9 / **14.1** | 76.4 / **26.4** | 82.0 / **28.5** |
| `psimd_max16`, `short` | 62.8 / **13.6** | 43.4 / **13.0** | 73.7 / **27.5** | 64.2 / **27.3** |
| `psimd_swap_bytes16`, `short` | 21.0 / **7.3** | 25.8 / **7.1** | 46.5 / **15.9** | 55.7 / **15.7** |
| two pictures mixed by a third, `psimd_div255` | 118.8 / **26.1** | 116.0 / **32.6** | 179.5 / **42.9** | 199.3 / **43.4** |
| 24-bit pixels, `psimd_store_rgb24`, ns per pixel | 33.2 / **22.5** | 34.2 / **23.6** | 81.6 / **36.2** | 91.7 / **41.5** |

Eight bytes at a time gain more than four 16-bit lanes: a factor of 3.3 to 7.3 on the R10000 and 3.4 to 6.8 on the R5000. With GCC's `-march=mips4` the lanes take the same time, within 8 %. MIPSpro's `-mips4` makes them slower than `-mips3`: 10 to 19 % for the bytes on the R5000, and for `psimd_sub_sat` 26 % on the R10000 and 38 % on the R5000.

[model/](model/) calculates such times without an SGI. It holds a simulator of the R10000 and one of the R5000, each with its caches and memory and checked against measurements on an O2, and a package that measures any other SGI.

## Rules

The full list with the reasons is in [pseudo-simd.md](doc/pseudo-simd.md#rules). The ones that are broken most often:

1. Every number has to fit into its lane (-32768..32767) at the moment the lanes are taken apart. Nothing warns, and only the functions with `_sat` in their names limit by themselves.
2. Shift right, mask, compare, choose and store in separate form only. `forms` ends with what happens otherwise.
3. Use `unsigned long long`, never `long`: `long` has 32 bits in N32.
4. `PSIMD_LOAD` and `PSIMD_STORE` need addresses that are multiples of 8, or the program ends with SIGBUS. Use the `_ANY` forms, or a head loop, when the address can be anything.
5. An SGI is big-endian: the first `short` in memory is in lane 3. On a PC it is in lane 0. `PSIMD_BIG_ENDIAN` says which, and `psimd_transpose_rows` and `psimd_slope` show how to write code for both.
6. Compare with the plain loop for equality, on the PC and again on the SGI.

## How it was tested

Version 0.2:

| Where | What | Result |
|---|---|---|
| PC, GCC 14 | `make check`: test with 200,000 rounds, the ten examples, all pictures of the document calculated again | no error |
| PC | the test with 4,000,000 rounds | no error |
| PC | the test with 60,000 rounds and the audio example with `-fsanitize=address,undefined` | no error |
| O2, R10000, IRIX 6.5.22 | GCC 16.2, `-march=mips3` and `-march=mips4`: 200,000 rounds; all examples | no error |
| the same O2 | MIPSpro 7.4.4m, `-mips3` and `-mips4` with `-INLINE:all`: 60,000 rounds | no error |
| O2, R5000, IRIX 6.5.22 | the same four builds; 100,000 rounds with GCC; MIPSpro compiled there | no error |
| compared with 0.1 | the complete routines and the ten examples, GCC 16.2: the machine code | the same instructions |

Version 0.1 was also tested with MIPSpro without `-INLINE:all`, all examples with MIPSpro, and `psimd_prefetch_helps()`: 1 on the R10000, 0 on the R5000.

One round tests every operation and every routine with new random numbers against plain C. `psimd_div255` is tried with every possible number. The test finds mistakes: 18 errors put into the new functions of 0.2 on purpose, one at a time, were each reported, and so were four in the loops of `psimd_mix_audio`.

Not tested: O32, the 64 ABI, and a real R4400.
