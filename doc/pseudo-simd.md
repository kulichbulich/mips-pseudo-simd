# Pseudo-SIMD on MIPS N32: four 16-bit numbers in one 64-bit register

> 🎯 **Goal**: understand how one ordinary 64-bit instruction can work on four or eight small numbers at once, be able to read such code, and then to write it. You need C and hexadecimal numbers. You do not need to know SIMD.

The sections up to "Recognizing pseudo-SIMD in code" explain the technique. The rest is a reference for writing it: every operation, the rules, and what makes it fast.

The [library](../README.md) beside this text has every operation as a function and the longer examples as complete routines. [registers.c](../examples/registers.c) prints the pictures of the first half, calculated on your machine.

---

## Why this document exists

You look for the loop that darkens a row of pixels, and you find this:

```c
v4 x = *(v4 *) p, even = (x & low) * t, odd = ((x >> 8) & low) * t;
*(v4 *) p = ((even >> 8) & low) | (odd & high);
```

No pixel is to be seen, and there are only two multiplications. Still, these two lines darken **eight** pixels, and each one gets exactly the value that `p[i] * t / 256` would give. This document shows why.

---

## Pseudo-SIMD in one sentence

**Pseudo-SIMD** puts several small numbers side by side into one 64-bit register, so that one ordinary instruction calculates with all of them.

```
Ordinary code (one number per register):     Pseudo-SIMD (four numbers per register):

    7 + 40 =  47                               ┌   7 ┐   ┌  40 ┐   ┌  47 ┐
  300 + 30 = 330                               │ 300 │ + │  30 │ = │ 330 │
  100 + 20 = 120                               │ 100 │   │  20 │   │ 120 │
    5 + 10 =  15                               └   5 ┘   └  10 ┘   └  15 ┘

  4 instructions (addu)                        1 instruction (daddu)
```

Processors with real SIMD (SSE on a PC, AltiVec on a PowerPC) have special registers and instructions for this. The R4000, R5000 and R10000 have none for integers. What they have is 64-bit registers, and most pictures and sounds need 16 bits per number or fewer.

It is "pseudo" because **the processor does not know that there are four numbers.** It adds two 64-bit integers, as always. That they mean four numbers each is an agreement between the lines of our program. Another name for the technique is SWAR ("SIMD within a register").

It is plain C with `unsigned long long`. No assembler is needed.

| ABI | Compiler option | Usable? |
|---|---|---|
| N32 | `-n32` | Yes. Registers have 64 bits, pointers and `long` 32, `long long` 64 in one register |
| 64 | `-64` | Yes |
| O32 | `-32` | No. The code has to treat registers as 32 bits wide; `long long` becomes a register pair and everything gets slower |

Select it at compile time: `#if defined(_MIPS_SIM) && _MIPS_SIM == 1` is true for O32 only (N32 is 2, 64 is 3). Give O32 the ordinary code.

---

## The register

### One register, several ways to see it

```
bit 63                              bit 0
┌───────────────────────────────────────┐
│          1 number of 64 bits          │
├───────────────────┬───────────────────┤
│      32 bits      │      32 bits      │  2 numbers, for example 16.16 fixed point
├─────────┬─────────┼─────────┬─────────┤
│  lane 3 │  lane 2 │  lane 1 │  lane 0 │  4 numbers of 16 bits: the usual case
├────┬────┼────┬────┼────┬────┼────┬────┤
│ b  │ b  │ b  │ b  │ b  │ b  │ b  │ b  │  8 bytes, for example pixels
└────┴────┴────┴────┴────┴────┴────┴────┘
```

The register itself does not "know" which of these it holds. The part that belongs to one number is called a **lane**. Lane 0 is at the lower end.

### Reading four numbers from a hexadecimal value

16 bits are exactly four hexadecimal digits. So a register with four numbers can be read by eye, four digits at a time:

```
0x 0007 012c 0064 0005
     │    │    │    └── lane 0:   5
     │    │    └─────── lane 1: 100   (0x0064)
     │    └──────────── lane 2: 300   (0x012c)
     └───────────────── lane 3:   7
```

> 💡 All pictures below are registers written this way. Each row is one register after one step. To the right is what it means.

### The addition, looked at closely

```
            lane 3    lane 2    lane 1    lane 0
         ┌─────────┬─────────┬─────────┬─────────┐
a        │   0007  │   012c  │   0064  │   0005  │  7, 300, 100, 5
b        │   0028  │   001e  │   0014  │   000a  │  40, 30, 20, 10
         ├─────────┼─────────┼─────────┼─────────┤
a + b    │   002f  │   014a  │   0078  │   000f  │  47, 330, 120, 15
         └─────────┴─────────┴─────────┴─────────┘
```

```asm
daddu   v0,a0,a1         # v0 = a0 + a1, all 64 bits: four additions
```

It works for the same reason as adding on paper: a column influences the next one only if it produces a carry. No sum here needs more than its four digits, so nothing is carried from one lane to the next, and the four additions do not notice each other.

---

## What the hardware does not do for us

A real SIMD unit keeps the lanes apart. Here nobody does, and three things can go wrong. Everything complicated in pseudo-SIMD code is there because of one of them.

**1. A result that is too large runs into the next lane.**

```
            lane 3    lane 2    lane 1    lane 0
         ┌─────────┬─────────┬─────────┬─────────┐
a        │   0007  │   012c  │   fffa  │   0005  │  7, 300, 65530, 5
b        │   0000  │   0000  │   000a  │   0000  │  0, 0, 10, 0
         ├─────────┼─────────┼─────────┼─────────┤
a + b    │   0007  │   012d  │   0004  │   0005  │  lane 1: 65540 = 10004 in hex, the 1 went to lane 2
         └─────────┴─────────┴─────────┴─────────┘
```

Lane 1 is wrong, and lane 2 is wrong too, although its own calculation was 300 + 0. No mask repairs this afterwards. The remedy is to know the largest possible result in advance and to leave enough room.

**2. A shift to the right brings in bits of the neighbour.** Shifting by 4 moves every hexadecimal digit one place to the right, across the borders of the lanes as well:

```
                lane 3    lane 2    lane 1    lane 0
             ┌─────────┬─────────┬─────────┬─────────┐
a            │   0007  │   012c  │   0064  │   0005  │  7, 300, 100, 5
a >> 4       │   0000  │   7012  │   c006  │   4000  │  the first digit of each lane came from the left
& 0fff each  │   0000  │   0012  │   0006  │   0000  │  0, 18, 6, 0: right
             └─────────┴─────────┴─────────┴─────────┘
```

The remedy is a mask that clears what came in: `(a >> 4) & 0x0fff0fff0fff0fff`.

**3. A negative number borrows from the next lane.** This one needs more explanation and has its own section, "Negative numbers".

| What a SIMD unit does | What we do instead |
|---|---|
| ends every carry at the border of the lane | leave enough room, so that there is no carry |
| shifts each lane by itself | shift the whole register, then mask |
| knows signs | add a constant that makes every number positive before looking at single lanes |
| compares, limits to 0..255 | subtract, look at the upper bit of each lane, make a mask from it |

---

## A first complete loop: eight pixels darker

Now the two lines from the beginning. The ordinary loop is `p[i] = p[i] * t / 256`, with `t` from 0 (black) to 256 (unchanged). Pixels are never negative, so only the first two problems matter.

**Step 1: make room.** `ld` loads eight pixels at once, one per byte. A product of a pixel and `t` can be as large as 255 * 256 = 65280 and needs 16 bits, so eight bytes side by side are too tight. The even bytes go to one register, the odd ones to another. Now every pixel has a lane, with a free byte above it.

**Step 2: multiply.** One multiplication is enough for four lanes, because the register is a sum, and a sum is multiplied term by term:

```
(a3 * 2^48 + a2 * 2^32 + a1 * 2^16 + a0) * t  =  a3*t * 2^48 + a2*t * 2^32 + a1*t * 2^16 + a0*t
```

**Step 3: divide by 256 and join.** Dividing a 16-bit number by 256 means taking its upper byte. For the even pixels that byte moves down (shift, then mask). For the odd ones it is already where the result belongs, and masking is enough.

With `t` = 160, `LOW` = `0x00ff00ff00ff00ff` and `HIGH` = `0xff00ff00ff00ff00`:

```
                          lane 3    lane 2    lane 1    lane 0
                       ┌────┬────┬────┬────┬────┬────┬────┬────┐
x                      │ 3c │ 00 │ 5a │ 0a │ 80 │ ff │ 28 │ c8 │  60, 0, 90, 10, 128, 255, 40, 200
                       ├────┴────┼────┴────┼────┴────┼────┴────┤
even = x & LOW         │   0000  │   000a  │   00ff  │   00c8  │  0, 10, 255, 200
even * t               │   0000  │   0640  │   9f60  │   7d00  │  four products from one dmult
(even * t >> 8) & LOW  │   0000  │   0006  │   009f  │   007d  │  / 256: the upper byte of each product
                       ├─────────┼─────────┼─────────┼─────────┤
odd = (x >> 8) & LOW   │   003c  │   005a  │   0080  │   0028  │  60, 90, 128, 40
odd * t                │   2580  │   3840  │   5000  │   1900  │  four products from the second dmult
odd * t & HIGH         │   2500  │   3800  │   5000  │   1900  │  / 256, and already in the right place
                       ├────┬────┼────┬────┼────┬────┼────┬────┤
both joined with |     │ 25 │ 00 │ 38 │ 06 │ 50 │ 9f │ 19 │ 7d │  37, 0, 56, 6, 80, 159, 25, 125
                       └────┴────┴────┴────┴────┴────┴────┴────┘
```

Check one of them: 200 * 160 / 256 = 125.

This is the machine code of both loops, as GCC 16 writes it for `-march=mips3 -O2`:

```asm
# ordinary loop: 7 instructions for ONE pixel
loop:
  lbu    v0,0(a0)        # load one pixel
  addiu  a0,a0,1         # p++
  mult   v0,a2           # pixel * t                       a2 = t
  mflo   v0              # fetch the product
  sra    v0,v0,0x8       # / 256
  bne    a0,a1,loop      # until the end                   a1 = end
  sb     v0,-1(a0)       # store (delay slot: still runs before the jump)
```

```asm
# pseudo-SIMD: 15 instructions for EIGHT pixels
loop:
  ld     v1,0(a3)        # x = eight pixels
  addiu  a3,a3,8         # p += 8
  and    a6,a4,v1        # even = x & LOW                  a4 = LOW
  dmult  a6,a5           # even * t: four products         a5 = t
  dsrl   v1,v1,0x8       # x >> 8
  and    v1,v1,a4        # odd = (x >> 8) & LOW
  mflo   v0              # fetch the four even products
  dsrl   v0,v0,0x8       # / 256 ...
  and    v0,v0,a4        # ... and away with what came from the lane above
  dmult  v1,a5           # odd * t: four more products
  mflo   v1
  and    v1,v1,t0        # upper bytes only: / 256         t0 = HIGH
  or     v0,v0,v1        # eight results
  bne    a7,a3,loop      # until the end                   a7 = end
  sd     v0,-8(a3)       # store all eight (delay slot)
```

That is 15 instructions instead of 56. On an O2 with an R10000 the time per pixel fell from 32.9 to 14.1 ns. That is a factor of 2.3, not of 3.7, mainly because each of the two `dmult` takes 10 cycles. The complete function, for any length and address, is under "Loops: start, middle and rest", and in the library as `psimd_fade()`.

> 💡 This is the pattern of nearly every pseudo-SIMD loop: load 8 bytes, spread them out, calculate once for all, bring the results to their places, store 8 bytes.

---

## Negative numbers

### The problem, in decimal

Write two numbers into one six-digit number, three digits each. As long as nothing is negative, adding works as before:

```
    300 005        300 and 5
  + 020 010         20 and 10
  = 320 015        320 and 15       right
```

Now 300 and -1. That is 300 thousands and minus one, or 300000 - 1:

```
    299 999        means 300 and -1, but the digits say 299 and 999
```

The lower number has **borrowed** 1 from the upper one. The total is still exact, and so is every further addition:

```
    299 999        300 and -1
  +     003          0 and 3
  = 300 002        300 and 2        right: the carry has paid the borrow back
```

So nothing is broken. Only *reading single digits* is not allowed while a negative number is inside. To read them, first add 500 to both numbers. Then none is negative any more, and nobody has to borrow:

```
    299 999
  + 500 500
  = 800 499        800 - 500 = 300,  499 - 500 = -1       right
```

Pseudo-SIMD does exactly this, with `0x8000` (32768) in place of 500. The constant with `0x8000` in every lane is called **BIAS**.

### The same in a register

```
                      lane 3    lane 2    lane 1    lane 0
                   ┌─────────┬─────────┬─────────┬─────────┐
the four numbers   │    -7   │   300   │    -1   │    5    │
                   ├─────────┼─────────┼─────────┼─────────┤
s, their sum form  │   fff9  │   012b  │   ffff  │   0005  │  012b is 299: lane 1 borrowed from lane 2
u = s + BIAS       │   7ff9  │   812c  │   7fff  │   8005  │  every lane is its number + 8000
                   └─────────┴─────────┴─────────┴─────────┘
```

This gives two ways to hold the same four numbers. Most mistakes in pseudo-SIMD code come from mixing them up.

| | Sum form | Separate form |
|---|---|---|
| What it is | the plain total `a3 * 2^48 + a2 * 2^32 + a1 * 2^16 + a0` | every lane by itself, 0 to 65535 |
| In the decimal example | 299 999 | 800 499 |
| Negative numbers | borrow from the lane above | cannot occur; each lane holds its number + 0x8000 |
| Good for | `+`, `-`, `<<`, multiplying by one number | `>>`, masking, comparing, rearranging, storing |
| How to get the other one | `u = s + BIAS` | `s = u - BIAS` |

**If no number is negative, both forms are the same,** and BIAS is not needed at all. Pixels from 0 to 255 are such a case; that is why the first loop had none.

### Numbers that come from memory

Four `short` loaded with one `ld` are in neither form if some are negative. Every lane is right by itself (two's complement), but nobody has borrowed anything. Adding in this state goes wrong:

```
                  lane 3    lane 2    lane 1    lane 0
               ┌─────────┬─────────┬─────────┬─────────┐
as in memory   │   fff9  │   012c  │   ffff  │   0005  │  -7, 300, -1, 5
+ 5 in lane 1  │   fff9  │   012d  │   0004  │   0005  │  lane 2 is 301: wrong
               ├─────────┼─────────┼─────────┼─────────┤
sum form       │   fff9  │   012b  │   ffff  │   0005  │  -7, 300, -1, 5
+ 5 in lane 1  │   fff9  │   012c  │   0004  │   0005  │  300 and 4: the carry paid the borrow back
               └─────────┴─────────┴─────────┴─────────┘
```

The way out is `x ^ BIAS`. Flipping the upper bit of a 16-bit number adds 0x8000 to it, without a carry into the next lane. This leads straight to the separate form, and the same operation leads back:

```
                ^ BIAS                        - BIAS
  in memory   ─────────►   separate form    ─────────►   sum form
              ◄─────────                    ◄─────────
                ^ BIAS                        + BIAS

  load             >>  &  compare                +  -  <<
  store            rearrange                     multiply by one number
```

### A complete example: adding signed numbers

`a[i] += b[i]` for `short`, where every sum fits into 16 bits:

```c
u = (x ^ BIAS) + (y ^ BIAS) - BIAS;       /* BIAS twice, minus once: once */
x = u ^ BIAS;                             /* separate form -> memory */
```

```
                lane 3    lane 2    lane 1    lane 0
             ┌─────────┬─────────┬─────────┬─────────┐
x            │   fff9  │   012c  │   ffff  │   0005  │  from memory: -7, 300, -1, 5
y            │   0028  │   001e  │   0014  │   000a  │  from memory: 40, 30, 20, 10
             ├─────────┼─────────┼─────────┼─────────┤
x ^ BIAS     │   7ff9  │   812c  │   7fff  │   8005  │  BIAS once
y ^ BIAS     │   8028  │   801e  │   8014  │   800a  │  BIAS once
both added   │   0022  │   014b  │   0014  │   000f  │  BIAS twice: nobody can read this, but it is exact
- BIAS       │   8021  │   814a  │   8013  │   800f  │  BIAS once: every lane is its number + 8000
^ BIAS       │   0021  │   014a  │   0013  │   000f  │  for memory: 33, 330, 19, 15
             └─────────┴─────────┴─────────┴─────────┘
```

```asm
loop:                    # a[i] += b[i], four at a time       v1 = BIAS
  ld     v0,0(a0)        # x = four numbers of a
  ld     a3,0(a1)        # y = four numbers of b
  addiu  a2,a2,-1        # one round less
  xor    v0,v1,v0        # x ^ BIAS: each lane + 0x8000
  xor    a3,v1,a3        # y ^ BIAS
  daddu  v0,v0,a3        # four additions, with BIAS in it twice
  dsubu  v0,v0,v1        # BIAS once
  xor    v0,v0,v1        # and none, as in memory
  sd     v0,0(a0)        # store four sums
  addiu  a1,a1,8
  bnez   a2,loop
  addiu  a0,a0,8         # delay slot
```

12 instructions for four numbers; the ordinary loop needs 7 for each one. The complete function is `psimd_add_short()`.

### Why the sum form may be trusted

`s` is an ordinary integer modulo 2^64, and adding, subtracting and multiplying are exact there. So the register always is the sum of the four *true* results, whatever happened on the way. The row "both added" above looks like garbage and is still exact.

Only when the lanes are taken apart does each number have to fit into its lane. A calculation may therefore pass through values that are too large, if nothing but additions, subtractions, left shifts and multiplications lies between: `(b << 8) + (a - b) * t` is right for pixels, although `(a - b) * t` alone can be -65280 (see "Multiplying by a variable").

---

## Recognizing pseudo-SIMD in code

In SSE the name of the instruction tells how the register is divided: `paddw` adds 16-bit words, `paddb` bytes. Here the instructions are the same as in any other program. **What gives the lanes away are the constants.**

| Constant | Name here | What it tells |
|---|---|---|
| `0x8000800080008000` | `BIAS` | four 16-bit lanes with negative numbers; `+`, `-` and `^` with it change the form |
| `0x0001000100010001` | `ONE` | after `>> 15`: one yes or no per lane, from a comparison. As a factor: the same number into all lanes |
| `0x00ff00ff00ff00ff` | `LOW` | bytes are spread out to lanes, or results limited to 0..255 |
| `0xff00ff00ff00ff00` | `HIGH` | upper bytes; as a test: is any number outside 0..255? |
| `0x0fff0fff0fff0fff`, `0x1fff1fff1fff1fff`, ... | | the mask after a right shift by 4, 3, ... |
| `0x0000ffff0000ffff`, `0xffff0000ffff0000` | `EVEN`, `ODD` | lanes 2 and 0, lanes 3 and 1: room for products, or an exchange of lanes |
| `0x7f7f7f7f7f7f7f7f`, `0x8080808080808080` | `L7`, `H1` | eight lanes of 8 bits |

The code below uses these names:

```c
typedef unsigned long long v4;
#define ALL4(x) ((v4) (x) * 0x0001000100010001ULL)   /* the same number in all lanes */
#define BIAS ALL4(0x8000)
#define ONE  ALL4(1)
#define LOW  ALL4(0x00FF)
#define HIGH ALL4(0xFF00)
#define EVEN 0x0000FFFF0000FFFFULL
#define ODD  0xFFFF0000FFFF0000ULL
```

These are all the MIPS instructions that matter:

| Instruction | What it does | In pseudo-SIMD |
|---|---|---|
| `ld`, `sd` | load, store 8 bytes; the address must be a multiple of 8 | four `short` or eight pixels |
| `lwu` | load 4 bytes, upper half 0 | four pixels |
| `daddu`, `dsubu` | add, subtract 64 bits | four additions |
| `dsll`, `dsrl` | shift 64 bits left, right; zeros come in | four shifts, for `dsrl` together with `and` |
| `and`, `or`, `xor` | bit by bit | masks, joining, BIAS of numbers in memory |
| `dmult`, `mflo` | multiply, fetch the lower 64 bits | four products with one factor |

**How to read an unknown block:**

1. **Look up the constants** in the table above. They give the width of the lanes and tell whether negative numbers occur.
2. **Look for the ordinary version.** After the fast loop there is nearly always one for the last few numbers. It does the same, one number at a time, and is easy to read.
3. **Follow one register with real numbers.** Draw it as four boxes, as in this text, and write one row per instruction.
4. **Ask for each row: which form is it in?** Before every `>>`, mask, comparison and store it has to be the separate one.

---

## Operations

Each one comes with the C code, and most with a calculated example. After them, "All operations at a glance" lists everything with the number of instructions.

`+`, `-` and `<<` take and give the sum form and need nothing else. This is where the gain comes from.

### Getting numbers in and out

**From variables to lanes and back:**

```c
v4 s = 0;                                 /* four variables to the sum form; x[3] ends in lane 3 */
for (i = 3; i >= 0; i--) s = (s << 16) + (v4) (long long) x[i];

s = ONE * (v4) (long long) start          /* a ramp: start, start + step, start + 2 * step, ... from lane 0 up */
  + 0x0003000200010000ULL * (v4) (long long) step;

x = (int) ((s + BIAS) >> (16 * i) & 0xFFFF) - 32768;      /* lane i of the sum form */
```

The casts to `long long` matter: a negative `int` has to be sign-extended to 64 bits. `unsigned int` in between would lose the borrow into the upper lanes.

**Four bytes to four lanes.** Copies are moved to the right places, and masks remove what is too much:

```c
x = (x | (x << 16)) & EVEN;
x = (x | (x << 8)) & LOW;
```

```
                   lane 3    lane 2    lane 1    lane 0
                ┌────┬────┬────┬────┬────┬────┬────┬────┐
x               │ 00 │ 00 │ 00 │ 00 │ 3c │ 00 │ 5a │ 0a │  four bytes from memory: 60, 0, 90, 10
x | (x << 16)   │ 00 │ 00 │ 3c │ 00 │ 7e │ 0a │ 5a │ 0a │  a copy two bytes further up
& EVEN          │ 00 │ 00 │ 3c │ 00 │ 00 │ 00 │ 5a │ 0a │  two bytes in each half
x | (x << 8)    │ 00 │ 3c │ 3c │ 00 │ 00 │ 5a │ 5a │ 0a │  a copy one byte further up
& LOW           │ 00 │ 3c │ 00 │ 00 │ 00 │ 5a │ 00 │ 0a │  one byte in each lane: 60, 0, 90, 10
                └────┴────┴────┴────┴────┴────┴────┴────┘
```

**And back.** The same steps in reverse; the result is in the lower 32 bits:

```c
x = (x | (x >> 8)) & EVEN;                /* 0..255 in each lane */
p = (unsigned int) (x | (x >> 16));
```

**Eight bytes need no unpacking.** `x & LOW` has the even bytes in four lanes and `(x >> 8) & LOW` the odd ones, as in the first loop: 3 instructions for eight pixels, against 6 for four with the code above. Calculate with both, then join them with `(odd << 8) | even`. That the neighbours are in different registers only matters if they are combined with each other.

**Byte order.** The first `short` in memory is in lane 3 on an SGI and in lane 0 on a PC:

```
                            lane 3    lane 2    lane 1    lane 0
                         ┌─────────┬─────────┬─────────┬─────────┐
on an SGI (big-endian)   │   x[0]  │   x[1]  │   x[2]  │   x[3]  │  the same order as in memory
on a PC (little-endian)  │   x[3]  │   x[2]  │   x[1]  │   x[0]  │  the other way round
                         └─────────┴─────────┴─────────┴─────────┘
```

The same holds for two 32-bit halves and for old code that writes two `short` with one 32-bit store. Quake 2's C code for the z buffer put the first of two values into the lower half. That is right on a PC. On an SGI it swaps all neighbours: no crash, only slightly wrong depths.

### Shifting right

Make the lanes separate, shift, clear what came from the lane above, and take off the bias. The shift has made the bias smaller as well: 0x8000 >> 4 is 0x0800.

```c
s = (((a + BIAS) >> n) & ALL4(0xFFFF >> n)) - ALL4(0x8000 >> n);       /* rounds down */
```

For `n` = 4:

```
                lane 3    lane 2    lane 1    lane 0
             ┌─────────┬─────────┬─────────┬─────────┐
a            │   fff9  │   012b  │   ffff  │   0005  │  sum form: -7, 300, -1, 5
+ BIAS       │   7ff9  │   812c  │   7fff  │   8005  │  every lane is its number + 8000
>> 4         │   07ff  │   9812  │   c7ff  │   f800  │  the first digit came from the lane above
& 0fff each  │   07ff  │   0812  │   07ff  │   0800  │  every lane is its result + 0800
- 0800 each  │   ffff  │   0011  │   ffff  │   0000  │  sum form: -1, 18, -1, 0
             └─────────┴─────────┴─────────┴─────────┘
```

```asm
ld     a2,0(a1)          # BIAS
ld     v1,40(a1)         # 0x0fff in each lane
ld     v0,48(a1)         # 0x0800 in each lane
daddu  a0,a0,a2          # separate form
dsrl   a0,a0,0x4         # shift all four
and    a0,a0,v1          # clear the bits of the neighbours
dsubu  v0,a0,v0          # sum form again
```

- It rounds down: -7 >> 4 is -1. To round to nearest, add `ALL4(1 << (n - 1))` together with BIAS, as one constant, if the numbers leave room for it.
- If the next step needs the separate form anyway, leave the last subtraction out and carry on with a bias of `0x8000 >> n`.
- If no number is negative, neither the addition nor the subtraction is needed: `(a >> n) & ALL4(0xFFFF >> n)`.

### Comparing and choosing

`a >= b` means that `a - b` is not negative. With BIAS added, "not negative" means 0x8000 or more, and that is bit 15 of the lane. From this one bit comes a mask, and the mask chooses:

```c
m = ((a - b + BIAS) >> 15) & ONE;         /* 1 where a >= b, otherwise 0 */
m = (m << 16) - m;                        /* 0xFFFF where a >= b: 0x10000 - 1 */
r = b ^ ((a ^ b) & m);                    /* a where m is 0xFFFF, b where it is 0; separate form */
```

```
                           lane 3    lane 2    lane 1    lane 0
                        ┌─────────┬─────────┬─────────┬─────────┐
a                       │   000a  │   00c8  │   005a  │   0000  │  10, 200, 90, 0
b                       │   0032  │   0064  │   005a  │   00ff  │  50, 100, 90, 255
                        ├─────────┼─────────┼─────────┼─────────┤
a - b + BIAS            │   7fd8  │   8064  │   8000  │   7f01  │  8000 and more where a >= b
m = (that >> 15) & ONE  │   0000  │   0001  │   0001  │   0000  │  1 where a >= b
m = (m << 16) - m       │   0000  │   ffff  │   ffff  │   0000  │  ffff where a >= b
b ^ ((a ^ b) & m)       │   0032  │   00c8  │   005a  │   00ff  │  a or b: 50, 200, 90, 255
                        └─────────┴─────────┴─────────┴─────────┘
```

In the last line, `b ^ (a ^ b)` is `a`, and `b ^ 0` is `b`. No jump is needed, and every lane decides for itself.

### Limiting to 0..255

First negative numbers become 0, then everything above 255 becomes 255:

```c
v4 f = a + BIAS;                          /* bit 15 of a lane: the number is not negative */
v4 t = f & BIAS;                          /* that bit alone */
f &= t - (t >> 15);                       /* the number itself, or 0; separate form */
t = f & ALL4(0x0100);                     /* above 255? only bit 8 can be set, for numbers up to 511 */
f = (f | (t - (t >> 8))) & LOW;
```

```
                      lane 3    lane 2    lane 1    lane 0
                   ┌─────────┬─────────┬─────────┬─────────┐
f = a + BIAS       │   80ff  │   812c  │   8064  │   7fec  │  a = 255, 300, 100, -20
t = f & BIAS       │   8000  │   8000  │   8000  │   0000  │  8000 where the number is not negative
t - (t >> 15)      │   7fff  │   7fff  │   7fff  │   0000  │  8000 - 1 = 7fff: a mask from one bit
f &= that          │   00ff  │   012c  │   0064  │   0000  │  bias gone, negative number 0: 255, 300, 100, 0
                   ├─────────┼─────────┼─────────┼─────────┤
t = f & 0100 each  │   0000  │   0100  │   0000  │   0000  │  0100 where the number is above 255
t - (t >> 8)       │   0000  │   00ff  │   0000  │   0000  │  0100 - 1 = 00ff
(f | that) & LOW   │   00ff  │   00ff  │   0064  │   0000  │  255, 255, 100, 0
                   └─────────┴─────────┴─────────┴─────────┘
```

The trick in both halves is the same: a single bit minus itself shifted down gives a run of ones below it. 0x8000 becomes the mask 0x7fff, 0x0100 becomes 0x00ff. An `and` with the first mask keeps a number (without its bias) or clears it. An `or` with the second one sets all bits of a number that is too large.

If numbers above 511 are possible, bit 8 alone does not tell. Replace the last two lines by a test that carries into bit 15 for everything from 256 up:

```c
t = (f + ALL4(0x7F00)) & BIAS;            /* 0x7F00 + 256 = 0x8000 */
f = (f | (t - (t >> 15))) & LOW;
```

> 💡 **Test first, limit rarely.** `(a | b | c) & HIGH` tells for twelve numbers at once whether any is below 0 or above 255. Take the limiting path only then. The test may be made on the sum form: a borrow can only come from a negative lane, and that lane sets its own upper bits.

### Adding with a limit of 16 bits: sound

Two loud sound samples, 30000 and 10000, give 40000, and that is no `short` any more. Cut to 16 bits it becomes -25536, which is heard as a crack. So the sum has to stop at 32767 and -32768.

The way of "Limiting to 0..255" fails here: it needs the right sum in the lane first, and this one needs 17 bits. Instead, each lane is added modulo 65536, and afterwards the signs tell where that went wrong: **the sum went over where it has another sign than both numbers.** `a` and `b` are in two's complement, as they come from memory:

```c
s = ((a & ALL4(0x7FFF)) + (b & ALL4(0x7FFF))) ^ ((a ^ b) & BIAS);     /* no carry leaves a lane */
over = (a ^ s) & (b ^ s) & BIAS;
if (over) {                               /* rare: one test for four numbers */
  m = (over - (over >> 15)) | over;       /* 0xFFFF where it went over */
  end = ALL4(0x7FFF) + ((a >> 15) & ONE); /* 0x7FFF, or 0x8000 where a is negative */
  s ^= (s ^ end) & m;                     /* that instead of the sum */
}
```

```
                        lane 3    lane 2    lane 1    lane 0
                     ┌─────────┬─────────┬─────────┬─────────┐
a                    │   7530  │   8ad0  │   03e8  │   fffb  │  in memory form: 30000, -30000, 1000, -5
b                    │   2710  │   d8f0  │   f448  │   0007  │  10000, -10000, -3000, 7
                     ├─────────┼─────────┼─────────┼─────────┤
s                    │   9c40  │   63c0  │   f830  │   0002  │  each sum modulo 65536: -25536, 25536, -2000, 2
over                 │   8000  │   8000  │   0000  │   0000  │  8000 where the sum went over
m                    │   ffff  │   ffff  │   0000  │   0000  │  ffff where the sum went over
end                  │   7fff  │   8000  │   7fff  │   8000  │  7fff, or 8000 where a is negative
s ^ ((s ^ end) & m)  │   7fff  │   8000  │   f830  │   0002  │  32767, -32768, -2000, 2
                     └─────────┴─────────┴─────────┴─────────┘
```

The first line leaves the upper bit of every lane out of the addition, so that no carry can go into the next lane, and puts it back with `^`. BIAS is only a mask here.

> 💡 **Volumes in stereo.** A sample times its volume needs 24 bits, so the lanes go to two registers as in "Multiplying by a constant with a fraction". In stereo sound the samples alternate: left, right, left, right. One of the two registers then holds the left channel and the other the right one, and each can have its own volume. This is `psimd_scale2()`.

**Measure before you believe it.** Adding with the limit is a clear gain. Multiplying by the volumes is not: the two `dmult` take about as long as the four `mult` of the ordinary loop, and at addresses that are not multiples of 8 the lanes even lost (62.5; the library no longer has that loop). Quiet sound on an O2 with an R10000, in ns per sample, GCC 16 with `-march=mips3`:

| | Ordinary loop | Four lanes, multiples of 8 | Four lanes, any address |
|---|---:|---:|---:|
| Full volume, only adding and limiting | 48.9 | **15.9** | 25.5 |
| With two volumes | 48.7 | 47.4 | 62.5 |

So `psimd_mix_audio()` has a loop of its own for full volume, and takes the lanes for a voice with volumes only at multiples of 8. [audio.c](../examples/audio.c) mixes three voices with it.

### Larger, smaller, absolute value

```c
/* the first three lines of the code above: P(d) = d where d is positive, otherwise 0 (5 instructions) */
larger  = b + P(a - b);
smaller = a - P(a - b);

u = ALL4(0x7FFF) - a;  n = (u >> 15) & ONE;       /* 1: negative */
absolute = (u ^ (ALL4(0x7FFF) + n)) + n;
```

`larger` and `smaller` need the difference `a - b` within -32768..32767. For the absolute value, `u` is `32767 - a` in separate form. Where the number is not negative, `u ^ 0x7FFF` is `32767 - u`, the number itself. Where it is negative, `u ^ 0x8000` is `u - 32768`, and 1 more is the number without its sign. No step carries into another lane.

### Multiplying by a variable

One `dmult` multiplies all four lanes by the same number, as in the first loop. Two cases need nothing else:

```c
s = a * (v4) (long long) f;                       /* sum form; each |a * f| < 32768 */
x = ((x * t) >> 8) & LOW;                         /* pixels 0..255 times t / 256, t from 0 to 256 */
```

In the second, a product can be 65280. That is too large for a signed lane, but no number is negative, so the lane has all 16 bits for it.

**Mixing two pictures** takes one multiplication, not two, because `a * t + b * (256 - t)` is `b * 256 + (a - b) * t`:

```c
x = (((b << 8) + (a - b) * (v4) (long long) t) >> 8) & LOW;      /* a, b 0..255 in lanes; t 0..256 */
```

`(a - b) * t` does not fit into signed lanes, but it is never taken apart. The sum of both terms is between 0 and 65280 in every lane, and only that is shifted.

Different factors for the lanes (`pmullw` of two registers) cannot be had cheaply: take the numbers apart and multiply one by one.

### Multiplying by a constant with a fraction

`a * 362 / 256` multiplies by 1.414. The product of a 16-bit number and 362 needs up to 26 bits, more than a lane has. So lanes 2 and 0 go to one register and lanes 3 and 1 to another. Each number then has 32 bits of room, and only the middle 16 bits of each product are kept:

```c
#define UNBIAS(c) ((v4) ((1 << 23) - (c) * 32768) * 0x0000000100000001ULL)

/* r = a * c / 256, rounded down */
v4 u = a + BIAS, e = u & EVEN, o = (u >> 16) & EVEN;
e = TIMES_C(e) + UNBIAS(c);
o = TIMES_C(o) + UNBIAS(c);
r = (((e >> 8) & EVEN) | ((o << 8) & ODD)) - BIAS;
```

```
                         lane 3    lane 2    lane 1    lane 0
                      ┌─────────┬─────────┬─────────┬─────────┐
u = a + BIAS          │   8064  │   7fce  │   8007  │   7ed4  │  a = 100, -50, 7, -300
                      ├─────────┼─────────┼─────────┼─────────┤
e = u & EVEN          │   0000  │   7fce  │   0000  │   7ed4  │  lanes 2 and 0, with 32 bits of room each
                      ├─────────┴─────────┼─────────┴─────────┤
e * c + UNBIAS        │     00 7fb9 4c    │     00 7e57 c8    │  result + 8000 in the middle 16 bits
                      ├─────────┬─────────┼─────────┬─────────┤
o = (u >> 16) & EVEN  │   0000  │   8064  │   0000  │   8007  │  lanes 3 and 1
                      ├─────────┴─────────┼─────────┴─────────┤
o * c + UNBIAS        │     00 808d 68    │     00 8009 e6    │  the same
                      ├─────────┬─────────┼─────────┬─────────┤
middle parts joined   │   808d  │   7fb9  │   8009  │   7e57  │  every lane is its result + 8000
- BIAS                │   008c  │   ffb9  │   0008  │   fe57  │  sum form: 141, -71, 9, -425
                      └─────────┴─────────┴─────────┴─────────┘
```

- **UNBIAS** corrects the bias. A field holds `(a + 32768) * c`, which is `a * c + 32768 * c`. After the division by 256 there should be exactly one BIAS left, so the field must hold `a * c + 32768 * 256`. UNBIAS is the difference: `32768 * 256` (that is `1 << 23`) minus `32768 * c`. The `(v4)` cast of the negative `int` must sign-extend, as it does here.
- **TIMES_C** is a multiplication written as shifts and additions, for example `362 * x = (x + (45 * x << 2)) << 1` with `45 * x = y + (y << 3)`, `y = x + (x << 2)`. `dmult` also works, but is slow on these processors.
- The result has to fit into 16 bits: `|a * c / 256| < 32768`.
- For a negative constant use `0 - TIMES_C(x)` and UNBIAS of the negative constant.
- Halve an even constant. 362 / 256 is 181 / 128: `TIMES_C` loses its last shift, UNBIAS becomes `(1 << 22) - 181 * 32768`, and the last line `(((e >> 7) & EVEN) | ((o << 9) & ODD)) - BIAS`. That makes 24 instructions instead of 26.

A cheaper, inexact variant keeps all four lanes and adds shifted copies (`a + (a >> 2) + ...`, each shift with its mask). Each shift rounds down, so the result is a little too small. In a JPEG decoder this made only 5 % of difference in time and changed 10 % of the samples by 1. Prefer the exact one, because it can be tested for equality.

If the product fits into 16 bits (`|a * c| < 32768`), none of this is needed. `TIMES_C(a)`, or `a * c`, on the sum form gives four exact products at once.

### A fraction up to 1, with the four lanes kept together

For a constant from 0 to 256 the lanes need not go to two registers. Each lane is taken apart into its two bytes instead, `u = 256 * h + l`, so that `u * c / 256` is `h * c + l * c / 256`. Both products are at most 255 * 256, and so each fits into the lane it is in:

```c
/* r = a * c / 256, rounded down; c from 0 to 256 */
v4 u = a + BIAS, h = (u >> 8) & LOW, l = u & LOW;
r = TIMES_C(h) + ((TIMES_C(l) >> 8) & LOW) - ALL4(128 * c);
```

The picture has `c = 106`:

```
                         lane 3    lane 2    lane 1    lane 0
                      ┌─────────┬─────────┬─────────┬─────────┐
u = a + BIAS          │   8064  │   7fce  │   8007  │   7ed4  │  a = 100, -50, 7, -300
                      ├─────────┼─────────┼─────────┼─────────┤
h = (u >> 8) & LOW    │   0080  │   007f  │   0080  │   007e  │  the upper byte of each lane
h * c                 │   3500  │   3496  │   3500  │   342c  │  at most 255 * 256, so it fits
                      ├─────────┼─────────┼─────────┼─────────┤
l = u & LOW           │   0064  │   00ce  │   0007  │   00d4  │  the lower byte
l * c                 │   2968  │   554c  │   02e6  │   57c8  │  the same
(l * c >> 8) & LOW    │   0029  │   0055  │   0002  │   0057  │  divided by 256, rounded down
                      ├─────────┼─────────┼─────────┼─────────┤
h * c + that          │   3529  │   34eb  │   3502  │   3483  │  every lane is its result + 128 * c, here + 3500
- 128 * c each        │   0028  │   ffeb  │   0001  │   ff83  │  sum form: 41, -21, 2, -125
                      └─────────┴─────────┴─────────┴─────────┘
```

- **It is exact.** `h * c` is a whole number, so rounding `l * c / 256` down rounds the whole result down.
- **`ALL4(128 * c)`** takes the bias off. `u` is `a + 32768`, and that adds `32768 * c / 256` to the result, which is `128 * c` without a remainder.
- **A negative constant** has to round the other way before the sign changes. With `c` as the positive value: `r = ALL4(128 * c) - (TIMES_C(h) + (((TIMES_C(l) + LOW) >> 8) & LOW));`
- **A larger constant is a whole number and a fraction**, and the whole part is exact anyway. These are the constants of the fast inverse DCT of JPEG:

  | Factor | As a fraction | Written as |
  |---|---|---|
  | 1.082 | 277 / 256 | `a + fraction(a, 21)` |
  | 1.414 | 362 / 256 | `a + fraction(a, 106)` |
  | 1.848 | 473 / 256 | `(a << 1) + fraction(a, -39)` |
  | 2.613 | 669 / 256 | `a * 3 + fraction(a, -99)` |

  The result still has to fit into a lane.
- **In the library** this is `psimd_fraction(k, a, c)`, and `TIMES_C` is `psimd_times(x, c)`: shifted copies that are added up, so that the compiler cannot take `dmult` for it. With `-mtune=r5000` GCC 16 does that for 106 and for 362. `psimd_times` takes the shortest of four ways to write the constant:

  | Way | Example | Instructions |
  |---|---|---:|
  | one copy for each bit that is set | 106 = 64 + 32 + 8 + 2 | 7 |
  | the next number, minus `x` | 39 = 40 - 1: `(x << 3) + (x << 5) - x` | 4 instead of 6 |
  | 256, minus the rest | 224 = 256 - 32: `(x << 8) - (x << 5)` | 3 instead of 5 |
  | a smaller constant times 3, 5, 9, 17, 33 or 65 | 99 = 33 * 3: `y = x + (x << 5); y + (y << 1)` | 4 instead of 6 |
- **Numbers that keep their bias.** `psimd_fraction_down(k, u, c)` and `psimd_fraction_up(k, u, c)` are the middle of the picture alone: `u * c / 256`, rounded down or up, for a `u` that has the bias on already. The result has `128 * c` too much in every lane. Code that goes through several such steps takes all of it off with one constant of its own. The inverse DCT of the JPEG decoder is written like that. Its `a * 362 / 256` is `psimd_fraction_down(k, u, 106) + u - M362`, and `M362` is the bias that `+ u` brings and `128 * 106` in one number.

`a * 362 / 256` for four numbers, in a loop over 1024 registers that stay in the cache:

| | Instructions a round | R10000, 195 MHz | R5000, 200 MHz |
|---|---:|---:|---:|
| `psimd_scale(k, a, 362)`, as GCC compiles it: two `dmult` | 21.5 | 110.4 ns | 169.2 ns |
| `a + psimd_fraction(k, a, 106)` | 27.8 | 74.7 ns | 143.6 ns |

MIPSpro 7.4.4m makes no difference between the two on the R10000 (96 and 95 ns). On the R5000 it has the second one ahead for this constant (190 and 160 ns) and level for 473 / 256 (159 and 160 ns).

In the JPEG decoder of "When it pays" the version with two registers was already written with shifts. Changing it to this one took about 2 % off the whole decoding time.

### Transposing 4x4

Four registers hold the rows of a 4x4 block, and the next step needs its columns:

```c
#define LOWER 0x00000000FFFFFFFFULL
/* rows a, b, c, d; the upper end of a register is column 0. Afterwards a, b, c, d are the columns 0, 1, 2, 3 */
t = ((b >> 16) ^ a) & EVEN;   a ^= t;   b ^= t << 16;
t = ((d >> 16) ^ c) & EVEN;   c ^= t;   d ^= t << 16;
t = ((c >> 32) ^ a) & LOWER;  a ^= t;   c ^= t << 32;
t = ((d >> 32) ^ b) & LOWER;  b ^= t;   d ^= t << 32;
```

```
       lane 3    lane 2    lane 1    lane 0
    ┌─────────┬─────────┬─────────┬─────────┐
a   │   00a0  │   00a1  │   00a2  │   00a3  │  before: the rows a0 to a3, b0 to b3, ...
b   │   00b0  │   00b1  │   00b2  │   00b3  │
c   │   00c0  │   00c1  │   00c2  │   00c3  │
d   │   00d0  │   00d1  │   00d2  │   00d3  │
    └─────────┴─────────┴─────────┴─────────┘

    ┌─────────┬─────────┬─────────┬─────────┐
a   │   00a0  │   00b0  │   00a2  │   00b2  │  after lines 1 and 2: pairs exchanged
b   │   00a1  │   00b1  │   00a3  │   00b3  │
c   │   00c0  │   00d0  │   00c2  │   00d2  │
d   │   00c1  │   00d1  │   00c3  │   00d3  │
    └─────────┴─────────┴─────────┴─────────┘

    ┌─────────┬─────────┬─────────┬─────────┐
a   │   00a0  │   00b0  │   00c0  │   00d0  │  after lines 3 and 4: halves exchanged
b   │   00a1  │   00b1  │   00c1  │   00d1  │
c   │   00a2  │   00b2  │   00c2  │   00d2  │
d   │   00a3  │   00b3  │   00c3  │   00d3  │
    └─────────┴─────────┴─────────┴─────────┘
```

Each line exchanges a part of one register with another part of a second one. `t` has the bits in which the two parts differ, and XORing it into both sides exchanges them. The first line exchanges lanes 2 and 0 of `a` with lanes 3 and 1 of `b`, the third the lower half of `a` with the upper half of `c`.

It takes separate form only. Add BIAS before it, and count the bias in what follows instead of removing it (see "Keeping track of the bias").

### Joining bytes into 32-bit pixels

With red, green and blue as 0..255 in the four lanes of three registers, this makes four pixels `B << 16 | G << 8 | R` in two registers:

```c
r |= g << 8;
t = ((r >> 16) ^ b) & EVEN;                      /* an exchange, as in the transposition */
p = b ^ t;                                       /* lanes 3 and 1 */
q = r ^ (t << 16);                               /* lanes 2 and 0 */
```

```
                lane 3    lane 2    lane 1    lane 0
             ┌────┬────┬────┬────┬────┬────┬────┬────┐
r            │ 00 │ R3 │ 00 │ R2 │ 00 │ R1 │ 00 │ R0 │  red, 0..255 in each lane
g            │ 00 │ G3 │ 00 │ G2 │ 00 │ G1 │ 00 │ G0 │  green
b            │ 00 │ B3 │ 00 │ B2 │ 00 │ B1 │ 00 │ B0 │  blue
             ├────┼────┼────┼────┼────┼────┼────┼────┤
r |= g << 8  │ G3 │ R3 │ G2 │ R2 │ G1 │ R1 │ G0 │ R0 │  green moved into the empty bytes
             ├────┼────┼────┼────┼────┼────┼────┼────┤
p            │ 00 │ B3 │ G3 │ R3 │ 00 │ B1 │ G1 │ R1 │  pixels 3 and 1
q            │ 00 │ B2 │ G2 │ R2 │ 00 │ B0 │ G0 │ R0 │  pixels 2 and 0
             └────┴────┴────┴────┴────┴────┴────┴────┘
```

**24-bit pixels** have no empty byte: eight of them are 24 bytes, three registers. Load eight reds, eight greens and eight blues, or calculate them, as even and odd bytes. `re`, `ge` and `be` are the colours of the pixels 0, 2, 4 and 6, and `ro`, `go` and `bo` those of 1, 3, 5 and 7:

```c
a = re << 8 | ge;  b = be << 8 | ro;  c = go << 8 | bo;       /* the bytes in pairs, as they are needed */
p = (a & ODD) | ((b >> 16) & EVEN);
q = (c & ODD) | (a & EVEN);
r = ((b << 16) & ODD) | (c & EVEN);
```

```
                 ┌────┬────┬────┬────┬────┬────┬────┬────┐
a = re << 8 | ge │ R0 │ G0 │ R2 │ G2 │ R4 │ G4 │ R6 │ G6 │  red and green of the pixels 0, 2, 4, 6
b = be << 8 | ro │ B0 │ R1 │ B2 │ R3 │ B4 │ R5 │ B6 │ R7 │  their blue, and red of 1, 3, 5, 7
c = go << 8 | bo │ G1 │ B1 │ G3 │ B3 │ G5 │ B5 │ G7 │ B7 │  green and blue of 1, 3, 5, 7
                 ├────┼────┼────┼────┼────┼────┼────┼────┤
p                │ R0 │ G0 │ B0 │ R1 │ R4 │ G4 │ B4 │ R5 │  the first and the fourth word of the picture
q                │ G1 │ B1 │ R2 │ G2 │ G5 │ B5 │ R6 │ G6 │  the second and the fifth
r                │ B2 │ R3 │ G3 │ B3 │ B6 │ R7 │ G7 │ B7 │  the third and the sixth
                 └────┴────┴────┴────┴────┴────┴────┴────┘
```

Each half of `p`, `q` and `r` is one 32-bit word of the picture. Store the upper halves of the three first, then the lower ones. This has 26 instructions for eight pixels, the six stores among them; storing 24 bytes one by one has 24, but each of them has to be taken out of its lane first. In the library it is `psimd_store_rgb24`, for both byte orders.

### All operations at a glance

All were checked against plain C, on the PC with 4 million random inputs each and with fewer on IRIX. "Instr." is what GCC 16 makes of it for `-march=mips3`, without loading the constants. "Function" is the name in the library, without its prefix `psimd_`. A real SIMD unit takes one instruction for each, except where noted.

| Operation | Function | SSE2 name | C | Instr. |
|---|---|---|---|---|
| Add, subtract | `+`, `-` | `paddw`, `psubw` | `a + b`, `a - b` | 1 |
| Shift left by n | `<<` | `psllw` | `a << n` | 1 |
| Shift right by n, rounding down | `shr` | `psraw` | `(((a + BIAS) >> n) & ALL4(0xFFFF >> n)) - ALL4(0x8000 >> n)` | 4 |
| 0xFFFF where bit 15 is set, otherwise 0 (separate form) | `mask15` | `psraw` by 15 | `m = (u >> 15) & ONE; m = (m << 16) - m;` | 4 |
| Negative numbers become 0 | `positive` | `pmaxsw` with 0 | see above | 5 |
| Limit to 0..255, for numbers up to 511 | `limit511` | `pmaxsw`, `pminsw` | see above | 10 |
| Limit to 0..255, for any number | `limit` | `packuswb` | see above | 11 |
| Add, limited to -32768..32767 (as in memory) | `add_sat` | `paddsw` | see above | 10 + branch, 9 more if it limits |
| Subtract, limited to -32768..32767 (as in memory) | `sub_sat` | `psubsw` | as `add_sat`, with the difference of "Eight lanes of 8 bits" | 9 + branch, 9 more if it limits |
| Add, subtract modulo 65536, any numbers (as in memory) | `add16`, `sub16` | `paddw`, `psubw` | see "Eight lanes of 8 bits" | 6 |
| Is any number outside 0..255? | `outside255` | `packuswb`, compare | `a & HIGH` is not 0 | 1 + branch |
| Multiply by a constant c, divide by 256 | `scale` | two or more | see above | 26 for c = 362, 24 as 181 / 128 |
| Multiply by two factors, one for lanes 3 and 1, one for 2 and 0, divide by 256 | `scale2` | several | see above | 16, two of them `dmult` |
| Multiply by a constant c from -256 to 256, divide by 256 | `fraction` | `pmulhw` | see above | 22 for c = 106, 16 for c = 21 |
| Combine two registers of bytes in 16-bit lanes | `join_bytes` | `packuswb` | `(a << 8) \| b` (both 0..255) | 2 |
| Four bytes to four lanes | `bytes_to_lanes` | `punpcklbw` with 0 | `a = (a \| (a << 16)) & EVEN; a = (a \| (a << 8)) & LOW;` | 6 |
| Four lanes of 0..255 to four bytes | `lanes_to_bytes` | `packuswb` | `a = (a \| (a >> 8)) & EVEN; a \|= a >> 16;` | 5 |
| 1 where a >= b, otherwise 0 | `ge` | `pcmpgtw` | `((a - b + BIAS) >> 15) & ONE` | 4 |
| 1 where a differs from b (separate form) | `ne` | `pcmpeqw` | `d = a ^ b; ((d \| ((d \| BIAS) - ONE)) >> 15) & ONE` | 6 |
| a where m is 0xFFFF, b where m is 0 (separate form) | `select` | `pand`, `pandn`, `por` | `b ^ ((a ^ b) & m)` | 3 |
| Larger, smaller of a and b | `max`, `min` | `pmaxsw`, `pminsw` | see above | 7 |
| Absolute value | `abs` | `pabsw` (SSSE3) | see above | 6 |
| Average, rounded down (separate form) | `avg` | none | `(a & b) + (((a ^ b) >> 1) & ALL4(0x7FFF))` | 5 |
| Average, rounded up (separate form) | `avg_up` | `pavgw` | `(a \| b) - (((a ^ b) >> 1) & ALL4(0x7FFF))` | 5 |
| 0x8000 where a >= b, any numbers (as in memory) | `ge16` | `pcmpgtw` | see "Eight lanes of 8 bits" | 8 |
| Larger, smaller of any a and b (as in memory) | `max16`, `min16` | `pmaxsw`, `pminsw` | see "Eight lanes of 8 bits" | 13 |
| Divide by 255, rounded to the nearest, for 0 to 65025 | `div255` | several | `t = a + ALL4(128); ((t + ((t >> 8) & LOW)) >> 8) & LOW` | 7 |
| Multiply by a variable, four products that fit into the lanes | `mul` | `pmullw` | `a * (v4) (long long) f` | 2, one a `dmult` |
| Mix two pictures, `(a * t + b * (256 - t)) / 256` | `mix_pixels` | several | see above | 7, one a `dmult` |
| Sum of the four numbers (separate form, sum below 65536) | `total` | several | `t = a + (a >> 32); t += t >> 16; sum = t & 0xFFFF;` | 5 |
| Sums of neighbours: lanes 3 + 2 and lanes 1 + 0, in 32 bits each (separate form) | `add_pairs` | `pmaddwd` with 1 | `(a & EVEN) + ((a >> 16) & EVEN)` | 4 |
| Bit 15 of the four lanes as four bits | `movemask4` | `pmovmskb` | `f >>= 15; f \|= f >> 15; f \|= f >> 30; f & 15` | 6 |
| Exchange lane 3 with 2 and lane 1 with 0 | `swap_pairs` | `pshuflw` | `((a >> 16) & EVEN) \| ((a & EVEN) << 16)` | 5 |
| Exchange the two halves | `swap_halves` | `pshuflw` | `(a << 32) \| (a >> 32)` | 3 |
| The four lanes in the opposite order | `reverse4` | `pshuflw` | both, one after the other | 8 |
| Exchange the two bytes of each lane | `swap_bytes16` | several | `((a >> 8) & LOW) \| ((a & LOW) << 8)` | 5 |
| Transpose 4x4 | `transpose` | 8 unpacks (MMX) | see above | 24 |

Three of these are not explained above:

- **Sum of the four numbers:** `a + (a >> 32)` adds the upper half to the lower one, so that lanes 1 and 0 hold `a3 + a1` and `a2 + a0`. The second step adds these two, and the mask takes lane 0. The upper lanes contain leftovers.
- **Dividing by 255** is what blending with an alpha of 0 to 255 needs. 1/255 is 257/65536 with an error of 1/65536 of itself, and `t * 257 / 65536` is `(t + t / 256) / 256`. For every number from 0 to 255 * 255 this gives the exact result. All of them were tried.
- **a differs from b:** `d` is 0 where they are equal. `(d | BIAS) - ONE` keeps bit 15 unless the lower 15 bits of `d` are all 0, and `d` itself supplies the case where only bit 15 differs. BIAS is set first so that the subtraction never has to borrow from the lane above.

The sum of the four numbers is also `(a * ONE) >> 48`, in 3 instructions. One of them is a `dmult`, and on an R10000 that form took 46 ns against 12 ns for the one in the table.

---

## Lanes of other widths

Nothing fixes the width at 16 bits. The rules stay the same: enough room for every result, and masks wherever bits would cross a border that they must not cross.

### Eight lanes of 8 bits

A pixel fills its byte: 0 to 255 is everything a byte can hold. There is no room for a carry and none for a sign. Two ways lead out of this:

- **Give the numbers room.** Take every second byte into 16-bit lanes, as in the first loop. Then everything of the chapter "Operations" works, but there are two registers to calculate with instead of one.
- **Stay with eight bytes and work out the bit that has no room.** This section shows how. It is the better way for adding, comparing, limiting and averaging, but it does not help with multiplying.

```c
#define L7   0x7F7F7F7F7F7F7F7FULL        /* the lower seven bits of every byte */
#define H1   0x8080808080808080ULL        /* the upper bit */
#define ONE8 0x0101010101010101ULL
#define ALL8(x) ((v4) (x) * ONE8)         /* the same number in all eight bytes */
```

#### Adding and subtracting modulo 256

```c
s   = (a & L7) + (b & L7);                /* the upper bits stay out of the addition */
sum = s ^ ((a ^ b) & H1);                 /* and are added by themselves; 6 instructions */
```

```
                        ┌────┬────┬────┬────┬────┬────┬────┬────┐
a                       │ c8 │ 10 │ 80 │ ff │ 00 │ 64 │ 7f │ 3c │  200, 16, 128, 255, 0, 100, 127, 60
b                       │ 64 │ 20 │ 80 │ 01 │ 05 │ c8 │ 01 │ 3c │  100, 32, 128, 1, 5, 200, 1, 60
                        ├────┼────┼────┼────┼────┼────┼────┼────┤
s = (a & L7) + (b & L7) │ ac │ 30 │ 00 │ 80 │ 05 │ ac │ 80 │ 78 │  at most 7f + 7f = fe: nothing leaves a byte
(a ^ b) & H1            │ 80 │ 00 │ 00 │ 80 │ 00 │ 80 │ 00 │ 00 │  the two upper bits added, without a carry
s ^ that                │ 2c │ 30 │ 00 │ 00 │ 05 │ 2c │ 80 │ 78 │  44, 48, 0, 0, 5, 44, 128, 120
                        └────┴────┴────┴────┴────┴────┴────┴────┘
```

Without the upper bits no sum can be larger than `fe`, so nothing is carried into the next byte. `^` puts the upper bits back in, because adding single bits without a carry is an exclusive or. The third byte shows what is lost: 128 + 128 is 256, and 0 stays.

Subtracting works the same way. The upper bit of `a` is set and that of `b` is left out, so that no byte has to borrow. Then the upper bit is put right:

```c
t          = (a | H1) - (b & L7);
difference = t ^ ~((a ^ b) | L7);         /* 6 instructions */
```

#### The ninth bit

The sum above is wrong for 200 + 100, and the byte does not say so. The missing information is the carry, a ninth bit. The same bit answers which of two bytes is larger. It can be worked out from three bits that are there: the upper bits of `a` and `b`, and the upper bit of `s` or `t`, which tells what the lower seven bits did.

| Upper bit of a | of b | Is there a carry? | Is a >= b? |
|---|---|---|---|
| 0 | 0 | no: at most 127 + 127 | as the lower bits say: `t` |
| 1 | 1 | yes: at least 128 + 128 | as the lower bits say: `t` |
| 0 | 1 | if the lower bits carried: `s` | no |
| 1 | 0 | if the lower bits carried: `s` | yes |

Both columns have the same form. If the upper bits are the same, one source decides, and if they differ, the other. "x, but y where m is 1" is `x ^ ((x ^ y) & m)`, the choosing from "Comparing and choosing", and `a ^ b` is the `m` here:

```c
carry = (a ^ ((a ^ s) & (a ^ b))) & H1;   /* a's bit where they are the same, s where they differ */
ge    = (t ^ ((t ^ a) & (a ^ b))) & H1;   /* t where they are the same, a's bit where they differ */
```

**Adding with a limit of 255.** Where there was a carry, the byte becomes `ff`. This continues the picture above:

```c
sum |= (carry << 1) - (carry >> 7);       /* 14 instructions altogether */
```

```
                            ┌────┬────┬────┬────┬────┬────┬────┬────┐
s ^ ((a ^ b) & H1)          │ 2c │ 30 │ 00 │ 00 │ 05 │ 2c │ 80 │ 78 │  the sum modulo 256, as above
carry                       │ 80 │ 00 │ 80 │ 80 │ 00 │ 80 │ 00 │ 00 │  80 where the sum is above 255
(carry << 1) - (carry >> 7) │ ff │ 00 │ ff │ ff │ 00 │ ff │ 00 │ 00 │  100 - 1 = ff: a mask
both joined with |          │ ff │ 30 │ ff │ ff │ 05 │ ff │ 80 │ 78 │  255, 48, 255, 255, 5, 255, 128, 120
                            └────┴────┴────┴────┴────┴────┴────┴────┘
```

`carry << 1` is the bit just above the byte and `carry >> 7` the lowest one in it. Their difference is every bit in between, as with `(m << 16) - m` in 16-bit lanes. What the uppermost byte shifts out of the register is missing, and that does no harm: the subtraction borrows it from outside.

**Comparing, and the larger of two numbers:**

```c
m      = (ge << 1) - (ge >> 7);
larger = b ^ ((a ^ b) & m);               /* 13 instructions; a ^ ((a ^ b) & m) is the smaller one */
```

```
                          ┌────┬────┬────┬────┬────┬────┬────┬────┐
a                         │ c8 │ 10 │ 80 │ ff │ 00 │ 64 │ 7f │ 3c │  200, 16, 128, 255, 0, 100, 127, 60
b                         │ 64 │ 20 │ 80 │ 01 │ 05 │ c8 │ 01 │ 3c │  100, 32, 128, 1, 5, 200, 1, 60
                          ├────┼────┼────┼────┼────┼────┼────┼────┤
t = (a | H1) - (b & L7)   │ 64 │ 70 │ 80 │ fe │ 7b │ 9c │ fe │ 80 │  80 and more: a's lower bits >= b's
ge                        │ 80 │ 00 │ 80 │ 80 │ 00 │ 00 │ 80 │ 80 │  80 where a >= b
m = (ge << 1) - (ge >> 7) │ ff │ 00 │ ff │ ff │ 00 │ 00 │ ff │ ff │  ff where a >= b
b ^ ((a ^ b) & m)         │ c8 │ 20 │ 80 │ ff │ 05 │ c8 │ 7f │ 3c │  the larger: 200, 32, 128, 255, 5, 200, 127, 60
                          └────┴────┴────┴────┴────┴────┴────┴────┘
```

Three more follow from the same bit:

- **Subtracting with a limit of 0:** `difference & m`. Where `b` is larger, 0 stays.
- **The distance |a - b|:** `larger - (larger ^ a ^ b)`. The larger number `^ a ^ b` is the smaller one. No byte can borrow, so this subtraction needs no masks.
- **Bytes with a sign, -128..127:** where the upper bits differ, the number whose bit is set is now the smaller one. So `b`'s bit decides instead of `a`'s: `(t ^ ((t ^ b) & (a ^ b))) & H1`.

**The same for four full lanes of 16 bits.** Nothing in this depends on the width. With `ALL4(0x7FFF)` for `L7` and `BIAS` for `H1` it compares and adds any four `short` as they are in memory. `max` and `min` of the chapter "Operations" are shorter, but they need `a - b` to fit into the lane. In the library, names that end in `8` are for bytes and names that end in `16` for full 16-bit lanes. `psimd_any_carry`, `psimd_any_ge` and `psimd_any_ge_signed` are the three formulas for any width.

#### Averages

```c
down = (a & b) + (((a ^ b) >> 1) & L7);   /* (a + b) / 2; 5 instructions */
up   = (a | b) - (((a ^ b) >> 1) & L7);   /* (a + b + 1) / 2; 5 instructions */
```

`a & b` are the bits both have, `a ^ b` those only one has. So `a + b` is `2 * (a & b) + (a ^ b)`, and half of it needs no ninth bit. `L7` removes the bit that the shift brings in from the byte above. For the second line, `a + b` is also `2 * (a | b) - (a ^ b)`. Video formats ask for the average rounded up.

**The average of four** needs ten bits for the sum. Take each byte apart instead. The upper six bits, already divided by 4, and the lower two are added separately, and both sums fit:

```c
upper = ((a >> 2) & ALL8(0x3F)) + ((b >> 2) & ALL8(0x3F)) + ...;       /* all four */
lower = (a & ALL8(3)) + (b & ALL8(3)) + ... + ALL8(2);                 /* 2 rounds */
r     = upper + ((lower >> 2) & ALL8(3));                              /* 26 instructions */
```

```
                            ┌────┬────┬────┬────┬────┬────┬────┬────┐
a                           │ c8 │ 10 │ 80 │ ff │ 00 │ 64 │ 7f │ 3c │  200, 16, 128, 255, 0, 100, 127, 60
b                           │ 64 │ 20 │ 80 │ ff │ 05 │ c8 │ 01 │ 3c │  100, 32, 128, 255, 5, 200, 1, 60
c                           │ 65 │ 21 │ 7f │ ff │ 00 │ 64 │ 00 │ 3d │  101, 33, 127, 255, 0, 100, 0, 61
d                           │ 66 │ 23 │ 80 │ fe │ 00 │ 64 │ 00 │ 3d │  102, 35, 128, 254, 0, 100, 0, 61
                            ├────┼────┼────┼────┼────┼────┼────┼────┤
upper                       │ 7d │ 1c │ 7f │ fc │ 01 │ 7d │ 1f │ 3c │  the four (x >> 2) & 3f added: at most fc
lower                       │ 05 │ 06 │ 05 │ 0d │ 03 │ 02 │ 06 │ 04 │  the four x & 03 added, and 2: at most 0e
upper + ((lower >> 2) & 03) │ 7e │ 1d │ 80 │ ff │ 01 │ 7d │ 20 │ 3d │  126, 29, 128, 255, 1, 125, 32, 61
                            └────┴────┴────┴────┴────┴────┴────┴────┘
```

This makes a picture half as large, or finds the pixel between four others. The shorter way, `up(up(a, b), up(c, d))`, is 1 too large for some numbers: 0, 1, 0, 0 give 1 instead of 0. Any weights with a small sum work like this. `(3 * a + b + 2) / 4`, which smooths the colours of a JPEG picture, has 20 instructions.

#### Which bytes are 0, the same, or 255?

Each of these gives 0x80 in every byte for which it holds:

```c
zero  = ~(((x & L7) + L7) | x) & H1;                  /* bytes that are 0; 4 instructions */
equal = ~((((a ^ b) & L7) + L7) | (a ^ b)) & H1;      /* bytes in which a and b are the same; 5 instructions */
full  = ((y & L7) + ONE8) & y & H1;                   /* bytes that are 255; 4 instructions */
```

```
                      ┌────┬────┬────┬────┬────┬────┬────┬────┐
x                     │ 00 │ 41 │ 00 │ 00 │ 00 │ ff │ 01 │ 00 │
((x & L7) + L7) | x   │ 7f │ c1 │ 7f │ 7f │ 7f │ ff │ 81 │ 7f │  below 80 only where the byte is 0
~that & H1            │ 80 │ 00 │ 80 │ 80 │ 80 │ 00 │ 00 │ 80 │  80 in each byte that is 0
                      ├────┼────┼────┼────┼────┼────┼────┼────┤
y                     │ 00 │ 41 │ 7f │ ff │ 80 │ ff │ fe │ ff │
(y & L7) + ONE8       │ 01 │ 42 │ 80 │ 80 │ 01 │ 80 │ 7f │ 80 │  80 where the lower seven bits are all set
that & y & H1         │ 00 │ 00 │ 00 │ 80 │ 00 │ 80 │ 00 │ 80 │  80 in each byte that is 255
                      └────┴────┴────┴────┴────┴────┴────┴────┘
```

- **Zero:** the lower seven bits `+ 7f` reach 80 unless they are all 0, and `| x` adds the upper bit of the byte itself. So the upper bit of the result is clear only where the whole byte is 0. No sum is above ff, so nothing is carried into the next byte.
- **Equal:** `a ^ b` is 0 in the bytes where they are the same. `ALL8(value)` as `b` looks for one value.
- **Full:** the lower seven bits `+ 1` reach 80 only if all seven are set, and the byte's own upper bit has to be set too.
- **What they are for:** one comparison with 0 answers "is any of these eight bytes ...?". That is the end of a string, a value that is searched for, or a byte that needs special care (the next section).

**Which byte was it?** MIPS III and IV have no instruction that finds the first bit that is set. So the first flag is copied into every byte behind it, and these are counted. On an SGI, "behind" in memory is further down in the register:

```c
f |= f >> 8; f |= f >> 16; f |= f >> 32;  /* the first flag and every byte behind it */
f >>= 7;
f += f >> 8; f += f >> 16; f += f >> 32;  /* how many are there? */
first = 8 - (f & 15);                     /* 0 to 7, or 8 if there was none; 16 instructions */
```

```
             ┌────┬────┬────┬────┬────┬────┬────┬────┐
f            │ 00 │ 00 │ 00 │ 80 │ 00 │ 00 │ 80 │ 00 │  from a test: bytes 3 and 6 (from 0) passed it
f |= f >> 8  │ 00 │ 00 │ 00 │ 80 │ 80 │ 00 │ 80 │ 80 │  each flag also in the byte behind it
f |= f >> 16 │ 00 │ 00 │ 00 │ 80 │ 80 │ 80 │ 80 │ 80 │  and in the next two
f |= f >> 32 │ 00 │ 00 │ 00 │ 80 │ 80 │ 80 │ 80 │ 80 │  the first flag and everything behind it
             ├────┼────┼────┼────┼────┼────┼────┼────┤
f >>= 7      │ 00 │ 00 │ 00 │ 01 │ 01 │ 01 │ 01 │ 01 │  ones, to be counted
f += f >> 8  │ 00 │ 00 │ 00 │ 01 │ 02 │ 02 │ 02 │ 02 │  pairs
f += f >> 16 │ 00 │ 00 │ 00 │ 01 │ 02 │ 03 │ 04 │ 04 │  groups of four
f += f >> 32 │ 00 │ 00 │ 00 │ 01 │ 02 │ 03 │ 04 │ 05 │  the last byte is the sum: 5, and 8 - 5 = 3
             └────┴────┴────┴────┴────┴────┴────┴────┘
```

The second half alone, from `f >>= 7`, counts the flags. On a PC the first byte in memory is at the lower end, and `(f - 1) & ~f & H1` are the flags in front of it.

#### Shifts, and what is not worth it

- **Shifting each byte:** `(x >> n) & ALL8(0xFF >> n)` and `(x << n) & ALL8((0xFF << n) & 0xFF)`: the shift and the mask. For bytes with a sign, copies of the upper bit go in from above: with `h = x & H1`, `| ((h - (h >> n)) << 1)`.
- **Multiplying:** eight products of 16 bits do not fit into one register. Take the bytes apart as in the first loop.
- **Exchanging single bytes by a list** (`pshufb`): every byte needs a shift and a mask of its own, as in an ordinary loop.

#### All operations on bytes at a glance

"Instr." is again what GCC 16 makes for `-march=mips3`, without loading the constants. Divide it by eight for one pixel.

| Operation | Function | SSE2 | Instr. |
|---|---|---|---|
| Add, subtract modulo 256 | `add8`, `sub8` | `paddb`, `psubb` | 6 |
| Add, limited to 255 | `add_sat8` | `paddusb` | 14 |
| Subtract, limited to 0 | `sub_sat8` | `psubusb` | 15 |
| Add, subtract, limited to -128..127 | `add_sat8_signed`, `sub_sat8_signed` | `paddsb`, `psubsb` | 19, 18 |
| Average, rounded down | `avg8` | none | 5 |
| Average, rounded up | `avg8_up` | `pavgb` | 5 |
| Average of four, rounded to the nearest | `avg8_of4` | several | 26 |
| (3 * a + b + round) / 4 | `avg8_3to1` | several | 20 |
| 0x80 where a >= b, without and with signs | `ge8`, `ge8_signed` | `pmaxub` and `pcmpeqb`; `pcmpgtb` | 8 |
| 0xFF from each 0x80 | `mask8` | the comparison gives it | 3 |
| Larger, smaller | `max8`, `min8` | `pmaxub`, `pminub` | 13 |
| Distance of a and b | `absdiff8` | several | 15 |
| 0x80 where the byte is 0, where a and b are the same, where it is 255 | `zero8`, `equal8`, `full8` | `pcmpeqb` | 4, 5, 4 |
| 0xFF where the byte is not 0 | `nonzero8` | `pcmpeqb`, inverted | 7 |
| Shift left, right by n | `shl8`, `shr8` | none | 2 |
| Shift right by n, with a sign | `shr8_signed` | none | 7 |
| The sum of the eight bytes | `total8` | `psadbw` with 0 | 9 |
| The eight flags 0x80 as eight bits | `movemask8` | `pmovmskb` | 8 |
| How many flags are set | `count8` | several | 8 |
| Which byte in memory is the first with a flag | `first8` | `pmovmskb`, `bsf` | 16 |

All were checked against plain C with 4 million random inputs each on the PC, with fewer on IRIX.

### One lane of 64 bits: a stream of bits

A decoder of pictures or video takes numbers of a few bits each out of a stream of bytes. Its bit buffer is a register as well, and with 64 bits it can take eight bytes at once instead of one:

```c
/* bits: the next bits of the stream at the upper end; left: how many of them count */
if (left < 32 && end - next >= 8) {
  v4 w = EIGHT_BYTES(next);             /* the first byte at the upper end, from any address */
  if ((((w & L7) + ONE8) & w & H1) == 0) {      /* no byte is 255 */
    bits |= w >> left;                  /* all of w that has room */
    next += (63 - left) >> 3;           /* the whole bytes among it */
    left |= 56;                         /* left + 8 * that number */
  } else
    fill_one_by_one();
}
```

- **The test** is there because of JPEG: a byte 255 in its data is followed by a 0 that has to be dropped, and 255 with anything else ends the data. Every byte has to be looked at, and `full` looks at eight with four instructions. In video recorded from a screen 3 % of the groups of eight had a 255. A format without such a rule needs no test.
- **Nothing is masked.** `w >> left` also brings the start of a byte that has no room as a whole. Those bits lie below the ones that count. The byte is loaded again next time, and the same bits are ORed onto themselves.
- **`left |= 56`** is `left + 8 * ((63 - left) >> 3)`: the number of whole bytes that fit is 7 minus the bytes that are in the buffer, so the three bits above the lowest three are all set afterwards.
- **`EIGHT_BYTES`** is one unaligned load on an SGI (`ldl` and `ldr`). On a PC the bytes have to be reversed. The library has it as `psimd_load_first_up()`.

[bits.c](../examples/bits.c) compares this reader with the usual one. In the JPEG decoder of "When it pays" it came together with a table that gives the value of a coefficient, the zeros before it and the length of its code in one lookup. Both took 15 % off the whole decoding time on the R10000 and 9 % on the R5000 with GCC, and 10 % on the R10000 with MIPSpro.

### Two lanes of 32 bits

Two 16.16 fixed-point numbers per register step along a line with one addition. Two such registers give four `short` for one store. Here the first number is 0040.1234 and the step 1.9000 (hexadecimal):

```
                  ┌─────────┬─────────┬─────────┬─────────┐
                  │  whole  │ fraction│  whole  │ fraction│
                  ├─────────┼─────────┼─────────┼─────────┤
a                 │   0040  │   1234  │   0043  │   3234  │  numbers 0 and 2
b = a + step      │   0041  │   a234  │   0044  │   c234  │  numbers 1 and 3
                  ├─────────┼─────────┼─────────┼─────────┤
a & ODD           │   0040  │   0000  │   0043  │   0000  │  the whole parts of 0 and 2
(b >> 16) & EVEN  │   0000  │   0041  │   0000  │   0044  │  the whole parts of 1 and 3
joined with |     │   0040  │   0041  │   0043  │   0044  │  numbers 0, 1, 2, 3 for one store
                  └─────────┴─────────┴─────────┴─────────┘
```

```c
v4 step = ((v4) (long long) dz << 32) + (v4) (long long) dz;               /* dz for both */
a = (v4) (unsigned int) z << 32 | (unsigned int) (z + 2 * dz);             /* numbers 0 and 2; SGI order */
b = a + step;                                                              /* 1 and 3 */
step <<= 2;
for (; n >= 4; n -= 4, out += 4, a += step, b += step)
  *(v4 *) out = (a & ODD) | ((b >> 16) & EVEN);
```

This fills Quake 2's z buffer. GCC 16 needs 11 instructions for four numbers, the ordinary loop 20. It is only right if no number is negative, the first and the last included, because the lower one of a pair would borrow from the upper one. Test that before the loop and use the ordinary loop otherwise. The complete function, with this test, is `psimd_slope()` in [pseudo_simd.c](../src/pseudo_simd.c).

### Letting a carry cross on purpose

A carry from one lane into the next is an error only if it is not wanted. If the upper lane is the whole part and the lower one the fraction of the same number, the carry is exactly what is needed. In N32 the upper 32 bits can even be an address. One addition then moves the address on by the whole part of the step, and by one more whenever the fractions add up to more than 1:

```
         ┌───────────────────┬─────────┬─────────┐
         │      address      │ fraction│   free  │
         ├───────────────────┼─────────┼─────────┤
x        │      10012340     │   c000  │   0000  │  dx is 1 and 6000/10000
x += dx  │      10012342     │   2000  │   0000  │  c000 + 6000 = 12000: the 1 goes into the address
x += dx  │      10012343     │   8000  │   0000  │  2000 + 6000 = 8000: no carry
x += dx  │      10012344     │   e000  │   0000  │  8000 + 6000 = e000: no carry
         └───────────────────┴─────────┴─────────┘
```

A row of a textured wall, `out[i] = texture[(t >> 16) * width + (s >> 16)]` with `s += ds, t += dt`, needs a multiplication for every pixel. With place and fraction in one register it needs none (for `HIDE` see "Making it fast"):

```c
v4 x  = ((v4) (long long) ((t >> 16) * width) << 32) + ((v4) (long long) s << 16);
v4 dx = ((v4) (long long) ((dt >> 16) * width) << 32) + ((v4) (long long) ds << 16);
v4 line = (v4) (unsigned int) width << 32, carry;
unsigned int f = (unsigned int) t << 16, df = (unsigned int) dt << 16;     /* fraction of t */
for (; n > 0; n--) {
  *out++ = texture[(int) ((long long) x >> 32)];
  x += dx; f += df;
  carry = f < df; HIDE(carry);            /* 1 if the fraction of t went over */
  x += -carry & line;                     /* then one line more */
}
```

`f < df` after `f += df` is the carry of a 32-bit addition. It works for negative steps too: `dt >> 16` rounds down, so the fraction always goes up. GCC 16 needs 12 instructions per pixel, as many as for the ordinary loop, but no multiplication and no jump except the loop's. The library has it as `psimd_row()`.

---

## Loops: start, middle and rest

64-bit loads and stores need an address that is a multiple of 8. A row of pixels may start and end anywhere, so the fast loop gets an ordinary one before it and one after it. For 30 bytes from an address that ends in 5:

```
address ends in    5 6 7   8 ... f   0 ... 7   8 ... f   0 1 2
                  └─────┘ └───────┘ └───────┘ └───────┘ └─────┘
                   head     body      body      body     rest
                   3 x 1    8         8         8        3 x 1       bytes at a time
```

This is the first loop of this text as a complete function, for any length and address and for both byte orders. For a loop of your own, [own_loop.c](../examples/own_loop.c) goes the whole way in six steps, from the ordinary loop to the comparison of the results.

```c
void fade(unsigned char *p, int n, int t)                       /* t from 0 to 256 */
{
  const v4 *k = constants, low = LOW, high = HIGH;              /* see "Making it fast" */
  for (; n > 0 && ((size_t) p & 7); n--, p++) *p = *p * t >> 8; /* head */
  for (; n >= 8; n -= 8, p += 8) {
    v4 x = *(v4 *) p, even = (x & low) * t, odd = ((x >> 8) & low) * t;
    *(v4 *) p = ((even >> 8) & low) | (odd & high);
  }
  for (; n > 0; n--, p++) *p = *p * t >> 8;                     /* rest */
}
```

`LOW` is `ALL4(0x00FF)` and `HIGH` is `ALL4(0xFF00)`, both from the table. They are copied to `low` and `high` because the loop stores `v4` numbers: for all the compiler knows these could change the table, and it would load the constants again in every round. GCC 16 makes 15 instructions (18 without the copies) of the middle for eight pixels, two of them multiplications. The ordinary loop has 7 for each pixel, one of them a multiplication.

The second example adds differences to pixels and limits the sum, as every video decoder does. It shows the way from bytes to lanes and back, both forms, and the test before limiting:

```c
/* p[i] += change[i], limited to 0..255; change from -32000 to 32000. psimd_add_limited() in the library.
   p has to be at a multiple of 4, change at a multiple of 8. */
void add_limited(unsigned char *p, const short *change, int n)
{
  const v4 *k = constants;
  for (; n >= 4; n -= 4, p += 4, change += 4) {
    v4 x = *(unsigned int *) p;
    x = (x | (x << 16)) & EVEN; x = (x | (x << 8)) & LOW;       /* four bytes to four lanes */
    x += (*(const v4 *) change ^ BIAS) - BIAS;                  /* now the sum form */
    if (x & HIGH) {                                             /* one is below 0 or above 255 */
      v4 t; x += BIAS;
      t = x & BIAS; x &= t - (t >> 15);
      t = (x + ALL4(0x7F00)) & BIAS; x = (x | (t - (t >> 15))) & LOW;
    }
    x = (x | (x >> 8)) & EVEN; *(unsigned int *) p = (unsigned int) (x | (x >> 16));
  }
  for (; n > 0; n--, p++, change++) { int x = *p + *change; *p = x < 0 ? 0 : x > 255 ? 255 : x; }
}
```

The middle has 25 instructions for four numbers, and 37 if it has to limit. The ordinary loop has 12 for each number.

---

## Rules

Breaking one of these gives wrong results, often only for some inputs, and usually without a crash.

1. **Every lane has to be within -32768..32767 whenever BIAS is added to take the lanes apart** (0..65535 if no number can be negative and BIAS is not used). Nothing saturates by itself and nothing warns. The exceptions are the functions of the library with `_sat` in their names, and they take numbers as they are in memory. An overflow also damages the lane above. Between two such points, additions, subtractions, left shifts and multiplications may go out of the range if the result comes back into it; when in doubt, keep every intermediate result within it.
2. **Shift right, mask, compare, transpose and store only in separate form.** Add BIAS first. Add, subtract and shift left in sum form.
3. **After every right shift, mask off the bits that came from the lane above.** `a >> n` alone is always wrong.
4. **Track the bias.** The sum of two biased registers contains `2 * BIAS`, of four `4 * BIAS`, calculated modulo 2^64 (`2 * BIAS` is `0x0001000100010000`). Subtract that same product. It is cheaper to let the bias travel through several additions and to subtract it once, together with a rounding constant, than to remove it each time. The next section has the bookkeeping.
5. **Use `unsigned long long` and `ULL`, never `long`.** `long` has 32 bits in N32. `__builtin_expect(x, 0)` takes a `long` there and silently drops the upper half: write `__builtin_expect(x != 0, 0)`.
6. **Addresses for 64-bit loads and stores must be multiples of 8**, or the program ends with SIGBUS. Write output that may start anywhere as 32-bit words.
7. **SGIs are big-endian.** The first `short` in memory is in the upper lane (lane 3). On a PC it is in lane 0. Code that is tested on both has to swap the order of rows or lanes in one place.
8. **Reading `short` data through a `v4` pointer breaks C's aliasing rules.** Use a union, or `-fno-strict-aliasing` with GCC. MIPSpro has `-OPT:alias=any`.

For addresses that cannot be made multiples of 8, GCC has a way that costs two instructions (`ldl`, `ldr`) per load:

```c
typedef struct { unsigned long long v; } __attribute__((packed)) unaligned;
x = ((const unaligned *) p)->v;
```

---

## Keeping track of the bias

Write down for every variable how many times BIAS it contains. The count follows the arithmetic:

| Step | Count of the result |
|---|---|
| `x ^ BIAS` after loading, `s + BIAS` | 1 |
| `a + b` | count of a + count of b |
| `a - b` | count of a - count of b; 0 for two biased registers |
| `a << n`, `a * c` | count * 2^n, count * c |
| `(u >> n) & mask` | the lanes contain `0x8000 >> n` instead of 0x8000 |
| transpose, choose, join | unchanged; all inputs must have the same count |

It has to be 1 before every shift right, mask, comparison, transposition and store, and 0 for the plain sum form. Correct it with one constant: `K = (wanted - present) * BIAS`, modulo 2^64. A rounding constant or an offset goes into the same constant.

An example from the decoder's inverse DCT; `a1` and `a3` come from the transposition with a count of 1:

```c
t7 = a1 + a3 - 2 * BIAS;        /* 1 + 1 - 2 = 0: sum form, goes on into additions */
z  = a1 - a3 + BIAS;            /* 1 - 1 + 1 = 1: goes into a multiplication by parts */
BY_362(t11, z)                  /* gives 0 again */
```

`2 * BIAS` is a constant like any other, not two operations.

---

## Making it fast

- **Keep the constants in a table that the compiler cannot see through.** Otherwise it builds each 64-bit constant from three to six instructions, every time. A `const` table alone is not enough, and leaving out `const` does not help either, because GCC finds out that nobody writes to it. Read the table's address from a `volatile` pointer once per function:

  ```c
  static const v4 values[] = { ... };
  static const v4 *volatile constants = values;
  ... const v4 *k = constants;      /* in each function; then use k[0], k[1], ... */
  ```

  This is plain C and needs no special flags. It helps for two different reasons:
  - GCC 16 stops building the constants: 1968 instead of 2250 instructions in the main function, half the stack loads, 117 -> 113 ns per pixel (medians over four placements in memory; one placement showed no gain).
  - MIPSpro with `-mips4` stops calculating rare branches in advance. It had replaced the test before the limiting code by `movz` and so ran that code for every pixel; loads through an unknown pointer must not be done early, so the jump stays. 143 -> 107 ns per pixel. With `-mips3`, which has no `movz`, nothing changes (109 and 110).

  In a small loop with a few constants, write them out instead, or copy them from the table to local variables before the loop. GCC then builds them once; through the hidden pointer it would load them again in every round.
- **Look for jumps in the machine code.** GCC knows that a comparison gives 0 or 1, and it turned `-carry & line` in the texture loop back into a jump for every pixel. An empty `asm` hides where the value came from and costs no instruction:

  ```c
  #ifdef __GNUC__
  #define HIDE(x) __asm__ ("" : "+r" (x))
  #else
  #define HIDE(x)
  #endif
  ```
- **Count instructions, not shifts.** The R10000 has two integer ALUs and only one of them shifts, but that is not what limits this code. Timed alone, the operations of this text ran at about two instructions per cycle, and their time followed the number of instructions:

  | Operation, four numbers | Instructions | Shifts | ns |
  |---|---:|---:|---:|
  | negative numbers become 0, with `(m << 16) - m` | 7 | 2 | 17.6 |
  | the same, as under "Limiting to 0..255" | 5 | 1 | 11.2 |
  | mask from bit 15, `m = (u >> 15) & ONE; m = (m << 16) - m;` | 4 | 2 | 10.7 |
  | the same mask, `t = u & BIAS; m = (t - (t >> 15)) \| t;` | 4 | 1 | 10.6 |

  So take the form with fewer instructions, and do not rewrite one only to save a shift.
- **Avoid `dmult` where shifts and additions do it.** It takes 10 cycles on an R10000 and 9 on an R5000. The sum of the four lanes with it took 46 ns, without it 12.
- **MIPS IV adds little.** Measured on the R10000:
  - A conditional move (`movz`) for the carry in `row()` is as fast as the masked addition (27.0 and 26.8 ns).
  - `pref` (`__builtin_prefetch`) ahead of the stores of `slope()` took 20 % off for a buffer of 4 MB, and nothing for buffers of up to 640 KB, which the caches hold. The R5000 treats `pref` as a `nop`.
- **Ask for the lines you will write, one at a time.** A store to a line that is not in the cache waits until the rest of the line has come from memory, about a hundred cycles on an O2, even if the code overwrites all of it. The JPEG decoder draws blocks of 16x16 pixels into a picture that no cache holds, and that cost it 33 ns per pixel on the R10000 and about 25 on the R5000, a quarter and a tenth of the whole time. What helped on the R10000, and what did not:

  | `pref` for the 16 rows of the next block | ns per pixel, without and with |
  |---|---:|
  | 32 in a row, before the work on a block starts | 126.1, 123.2 |
  | 16, one at a time between the steps of that work | 123.2, 98.7 |
  | the same 16 as calls of the library's routine `psimd_will_write`, MIPSpro | 129.2, 109.4 |

  The processor has only a few lines under way at once, and a `pref` that cannot start its line does nothing. In the library the instruction is `PSIMD_WILL_WRITE(p)`, for GCC with `-march=mips4`. For programs built for MIPS III, and for MIPSpro, there is `psimd_will_write(p)`: a routine of two instructions in assembler. Call it only where `psimd_prefetch_helps()` is 1, which it is on an R10000 and later: an R4000 stops at `pref`. The last row is that. On an R5000 the answer is 0, and asking sixteen times for each block cost 1 % (228.4 instead of 227.0 ns).
- **On an R10000 the FPU multiplies faster.** Three 16-bit products fit into one `double` (48 of its 53 bits), and this needs MIPS III only. `fade()` with `(v4) (long long) ((double) (long long) (x & m) * t)` for three lanes at a time took 11.4 instead of 14.0 ns per pixel. The R5000 was not measured. By its manual it should lose there: the two conversions and the multiplication take 13 cycles, a `dmult` 9.
- **On an R10000, do not walk through two arrays that lie a multiple of 16 KB apart.** The first-level cache has two places for each line, and 16 KB apart means the same two places. Of two different lines there, the processor lets only one be used freely. An instruction that needs the other one waits until everything before it has finished. Adding eight `short` with the lanes took 10 cycles, and 19 with the arrays 16 KB apart: the same 21 instructions, and no cache miss. Pictures and sound buffers of round sizes that follow each other in memory meet this easily. 32 bytes more between them are enough.
- **Skip work before parallelising it.** In strongly compressed video a third of the 8x8 blocks have one value only. ORing the positions of the coefficients while reading them shows which rows and columns are empty, and shorter versions of the transform pay more than any instruction trick.
- **Do not leave the registers between two steps.** Converting colours directly from the DCT's registers, instead of storing bytes and loading them again, took another 10 % (GCC) to 19 % (MIPSpro) off the total time.
- **Compiler flags** (measured on an R10000):
  - MIPSpro 7.4.4m: `-n32 -mips3 -O3 -OPT:Olimit=0:alias=any:wrap_around_unsafe=off`. `-mips4 -r10000` is as good, but only with the `volatile` pointer above. `-O2` is as good as `-O3` for code that has its operations as macros.
  - MIPSpro with the functions of the library: add `-INLINE:must=` and the names of the functions that the file uses, or `-INLINE:all`, and stay with `-O3`. Left alone, MIPSpro decides by itself which of them it puts into the calling code. In the JPEG decoder it kept four of five as calls, and the decoder took 544 ns per pixel instead of 97. `nm -B file.o | grep ' t psimd_'` shows the functions that are still called. At `-O2` it inlines them without working out which way `psimd_times` takes for its constant.
  - GCC 16: `-march=mips3 -mtune=r5000 -O2 -fno-schedule-insns -mno-shared`. Without `-fno-schedule-insns` one version took 127 instead of 114. With `-march=mips4 -O3 -funroll-loops -flto` in addition, the decoder needs 109 instead of 114, but the program no longer runs on an R4400.

---

## When it pays

It pays for long runs of additions, subtractions and fixed shifts on 16-bit data: DCT, filters, colour conversion, blending. Expect a factor of 1.5 to 2 for such a loop, not 4, because limiting, multiplying and rearranging cost many instructions.

It does not pay for table lookups with separate addresses, for decisions made for each number, for variable products of 16 x 16 bits, or for reading Huffman codes, where each code starts at the end of the one before.

To translate SSE2 code, take its structure (which rows are combined, in what order), but not its instructions: `pmulhw` and `pmaddwd` are expensive here, and shifts and adds are cheap. An SSE2 register is two of these.

| Worth trying | Not worth it |
|---|---|
| the same few additions, subtractions and shifts for every number | a table lookup for every number: taking the places out of the lanes costs what the lanes saved |
| one factor or one step for a whole row | a different factor for every number |
| results that rarely need limiting | results that need it all the time |
| numbers that lie side by side in memory | numbers collected from different places |
| long rows | rows of 5 to 10 numbers: the head and the rest eat the gain |

**Measured example:** the JPEG decoder of a video viewer ([irix-bttf](https://github.com/kulichbulich/irix-bttf)) on an SGI O2 (R10000, 195 MHz, IRIX 6.5), 4:2:0 video, all results identical to libjpeg 6b bit for bit:

| Pseudo-SIMD used for | GCC, ns per pixel | MIPSpro, ns per pixel |
|---|---|---|
| nothing (libjpeg 6b) | 197 | 195 |
| nothing, but short paths for small blocks | 179 | 186 |
| colour conversion | 166 | 165 |
| inverse DCT | 145 | 155 |
| both, one after the other | 132 | 135 |
| both, fused | 113 | 110 (`-mips3`), 107 (`-mips4`) |

About 44 ns of the GCC times are Huffman decoding, which stays as it was. The middle four rows were measured with libjpeg-turbo 2.1.5.1's C code, the first and last with libjpeg 6b.

Later the decoder got the bit reader of "One lane of 64 bits" and the fraction with the bias kept, and took 96 ns with MIPSpro. Both are in the library. Written with `psimd_load_first_up`, `psimd_full8`, `psimd_fraction_down`, `psimd_fraction_up` and `psimd_times` instead of macros of its own, the decoder gives the same pixels and takes 97 ns.

**The complete examples** of this text on the same O2 (in the library they are `psimd_fade()` and so on; its [README](../README.md) has the times of all routines), in ns per number, for rows of 4096 numbers that are in the cache (GCC 16 with `-march=mips3 -O2`, MIPSpro with `-mips3 -O3`, flags as above):

| Function | GCC, ordinary | GCC, pseudo-SIMD | MIPSpro, ordinary | MIPSpro, pseudo-SIMD |
|---|---:|---:|---:|---:|
| `fade()` | 32.9 | **14.1** | 34.6 | **14.4** |
| `slope()` | 15.6 | **5.2** | 12.2 | **8.8** |
| `add_limited()`, nothing to limit | 32.4 | **16.2** | 27.1 | **15.2** |
| `add_limited()`, limiting often | 29.2 | **25.0** | 29.1 | **23.7** |
| `row()` | 33.7 | **27.3** | 36.0 | **29.4** |

- Limiting often eats most of the gain of `add_limited()`. With `-march=mips4`, GCC limits with conditional moves in the ordinary loop, which then needs 22 ns whatever the data. That is slower than pseudo-SIMD when there is nothing to limit, and faster when it limits often.
- The `add_limited()` rows were measured with the longer limiting code of an earlier version of this text. With the code above, the case that limits often took 9 % less.
- **`row()`: do not let the compiler see the width.** In the first test GCC had copied the ordinary loop into `main`, where the width was the constant 64, and replaced the multiplication by a shift. That loop took 26.2 ns and looked faster than pseudo-SIMD. In a real program the width is a variable. The numbers in the table are for that case, as medians of four placements in memory.

**A whole program:** with changes of this kind, Quake 2's software renderer became 5.3 % faster at 320x240 and 5.8 % at 640x480 on the same O2, with every picture identical. Three things to learn from it:

- **Lanes lose where every number becomes an address.** The loops for walls and for light were slower with four numbers per register than without. This is the table lookup of the list above.
- **A fast loop is not a fast program.** `slope()` alone is three times as fast as the ordinary loop, but the z buffer takes only 7 % of the time, and in the program its time fell by 9 %, not by two thirds.
- **Most of the gain came from skipped work:** no division, no second look at the light where it does not change. The one pseudo-SIMD technique that paid clearly was the wanted carry, and only together with the removed division.

---

## How to test

1. Write the plain version first and keep it. Compare the results for equality, not by eye.
2. Compare with the **untouched** original library, not with a version you changed before. An error in such a "reference" went unnoticed here for a while.
3. Do not rely on typical data. Recorded video hid a limiting error that showed only with strong colours. Generate noise, pure colours, black and white edges, all sizes from 1x1 up, and output at addresses that are not multiples of 8.
4. Feed it damaged input under `-fsanitize=address,undefined`. Different garbage than the original's is fine, access outside memory is not.
5. Repeat the comparison on the SGI, with each compiler and ABI: the PC checks neither the byte order nor the compiler.
6. Time on the real machine. Instruction counts do not show the compilers' scheduling or what the memory costs. Give the timed function the arguments a real program would give it, as variables: a constant width or count lets the compiler simplify the ordinary loop it is compared with. **Do not trust a difference below 5 % from one build:** the same code, linked to other addresses, varied by that much. Link it with a few different paddings and compare the medians.

**What a wrong picture tells**

| What one sees | Likely reason |
|---|---|
| A number is 1 too small, and its neighbour in the lane below is negative | shifted, masked or stored in sum form, without adding BIAS first |
| Right for positive numbers, wrong for negative ones | loaded `short` used as a sum without `(x ^ BIAS) - BIAS`, or an `int` widened without a sign |
| All lanes wrong by the same large amount | the count of BIAS is not what the code assumes |
| Numbers wrong by a multiple of `0x10000 >> n` | no mask after `>> n` |
| Lanes 3 and 2 are 0 or 0xFFFF | a `long`, an `int` or a constant without `ULL` somewhere |
| Only strong colours or hard edges wrong | a lane out of range where it is taken apart |
| Groups of two or four pixels are mirrored | byte order |
| Right with `-O0`, wrong with `-O2` | aliasing (rule 8) |
| SIGBUS | a 64-bit access at an address that is not a multiple of 8 |

---

## Where the code is

Everything is in this repository:

- [src/pseudo_simd.h](../src/pseudo_simd.h): every operation of this text as an inline function.
- [src/pseudo_simd.c](../src/pseudo_simd.c): the complete routines, each with its ordinary loop.
- [src/will_write.s](../src/will_write.s) and [src/prefetch.c](../src/prefetch.c): `pref` as a routine in assembler, and the question whether the processor gains from it.
- [examples/](../examples/): small programs. `registers.c` follows this text, `own_loop.c` shows how to change a loop of your own, `bits.c` reads a stream of bits eight bytes at a time, and `audio.c` mixes sound.
- [test/test.c](../test/test.c): every operation and routine against plain C. `make check` runs it on a PC.
- [bench/bench.c](../bench/bench.c): times of the routines against their ordinary loops. Run it on an SGI only: on a PC the compiler uses real SIMD for the ordinary loops.
- [doc/pseudo-simd/traces.py](pseudo-simd/traces.py): calculates the register pictures of this text. With `--check` it compares them with the text.

The JPEG decoder and the changed Quake 2 of "When it pays" are not here. The decoder was measured with longer forms of some operations than this text has (14, 27 and 32 instructions for limiting, multiplying by a constant and transposing).

---

## What to remember

1. **One register, four numbers.** Written in hexadecimal, every four digits are one of them.
2. **The processor does not know about the lanes.** `+`, `-`, `<<` and multiplying by one number work on all four by themselves, as long as every result fits into its lane.
3. **A negative number borrows from the lane above.** Add BIAS before looking at single lanes: before every `>>`, mask, comparison and store.
4. **After `>>` always a mask.**
5. **From memory, `x ^ BIAS`** gives the separate form, and `u ^ BIAS` leads back.
6. **The constants tell what a piece of code does:** `8000...` negative numbers, `00ff...` bytes, `0001...` comparisons.
7. **Expect a factor of 1.5 to 2 for a suitable loop, not 4,** and compare every result with the ordinary loop.
