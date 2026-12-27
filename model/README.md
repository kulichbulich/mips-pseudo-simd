# How long do these instructions take, without an SGI?

This directory calculates it. `r10k.c` is a simulator of the R10000 with its caches and memory, `r5k.c` one of the R5000. They run on a PC, take a loop in assembly and say how many cycles a round takes and why. That way you can try ten variants in a minute and measure only the best one on the real machine.

The input can be a loop in assembly, a C function compiled in several ways, or a whole IRIX program.

It is also a package that measures an SGI. The results go into a small database here, and the model is compared with them.

**There are models of the R10000 and of the R5000.** `try`, `compare`, `search` and `guard` take the one that belongs to the machine you name; without a name `try` takes the R10000. Whole programs (`run`), the window with the pipeline (`view`, `konata`) and `fit` know the R10000 only. An R4400 or R12000 can be measured and added to the database, but not calculated yet.

## Trying your own instructions

You need Python 3, a C compiler and the cross toolchain ([SGI_Toolchain](https://github.com/kulichbulich/SGI_Toolchain), its directory in `TOOL`).

```sh
python3 model.py try example.loops
```

`example.loops` adds eight `short` in four ways:

```text
loop                             cycles a round         from .. to  instructions  per cycle  L1 misses  L2 misses  a switch costs
one by one                                25.02                            51.03       2.04      0.000      0.000    62854  +1.6 %
one by one, unrolled                      24.01                            37.03       1.54      0.000      0.000    63082  +1.6 %
four lanes                                 8.46       8.45 .. 9.84         21.03       2.49      0.003      0.000    68548  +1.8 %  [1]
four lanes, 16 KB apart                   16.51                            21.03       1.27      0.000      0.000    63985  +1.7 %
[1] depends on where the code lies in its cache line
a switch: cycles to get everything back into the caches after another process used them, and what that is when both run 20 ms each
```

**"from .. to"** appears when the time depends on something that the loop itself does not decide. The model then calculates the loop several times:

| Cause | What is varied |
|---|---|
| where the code lies in its cache line | the loop starts at each of the 16 words of a 64-byte line. The processor fetches four instructions a cycle, but never across the end of a line |
| where the system puts the pages | three random placements. The second-level cache uses physical addresses; pages that fall on the same place push each other out |

**"a switch costs"** is about another process on the same machine. The model is a program alone, with everything it needs already in the caches. When another process has used them in the meantime, everything has to come back: the column says how many cycles that takes once, and how much slower the loop gets when both processes run in turn, 20 ms each. Measured with `switch.c` beside a process that walks 2 MB: a loop over 16 KB took 1.2 % more cycles of its own, a loop over 512 KB took 46 % more; the model says 0.9 % and 39 %. A second process that touches no memory cost nothing (0.0 % and 0.2 %).

A loop in such a file looks like this:

```text
# everything after a # is a comment
@ my loop
%iter 1024                    # rounds
%init li $7,1                 # before the loop
	ld $8,0($5)               # the round; $5 and $6 point to two buffers of 8 MB
	ld $9,0($6)
	daddu $8,$8,$9
	sd $8,0($5)
	addiu $5,$5,8
	addiu $6,$6,8
```

The loop counter and its branch are added by the program. The head of [loops.py](loops.py) lists the free registers and the other settings.

To check a loop on the SGI, copy `../build/model/kern-try` there and run it. Its output beside the calculation:

```sh
./kern-try 195 > out.txt                          # on the SGI; 195 is the clock rate in MHz
python3 model.py try example.loops -m out.txt     # on the PC: one more column, "measured"
```

## C functions

```sh
python3 model.py try example.c
python3 model.py try example.c -o "-O2" -o "-O3 -funroll-loops"      # other options than those in the file
```

Every function is compiled with every set of options, and each of these programs is calculated:

```text
function                          cycles a unit         from .. to  instructions  per cycle  L1 misses  L2 misses  a switch costs
add shorts, one by one     [a]             3.00       3.00 .. 4.00          7.00       2.33      0.000      0.000    32985  +0.9 %  [1]
                           [b]             1.23       1.23 .. 1.32          3.01       2.46      0.000      0.000    34036  +0.9 %  [1]
                           [c]*            0.86       0.85 .. 0.89          2.45       2.84      0.000      0.000    35694  +0.9 %  [1]
                           [d]             0.95       0.91 .. 1.02          2.45       2.59      0.000      0.000    35217  +0.9 %  [1]
add shorts, four lanes     [a]             1.50       1.47 .. 1.75          3.51       2.33      0.000      0.000    33149  +0.9 %  [1]
                           [b]             1.50       1.47 .. 1.75          3.51       2.33      0.000      0.000    33139  +0.9 %  [1]
                           [c]             0.98       0.95 .. 1.04          2.58       2.63      0.000      0.000    35044  +0.9 %  [1]
                           [d]*            0.96       0.91 .. 1.05          2.57       2.68      0.000      0.000    34941  +0.9 %  [1]
dot product, double        [a]             3.01       3.01 .. 4.01          7.01       2.33      0.000      0.000    35960  +0.9 %  [1]
                           [b]             3.01       3.01 .. 4.01          7.01       2.33      0.000      0.000    35948  +0.9 %  [1]
                           [c]*            2.02                             3.39       1.68      0.000      0.000    35234  +0.9 %
                           [d]*            2.02                             3.39       1.68      0.000      0.000    35078  +0.9 %
sum of 4 MB, a word a line [a]*          143.20                             4.00       0.03      1.000      1.000      453  +0.0 %
                           [b]*          143.20                             4.00       0.03      1.000      1.000      339  +0.0 %
                           [c]*          143.20                             2.25       0.02      1.000      1.000      310  +0.0 %
                           [d]*          143.21                             2.25       0.02      1.000      1.000      197  +0.0 %
* the fastest one
[a] -O2
[b] -O3
[c] -march=mips4 -mtune=r10000 -O3 -funroll-loops
[d] -march=mips4 -mtune=r5000 -fno-schedule-insns -O3 -funroll-loops -mno-shared -ffp-contract=off
[1] depends on where the code lies in its cache line
a switch: cycles to get everything back into the caches after another process used them, and what that is when both run 20 ms each
```

Measured on the O2, these sixteen results were 0.2 to 8 % higher than calculated, and the fastest set of options was the same for every function.

A comment before a function makes it a loop of the model, for example `/*@ dot product | setup float | n 1024 */`. [example.c](example.c) explains the format. The functions can use `pseudo_simd.h`. They cannot call libc.

## Whole programs

```sh
python3 model.py run -k 8 ./zstd -3 -q -c text > text.zst
```

`run` executes an IRIX program (N32) on the PC, with the real `rld` and the real libraries from the cross toolchain's sysroot, and says where its cycles go. Behind the program's own output it prints:

```text
24.5 million instructions, about 35.5 million cycles (+- 7.9 %): 0.69 instructions a cycle
the counter of the processor would show 24.9 million instructions: it counts a multiplication or a division twice
a thousand instructions: 25.8 misses of the L1, 2.87 of the L2, 0.13 of the instruction cache, 9.60 of the TLB, 7.3 branches predicted wrongly
at 195 MHz 0.182 s, and 0.063 s in the system for the misses of the TLB; time of other system calls is not known
followed: 8.0 % of the instructions, in 490 samples

  cycles  function
   54.1 %  ZSTD_compressBlock_doubleFast (zstd, 10023540)
   16.2 %  ZSTD_compress_frameChunk (zstd, 100792d8)
    7.6 %  memcpy (libc.so.1, 0fa4338c)
    4.7 %  ZSTD_XXH64_update.isra.0 (zstd, 10021f48)
    4.4 %  __memset (libc.so.1, 0fa442b8)
    3.8 %  __clzdi2 (zstd, 100ec710)
    1.9 %  ZSTD_count.lto_priv.0 (zstd, 10013498)
    1.9 %  HIST_countFast_wksp.constprop.0 (zstd, 10039148)
```

The program does its work: `text.zst` is the same file that an SGI would write. Only samples go through the pipeline, 4000 of every 50 000 instructions (`-i 4000/50000`); all the others are executed and leave their traces in the caches, the TLB and the table of predictions. "+-" is the 95 % limit that follows from how much the samples differ. It is an error of the sampling, not of the model. The second line is the number to compare with `perfex -e 17`.

What it cannot do: threads, signals, other processes, the network, graphics. The time inside system calls is not known. A program can read and write files of the PC, but not delete or rename any. For shared libraries outside the sysroot set `LD_LIBRARYN32_PATH`.

Compared with the O2 (`perfex`, the fastest of 18 runs; GCC 16.2, `-O3 -march=mips4` with LTO). Cycles are in millions, everything else is for a thousand instructions, measured / calculated:

| Program | Cycles measured | calculated | Error | L1 misses | L2 misses | TLB misses | Wrong predictions | I-cache misses |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `lame`, 5 s of music | 470.1 | 469.2 | -0.2 % | 3.7 / 3.4 | 0.03 / 0.03 | 0.04 / 0.03 | 9.3 / 8.5 | 1.1 / 0.8 |
| `zstd -3`, 2 MB of text | 120.3 | 116.3 | -3.3 % | 22.6 / 23.5 | 3.3 / 3.5 | 8.4 / 8.6 | 6.7 / 6.3 | 0.3 / 0.1 |
| `zstd -t`, 16 MB | 294.5 | 280.3 | -4.8 % | 10.6 / 10.1 | 1.0 / 0.9 | 0.4 / 0.4 | 4.7 / 4.7 | 0.2 / 0.1 |
| lua, `fib(27)` | 163.9 | 163.0 | -0.5 % | 0.1 / 0.1 | 0.01 / 0.02 | 0.01 / 0.00 | 1.6 / 1.5 | 0.04 / 0.02 |
| lua, binary trees | 483.6 | 456.8 | -5.5 % | 3.9 / 3.8 | 0.4 / 0.3 | 0.4 / 0.4 | 7.0 / 5.6 | 1.9 / 2.8 |
| lua, strings | 359.1 | 330.7 | -7.9 % | 2.4 / 2.2 | 0.2 / 0.3 | 0.9 / 0.9 | 12.0 / 10.5 | 5.4 / 3.8 |
| sqlite, `speedtest1` | 328.5 | 300.9 | -8.4 % | 3.9 / 4.0 | 0.2 / 0.4 | 2.5 / 2.2 | 24.8 / 22.9 | 12.2 / 9.0 |
| Dhrystone | 199.6 | 189.4 | -5.1 % | 0.1 / 0.0 | 0.02 / 0.02 | 0.00 / 0.00 | 10.6 / 9.8 | 0.02 / 0.00 |
| Whetstone | 191.0 | 193.1 | +1.1 % | 0.1 / 0.1 | 0.02 / 0.02 | 0.01 / 0.00 | 0.2 / 0.3 | 0.02 / 0.01 |
| Linpack | 374.1 | 351.0 | -6.2 % | 0.0 / 0.0 | 0.01 / 0.01 | 0.00 / 0.00 | 23.9 / 22.0 | 0.5 / 0.0 |
| routines of the library | 169.8 | 168.1 | -1.0 % | 15.9 / 15.8 | 0.02 / 0.04 | 0.01 / 0.00 | 17.3 / 16.9 | 0.03 / 0.01 |
| STREAM | 948.8 | 1083.5 | +14.2 % | | | | | |

Every program wrote what it writes on the O2, byte for byte, but for the times it prints. The numbers of instructions agree within 0.3 % (`zstd -3`: 0.9 %). **The cycles are 5 % off in the mean, and too few for ten of the twelve programs.** The model counts about 8 % fewer wrong predictions than the O2 and, where the code is large (sqlite, lua's strings), a quarter fewer misses of the instruction cache. STREAM is the other way round: the model has 14 % more L2 misses in total (6.8 against 6.0 million), and its loop that waits for a tick of the clock is 37 million instructions longer, because the model's clock goes with the instructions.

The 400 000 bytes of text from the example above: `zstd -3` measured 35.8 million cycles and 9.4 TLB misses, calculated 35.5 and 9.6; `zstd -9` measured 105.5 and 8.9, calculated 110.1 and 9.0.

This is good enough to see where the time of a program goes. It is not good enough to tell which of two builds is faster when they differ by a few percent, and neither is one run on the O2. The same objects linked at six addresses (16 to 4128 bytes of padding in front of the code) differ by 0.6 to 3.3 % on the O2, although each of them repeats within 0.0 to 2.4 %; in the model they differ by 0.7 to 2.4 %, and the two do not agree on which address is the fast one. With the medians of the six addresses, the ratio of two sets of options that the model gave was within 1.1 % of the measured one in five comparisons (the largest measured difference was 2.9 %).

## Seeing the pipeline

```sh
python3 view.py example.loops         # or: python3 model.py view example.loops
python3 view.py example.c             # C functions, with the first set of options of the file
python3 view.py                       # the loops that were measured (programs/kern-gcc3)
```

![The viewer: one row for each instruction, one column for each cycle](view.png)

A row is an instruction, a column is a cycle. The window needs `tkinter` (the package `python3-tk`).

| In the picture | Meaning |
|---|---|
| grey `D` | decoded: the instruction gets its place in the active list and in a queue |
| blue bar | it waits in its queue, for an operand or for a free unit |
| orange bar | it is at work. The letter is the unit: `1` and `2` the two ALUs, `A` the address unit with the cache, `F`, `M`, `D` the floating-point adder, multiplier and divider |
| orange, hatched, `L2` or `mem` | a load or store waits for its line from the second-level cache or from memory |
| blue, hatched | the access is held back: `s` an older store writes the same bytes, `w` its set of the cache is taken (the 16 KB rule), `m` four misses are under way, `T` TLB miss. Or it is tried again after 4 cycles: `b` a store or an older load had the cache, `o` an `ldl` whose old value is missing |
| green bar | finished, waiting to graduate. Instructions graduate in order, four a cycle at most |
| black `G` | it graduates: now its result is final |
| thin bars, red `x` | the instruction was on a wrongly predicted path and is thrown away |

Below the instructions are the units (in which cycle each one began an instruction), the cycles in which decoding stopped (`L` active list full, `I`, `A`, `F` a queue, `R` no spare register, `B` four open branches, `C` instruction cache miss), and how full the active list and the queues are.

Click on an instruction: arrows come from the instructions whose results it uses, to the cycle in which it could go on. A dashed arrow comes from the instruction that an access had to wait for. The text below gives every time of it. The arrow keys move the cycle and the instruction, `+` and `-` change the width of the columns. "from the" shows a later part of the loop. The field "options" is given to the simulator: `-s load=3` changes a parameter, `-a 5` moves the code by five words, `-c 1` places the pages differently.

`python3 model.py try FILE.loops -t 40` prints the same times as text: `D` decoded, `I` sent to a unit, `=` the unit is working, `G` graduated.

To lay two variants over each other, or to look at many thousand instructions, use the viewer [Konata](https://github.com/shioyadan/Konata). This writes a file for it:

```sh
python3 model.py konata example.loops "four lanes" -n 2000 > lanes.log       # -n N@FIRST: another part of the loop
```

Its stages: `F` fetched, `D` decoded, `Q` waits in its queue, `X1` `X2` `XA` `XF` `XM` `XD` at work in that unit, `R` held back or tried again, `Xm` waits for a line, `C` finished, `G` graduates.

## Measuring another SGI

```sh
python3 model.py pack                 # on the PC: ../build/model/mips-timing.tar.gz
```

Copy the archive to the SGI. The measuring needs no compiler there.

```sh
gunzip -c mips-timing.tar.gz | tar xf -
cd mips-timing && sh run.sh           # an O2: 44 minutes with an R10000, 15 with an R5000; nothing else should be running
```

It writes one file, `result-CPU-MHZ-BOARD-DATE.txt`. The file holds the processor, clock rate, caches, memory size and IRIX version, but no host name and no address. Back on the PC:

```sh
python3 model.py add result-*.txt     # into db/measurements.csv; the file itself goes to db/results
python3 model.py list                 # the machines that are in the database
python3 model.py compare R10000       # calculated against measured
python3 model.py compare R5000
python3 model.py compare R10000 --ranges      # and: is a difference inside the limits of "from .. to"?
python3 model.py fit R10000-250       # adapts caches, memory and TLB to another R10000 machine
```

How it measures:

- **Every program runs three times,** each time as a new process. The system then puts the pages somewhere else. The loops that leave the L1 cache run five times more, because the pages matter only for them. The database keeps the fastest run of each loop, how much slower the slowest one was (`spread`), and the third fastest (`third`). `compare`, `fit` and `search` leave out the loops whose three fastest runs differ by more than 2 %: on the O2 that is 31 of 1745 with the R10000 and 44 with the R5000.
- **A disturbed measurement shows.** The counters stop while the system or another process works, the clock does not. `busy` in the database is the part of the time that the cycles of the loop do not explain. An idle O2 has 3 to 5 %. A window that took too long is measured again, and a loop with more than 15 % is left out.
- **A loop runs at least 4096 rounds in a call,** and a call of an empty routine is measured and taken off.
- **With the counters of the R10000** (`libperfex.so`) a result is cycles, instructions, cache misses and 28 other events, the processor's whole list. The R12000 and R14000 number some events differently; `run.sh` tells the program. 
- **Without counters** (R5000, R4x00) the time comes from the system: `PIOCUSAGE` on `/proc/pinfo/PID` tells how long the process has run in its own code, in nanoseconds.
  - It leaves out the interrupts. An O2 has one every millisecond, and they take 1.2 to 2 % of the time.
  - It is steady to 0.02 %, but it runs slow: 0.902 s in a true second on the O2 with the R5000, 0.980 s with the R10000. So the program first measures that rate against `CLOCK_SGI_CYCLE` and prints it (`# rate:`).
  - A loop is measured in nine windows of at least 2 ms, and the fastest one counts. A TLB miss is in the time (the counters of the R10000 stop there).
  - All loops run eight times, because cache misses are not counted and have to show in the time.
  - `gettimeofday` is of no use for this. Between two ticks of the system it runs at a wrong rate and jumps at the tick: a window below 30 ms is up to 10 % off.
  - `CLOCK_SGI_CYCLE` has steps of 15 ns and the right rate, but it includes the interrupts, and now and then a reading is 64.4 s too low (2^32 steps of its counter; about one window in 10 000 ended in such a reading). A window in which the two clocks differ by more than a fifth is measured again.
- `add` takes a result only once, and only from the same version of the programs (it compares their checksums).
- `fit` changes only what belongs to the machine around the processor: L2, memory, TLB. It writes `params/MACHINE.txt`, which `compare`, `try` and `view.py` then use. For the O2 it finds the values that are the defaults in `r10k.c`, so there is no such file for it. A group whose loops all ran unsteadily on the machine is fitted to the fastest of their runs, and `fit` says so.

Two counters do not count what their names say (R10000 2.7): "graduated loads" counts two loads that graduate in the same cycle once, and "L1 data misses" leaves out a store to a line that was only read so far. A third counts more: "graduated instructions" takes a multiplication or a division for two, as the active list does.

## How exact is it?

The O2 (R10000, 195 MHz) against the model, 1714 results of 1745. "Never seen" loops were written by a random generator and were not looked at while the model was made. They tell what to expect from your own code: **the mean error is 4 to 5 %, and nine results of ten are within 11 %.**

| Loops | Number | Median error | Mean error | 90 % are within | Largest |
|---|---:|---:|---:|---:|---:|
| random loops, never seen | 120 | 1.0 % | 3.7 % | 10.1 % | 30 % |
| ... with moving pointers, never seen | 120 | 2.0 % | 4.4 % | 10.4 % | 50 % |
| ... with floating point, never seen | 120 | 3.2 % | 4.6 % | 10.4 % | 27 % |
| random loops, used for the calibration | 360 | 1.6 to 2.9 % | 3.3 to 4.9 % | 9 to 13 % | 30 % |
| written by hand, one question each, used for the calibration | 843 | 0.2 % | 3.4 % | 9.9 % | 60 % |
| routines of the library, four compilers and options | 151 | 2.8 to 4.7 % | 4.6 to 6.0 % | 14 to 15 % | 28 % |

**Which of two versions is faster?** 18 C functions were compiled with 22 sets of options, and every pair was compared with the O2. When the model saw a difference of more than 20 %, it was right every time (94 pairs, but 84 of them are builds of one function, a histogram). At 10 to 20 % it was right in 70 % of the pairs, and below 10 % it was hardly better than a guess (61 %). Measure what is that close.

### Where it is wrong

- **Chains of `ld`, `ldl` and `ldr` through one register,** and `ldl` close behind a store: up to 60 % off, in both directions. An ordinary unaligned copy, with a fresh register for every pair, is right.
- **Two addresses 16 KB apart** that are both written, or that move through the arrays: up to half of the time is missing.
- **Loads beside many stores.** Which of them have to be tried again depends on single cycles. Loops where that happens are 5 % off in the mean, others 2 to 3 %.
- **Many conversions between integer and floating point** in one loop: about 10 %.
- **A multiplication beside other instructions,** and loops that fill the active list exactly: up to 10 % off, in both directions.
- **Branches that follow a pattern.** The table of predictions is simulated, and for most patterns the number of wrong predictions is right. It is wrong where a multiplication sits before the branch, and for two branches 4096 bytes apart, which share an entry.
- **`pref` for lines that are in the L2:** the machine gets 10 to 20 % faster, the model does not.
- **L2 misses that depend on the pages.** `compare` marks them with "pages collide in L2", `try` shows the limits.
- **The operating system.** A TLB miss costs about 50 cycles in the system, which the counters do not show. The column `clock` of a result includes them.
- **More than one processor.** Nothing of it is in the model, and the O2 has one.

### The R5000

The O2 with an R5000 (200 MHz, 1 MB of L2), 1701 results of 1745. The same loops, the same programs:

| Loops | Number | Median error | Mean error | 90 % are within | Largest |
|---|---:|---:|---:|---:|---:|
| random loops, never seen | 120 | 0.0 % | 0.4 % | 0.1 % | 9 % |
| ... with moving pointers, never seen | 120 | 0.2 % | 0.4 % | 0.9 % | 7 % |
| ... with floating point, never seen | 120 | 0.1 % | 0.2 % | 0.6 % | 4 % |
| random loops, used for the calibration | 360 | 0.0 to 0.2 % | 0.3 to 0.4 % | 0.1 to 0.9 % | 8 % |
| written by hand, one question each, used for the calibration | 834 | 0.1 % | 0.2 % | 0.1 % | 26 % |
| routines of the library, four compilers and options | 147 | 0.2 to 0.3 % | 0.4 to 0.8 % | 0.9 to 2.3 % | 8 % |

That is ten times as exact as for the R10000, and the reason is the processor: an R5000 issues its instructions in the order of the program and waits for every cache miss. What a loop costs is a sum, not the outcome of a race between instructions.

Where it is wrong:

- **Data between 128 KB and 1 MB.** The L2 has one way, and it is addressed with the addresses of the memory. Two pages that the system puts 1 MB apart push each other out. Of the eight runs of a loop over 192 KB the fastest was 3 to 23 % slower than calculated (median 14 %), the slowest took up to twice as long as the fastest. From 256 KB on no run was free of it. The model takes pages that do not collide; `try` shows the limits ("from .. to"), `compare --ranges` tells whether a difference is inside them. These are the 44 results that are left out above.
- **Three or four loads from a line that is just coming from the L2:** 2 cycles (8 %) too fast. A loop that reads all four doublewords of every new line is the usual case of it.
- **Memory:** the loops over 2 and 4 MB are 1.7 % off in the mean, but the two that follow pointers through 4 MB are 8 % too fast (106 cycles a step instead of 115). The model has one number for a miss that goes to memory; why that is not enough there was not looked into.
- **Instructions from the L2 or from memory.** One loop measures a miss of the instruction cache; nothing measures code that is in memory only.
- **Whole programs, the window with the pipeline, `fit`:** only the R10000 has them so far.

## What the model knows, and where from

From the [R10000 User's Manual 2.0](https://www.ele.uva.es/~jesman/BigSeti/ftp/Microprocesadores/MIPS/t5.ver.2.0.book.pdf) and [K. Yeager, "The MIPS R10000 Superscalar Microprocessor", IEEE Micro, April 1996](https://cseweb.ucsd.edu/classes/fa14/cse240A-a/pdf/04/MIPS_R10K.pdf): four instructions fetched and decoded a cycle, 32 in flight, three queues of 16, renamed registers, which ALU does what, the latencies, the table of 512 two-bit predictions, four open branches, two-way caches, the way prediction of the L2.

Measured, because it is not written there or belongs to the machine:

| Property | Cycles |
|---|---:|
| L1 miss that hits L2: until the data arrive. They arrive in every third cycle only | 10 to 12 |
| the next line from L2 after that | 4 |
| the line is in the other way of the L2 than the one used last in its set | 6 more |
| L2 miss: until the data arrive, each address known only from the line before | 158 |
| lines of 64 bytes from memory, the requests waiting for each other | 143 each |
| a changed line of L2 has to go to memory first | 14 more |
| store, then a load of the same bytes: from the graduation of the store | 1 |
| ... but not before the store and everything in front of it has finished, and then | 2 |
| a store graduates after its data are there | 2 |
| a load that does not get at the cache tries again after | 4 |
| wrongly predicted branch, from its execution to the right path | 3 |
| the target of a taken jump is fetched after the instruction behind the jump | 2 |
| `jr`: its target is decoded after the register has been written | 3 |
| miss of the instruction cache that hits L2 | 14 |
| TLB miss: in the program, and in the system (not counted) | 15 and 53 |
| the code goes to a page that is not among the eight the fetch stage knows, but is in the TLB | 3 |
| until the place of a finished instruction can be used again | 2 |

Rules that had to be found by measuring:

- **Fetching stops at the end of a 64-byte line.** A jump and the instruction behind it come together only if they are in the same line and the same group of four. A loop of 12 instructions takes 4 cycles at some positions in the line and 5 at others.
- **`jr` reads its register from the register file.** If the value was written long ago, `jr` costs what `j` costs. If not, it waits. `jr $31` is no faster than `jr $25`: the return cache of the manual does not show on revision 2.7.
- **The table of predictions is written late.** The two bits a branch read when it was fetched are written back, moved one step, when it is executed. Two rounds of a loop that are in flight together both see the old value. A branch that is taken and not taken in turn is therefore predicted wrongly every time.
- **A program has 54 entries of the TLB, not 64,** each for two pages of 4 KB. IRIX keeps ten to itself (`NWIREDENTRIES` in `sys/sbd.h`: eight, and two more for the O2's workaround of the R10000's speculative stores). `tlbcap.c` walks through N such pairs: no misses up to 53, with data and with code, and up to 26 with both in turn. Code needs its entry like data, also a page that is in use all the time. The fetch stage knows eight pages by itself; a jump to another one costs 3 cycles even when the TLB has it.
- **Instructions behind a wrongly predicted branch are executed** until the branch is: their loads fetch lines into the caches, their multiplication keeps ALU2.
- **A store writes in the cycle after its graduation, and it takes half of the cache with it.** The L1 has two banks: 32 bytes belong to one, the next 32 to the other. A load that is issued in the cycle in which a store graduates finds its bank taken, if it is the same one, and tries again exactly 4 cycles later. So a load can take 2 cycles or 6 beside the same store, depending on one instruction more or less between them. The loops in `bank.py` show it: 19 cycles a round instead of 15.
- **Of two loads that want the cache in the same cycle, the older one wins.** The other one tries again after 4 cycles.
- **`ldl`, `ldr`, `lwl` and `lwr` do not wait in the queue for the old value of their register.** They are sent to the cache as soon as their address is known. If the old value is not there yet, they try again after 4 cycles, until it works. One step of a chain therefore takes 2 to 5 cycles or more, depending on where the tries fall. A store in front of them holds them back in the same way until it graduates, if its data are not there yet, or if it stands between them and the instruction that writes the old value.
- **The place in the queue decides, not the age.** When several instructions could go to the same unit, the one in the lowest place of the queue goes first, and a new instruction gets the lowest free place. The article says so about the integer queue and calls the floating-point queue very similar; the loops confirm it. Taking the oldest one first makes the random floating-point loops worse, from 4.6 to 5.7 % for those never seen. It is not the whole truth: of three multiplications that become ready together, the model lets a certain one go first and gets 7 or 8 cycles a round, the O2 took 7.5 and 7.6 (`fp: 3 muls ready` in `more.loops`).
- **Division and square root have a unit each,** and the two work side by side: `div.d` and `sqrt.d` together take 36 cycles, not 56. `rsqrt.d` needs both, one after the other.
- **Zero and infinity are quick.** `0/x`, `x/0` and the square root of 0 are ready after 10 cycles instead of 19 or 33.
- **`madd`:** the product is added two cycles after the multiplication began. Only the sum of another `madd` can arrive that late; every other operand has to be there at the start.

**The 16 KB rule.** Two addresses a multiple of 16 KB apart belong to the same set of the L1, which has two ways. The article says that one way is reserved for the oldest instruction when two different lines of a set are needed. What it costs had to be measured: the second access waits until the first one and everything before it has finished. In a simple loop that doubles the time, without a single cache miss. It applies to two loads as well as to loads and stores. The last loop of `example.loops` shows it, and the picture above is such a loop.

### The R5000

From the [data sheet of the IDT 79RC5000](https://datasheets.chipdb.org/IDT/MIPS/79RV5000.pdf) and from [Wikipedia's page on the R5000](https://en.wikipedia.org/wiki/R5000) (the times of multiplication, division and floating point): five stages; one instruction a cycle, and a second one beside it if one of the two belongs to the floating-point ALU and the other one does not; two instructions fetched a cycle; the value of a load two cycles after the load; multiplier and dividers that work beside the pipeline; caches of 32 KB with two ways and lines of 32 bytes; a TLB of 48 entries for two pages each. `r5k.c` has half the lines of `r10k.c`.

Measured on the O2, because it is not written there or belongs to the machine:

| Property | Cycles |
|---|---:|
| a branch or a jump, taken or not, beyond itself and the instruction behind it | 0 |
| a branch-likely that is not taken | 1 |
| `mult` until `mflo` can follow; `dmult` | 4; 9 |
| a multiplication or division after an instruction that read HI or LO | 3 |
| `cvt.d.w`, `cvt.d.l`, `trunc.w.d`; `cvt.s.w`, which keeps the ALU for 3 cycles | 4; 6 |
| `dmfc1`, `dmtc1` | 2 |
| division or square root of or by zero or infinity | 3 more |
| the divider can start again before its result is there | 2 |
| L1 miss that hits L2, and the pipeline goes on in an even cycle only | 9 or 10 |
| each of the other three doublewords of the line | 2 more |
| the next miss can begin after the pipeline went on | 5 |
| ... when a changed line had to leave the L1 | 19 |
| L1 miss that goes to memory | 66 or 67 |
| a changed line of the L2 has to go to memory first | 6 more |
| miss of the instruction cache that hits L2 | 16 |
| TLB miss, and the line of the page table that the system reads | 34 |

Rules that had to be found by measuring:

- **A taken branch costs nothing.** Its target is fetched while the instruction behind the branch is issued, and nothing has to be predicted. A loop of N instructions in which none waits for another takes N cycles.
- **An instruction that writes a floating-point register waits until the value before it is complete.** `div.d $f0,...` and then `ldc1 $f0,...`: the load waits for the division, although nobody reads its result.
- **`ldxc1`, `sdxc1`, `lwxc1` and `swxc1` take two cycles.** An instruction of the floating-point ALU can still go beside the first one. The loaded value is there a cycle later than that of `ldc1`.
- **A value from memory or from an integer register is there sooner for some.** After `ldc1` or `dmtc1` a store, `dmfc1` or the next instruction that overwrites the register can follow a cycle before an addition can.
- **`movn.d`, `movz.d`, `movt.d` and `movf.d` go alone,** with nothing beside them.
- **`ldl` and `ldr` do not wait for each other.** The second one needs the register a cycle later than an addition would.
- **The L2 hangs on the bus of the system, which has half the clock:** every loop with a miss that hits the L2 takes an even number of cycles. A line comes in four doublewords, the one that was asked for first, and the pipeline goes on with it. A load of another doubleword of that line waits for it; one that has waited two cycles takes it from the bus, a step sooner. Two such loads are served a step apart.
- **A changed line that leaves the L1 is written to the L2 while the pipeline goes on,** and the next miss waits for the bus. A loop that writes to a new line in every round cannot take less than 28 cycles a round, whatever else it does in them.
- **A program has 37 pairs of pages in the TLB,** of 48. `tlbtime.c` walks through N pairs and times itself: a step costs the same up to N = 36, with data and with code, and up to 18 with both in turn; beyond that every pair more costs. IRIX keeps eight entries (`NWIREDENTRIES` in `sys/sbd.h`), and the test's own code and stack need some.
- **No counters.** Everything above comes from times alone, from loops in which one thing changes: a number of additions between two loads, the distance of two lines. The cycle-exact period of such a loop tells when the second load was served.

## Changing the model

```sh
python3 model.py guard                      # did the change make it worse?  All machines that have a model
python3 model.py guard R5000                # one of them
python3 model.py search R10000              # is there a better value for a parameter?
python3 model.py search R10000 retry=2,3,4,5 load
```

`guard` calculates every measured loop and compares its error with the one that the loop had when `guard --store` ran last (`db/calculated.csv`). It lists the groups of loops that got better or worse, and it ends with an error when a group got worse. `make guard` in the directory above does the same.

`search` tries other values for the rules of the processor itself, one after the other, with the short calibration loops. It never uses the loops that are called "never seen" above, and it changes no file. What it finds is only a hint: a parameter can make up for a rule that is missing. The rules above were found with loops in which exactly one thing changes, like those in `bank.py`.

## Files

| File | Contents |
|---|---|
| `model.py` | everything you call on the PC |
| `view.py` | the window with the pipeline |
| `pipeline.py` | reads the times of the instructions for `view.py`, writes them for Konata |
| `run.sh` | everything you call on the SGI |
| `r10k.c` | the simulator of the R10000; its parameters are at the top, `-s name=value` changes one |
| `r5k.c` | the simulator of the R5000, with the same options and the same output |
| `mips.h` | what the two share: the memory, the loader of IRIX programs, and what every instruction does |
| `irix.c` | the part of the IRIX kernel that `model.py run` needs |
| `kmain.c`, `kern.h` | the program that measures on IRIX; the simulator runs the very same binary |
| `kern_lib.c` | the routines of the library as test loops |
| `micro.loops`, `rules.loops`, `more.loops` | one property each; the model was calibrated with them |
| `bank.loops` | from `bank.py`: where a load loses cycles beside a store; also for the calibration |
| `combos.loops`, `check.loops` | random loops from `combos.py` with fixed addresses: 120 used for the calibration, 120 never |
| `walk.loops`, `proof.loops` | random loops with moving pointers, loads and stores of every size and branches that depend on the data: 120 and 120 again |
| `float.loops`, `fresh.loops` | random loops with floating point: 120 used for the calibration, 120 never |
| `example.loops`, `example.c` | the examples above |
| `programs/` | the measured binaries: GCC and MIPSpro, MIPS III and MIPS IV |
| `db/` | the measurements |
| `build.sh` | builds the GCC programs again. After that all machines have to be measured again |
| `switch.c` | what a second process costs: the measurement under "Another process" above. Its first lines say how to run it |
| `tlbcap.c` | how many entries of the TLB a program has, and what a page of code costs. Its first lines say how to run it |
| `tlbtime.c` | the same for a processor without counters: it times itself |

Two runs of `build.sh` give the same files. The two programs in `programs/` are one step older: the same code and data, byte for byte, but with the names of two temporary files in the symbol table, so their checksums are not those of a new build.

`build.sh` also lets both simulators execute every loop once (`r10k -q`, `r5k -q`). A loop with an instruction the model does not know, or with a word at an odd address, would end the whole measurement on the SGI.

The MIPSpro programs are built on an SGI:

```sh
cc -n32 -mips3 -O3 -OPT:Olimit=0:alias=any:wrap_around_unsafe=off -woff 3970,1174,1209 -I. -I../src kern_lib.c ../src/pseudo_simd.c no_loops.c kmain.c -o kern-mp3
```

`kmain.c` comes last, here and in `build.sh`: a change of the measuring program then leaves every loop at its address. The R10000 is sensitive to that: with all code moved by a few hundred bytes, 43 of 1745 loops changed by more than 3 %.
