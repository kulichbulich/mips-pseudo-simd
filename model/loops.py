#!/usr/bin/env python3
"""loops.py TABLE FILE.loops... > TABLE.s -- short loops in assembly, turned into a table of kernels.

    @ name                      a new loop
    %setup chase 64 32          none (default), random, float, pages, or chase KBYTES WORDS (see kmain.c)
    %iter 1000                  rounds
    %units 1000                 what the result is divided by (default: the rounds)
    %reps 4                     how often init and loop are repeated in one call (default: until 4096 rounds)
    %align 5                    the loop begins at word 5 of a line of the instruction cache (default 0)
    %init li $8,1               before the loop
        addu $8,$8,$8           anything else is the body, as gas takes it (.rept too)

$4 counts the rounds, $5 and $6 point to two buffers.  $2, $3, $7..$15, $24, $25 and
$f0..$f19 are free; $1 counts the repetitions.  The loop ends with `addiu $4,$4,-1; bne $4,$0;
nop` unless the body has its own end, marked with %end (then the body has to jump to 1b itself).

A call begins with every free register holding its own number, and $f0..$f19 zero.  Otherwise a
loop that branches on a register before writing it takes one way here and another one there.

A call repeats `init` and the loop: the call itself, and what the measuring program does
between two calls, take time and move lines of the cache, and a call of 256 rounds showed it."""
import re, sys

# what the R10000 and the R5000 know and an R4x00 does not: such loops are marked, and `kern -mips3` leaves them out
MIPS4 = re.compile(r"\b(mov[nztf]|prefx?|n?madd|n?msub|recip|rsqrt|[ls][wd]xc1)\b|\$fcc[1-7]")

FREE = [2, 3, *range(7, 16), 24, 25]
START = [f"\tli ${r},{r}" for r in FREE] + [f"\tdmtc1 $0,$f{r}" for r in range(20)]

def parse(files):
    out = []
    for f in files:
        for raw in open(f, encoding="utf-8"):
            l = raw.split("#")[0].rstrip()
            if not l.strip(): continue
            if l.startswith("@"): out.append(dict(name=l[1:].strip(), setup=("none", 0), iter=1000, units=None, reps=None, align=0, init=[], body=[], end=False))
            elif l.startswith("%"):
                k, _, v = l[1:].partition(" "); d = out[-1]
                if k == "setup":
                    w = v.split(); d["setup"] = (w[0], (int(w[1]) << 8 | int(w[2])) if w[0] == "chase" else 0)
                elif k == "init": d["init"].append(v)
                elif k == "end": d["end"] = True
                else: d[k] = int(v)
            else: out[-1]["body"].append(l)
    return out

def assembly(loops, table):
    p = ["\t.abicalls", "\t.set mips4", "\t.set noreorder", "\t.set noat", "\t.text"]
    rows = []
    for i, d in enumerate(loops):
        reps = d["reps"] or max(1, -(-4096 // d["iter"])); per = d["units"] or d["iter"]
        p += ["\t.align 6", f"{table}{i}:", f"\t.ent {table}{i}", "\tmove $1,$4", *START, "0:",
              "\tlui $5,%hi(bufa)", "\taddiu $5,$5,%lo(bufa)", "\tlui $6,%hi(bufb)", "\taddiu $6,$6,%lo(bufb)", f"\tli $4,{d['iter']}"]
        # The loop begins at a chosen word of a line, so that fetching does not depend on its neighbours.
        p += ["\t" + x for x in d["init"]] + ["\t.align 6"] + ["\tnop"] * d["align"] + ["1:"] + d["body"]
        if not d["end"]: p += ["\taddiu $4,$4,-1", "\tbne $4,$0,1b", "\tnop"]
        # bnel: always predicted taken, so the table of predictions has nothing to learn here
        p += ["\taddiu $1,$1,-1", "\tbnel $1,$0,0b", "\tnop", "\tjr $31", "\tnop", f"\t.end {table}{i}"]
        isa = 4 if any(MIPS4.search(x) for x in d["init"] + d["body"]) else 3
        rows.append(f"\t.word name{i}, {per * reps}, setup_{d['setup'][0]}, {d['setup'][1]}, {table}{i}, {reps}, {per}, {isa}")
    p += ["\t.rdata"] + [f'name{i}:\t.asciiz "{d["name"]}"' for i, d in enumerate(loops)]
    p += ["\t.data", "\t.align 3", f"\t.globl {table}_kernels", f"{table}_kernels:"] + rows
    return "\n".join(p + ["\t.word 0, 0, 0, 0, 0, 0, 0, 0", ""])

if __name__ == "__main__": print(assembly(parse(sys.argv[2:]), sys.argv[1]))
