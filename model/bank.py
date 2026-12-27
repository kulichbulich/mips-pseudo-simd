#!/usr/bin/env python3
"""bank.py > bank.loops -- where does a load lose cycles beside a store?

Loops in which exactly one thing changes.  Each one is a chain through $8: four adds, then something
with a store, then adds and a load whose address and result belong to the chain, so that every cycle
this load loses makes the round longer.  $8 is always 0: the addresses stay the same.  A number d in
a name shifts one instruction by d cycles against the rest, and the round takes 4 cycles more for
exactly those d where two accesses meet.  "same" and "other" tell whether both use the same bank of
the L1 cache: addresses in lines of 32 bytes whose number is even belong to one, odd to the other.

What they showed is written in r10k.c, at `written`."""
A = "addu $8,$8,$8"; H = [A] * 4                        # one cycle of the chain, and the beginning of every loop
TAIL = ["and $8,$11,$0"] + [A] * 3                      # $11 comes back into the chain
WAIT = "addu $11,$11,$0"; LATE = "addu $12,$12,$0"      # $11 or $12 one cycle later
BANKS = (("same", 128), ("other", 160))

def loop(name, body, init=("move $8,$0", "move $13,$0")):
    print(f"@ bank: {name}\n%iter 512\n" + "".join(f"%init {i}\n" for i in init) + "".join(f"\t{b}\n" for b in body), end="")

def load(d, offset=128): return [A] * d + ["addu $10,$5,$8", f"lbu $8,{offset}($10)"] + [A] * (8 - d)

# The store's data is ready d cycles before the load has its address.
for bank, off in BANKS:
    for d in range(9): loop(f"sw, {d} add, lbu, {bank}", H + ["sw $8,64($5)"] + load(d, off))
# The load waits for bytes of the store; another load comes d cycles later.
for bank, off in BANKS:
    for d in range(9): loop(f"sw, lw of it, lbu {d}, {bank}", H + ["sw $8,64($5)", "addu $10,$8,$8"] + ["addu $10,$10,$10"] * d + ["addu $10,$5,$10", f"lbu $11,{off}($10)", "lw $8,64($5)"] + H)
# Two loads: one meets the store, the other one its second attempt.
for bank, off in (("same", 224 - 32), ("other", 224)):
    for d in range(1, 10): loop(f"second load {d}, {bank}", H + ["sw $8,64($5)", "addu $9,$5,$8", "addu $10,$5,$8", "lbu $8,128($9)"] + ["addu $10,$10,$0"] * d + [f"lbu $11,{off}($10)"] + [A] * 8)
    for d in range(3, 6): loop(f"older load {d}, {bank}", H + ["sw $8,64($5)", "addu $10,$5,$8", f"lbu $11,{off}($10)"] + load(d))
for d in range(8): loop(f"store beside the second try {d}", H + ["sw $8,64($5)", "addu $10,$8,$8"] + ["addu $10,$10,$10"] * d + ["sw $10,72($5)"] + load(0))
# When does a store write?  Something before it graduates later and later.
for what, before in (("its address", ["addu $9,$5,$8", "sb $0,64($9)"]), ("a load", ["addu $9,$5,$8", "lbu $11,160($9)", "sb $13,64($5)"]),
                     ("its data, a load", ["addu $9,$5,$8", "lbu $11,160($9)", "sb $11,64($5)"]), ("load and add", ["addu $9,$5,$8", "lbu $11,160($9)", "addu $11,$11,$13", "sb $13,64($5)"]),
                     ("an add", ["addu $11,$8,$8", "sb $13,64($5)"]), ("another store", ["sb $8,96($5)", "sb $13,64($5)"]), ("mult", ["mult $8,$8", "mflo $11", "sb $13,64($5)"])):
    for d in range(8): loop(f"after {what}, {d}", H + before + load(d))
for n in range(8):                                      # its place in the group of four that graduates together
    for d in range(4): loop(f"{n} nop, sb, {d}", H + ["nop"] * n + ["sb $13,64($5)"] + load(d))
# ldl keeps some bytes of its register: when does it start, if the old value or a store before it is late?
P = H + ["addu $9,$5,$8"]
for y in range(8): loop(f"ldl, old value {y} late", P + ["addu $11,$8,$8"] + [WAIT] * y + ["ldl $11,1($9)"] + TAIL)
for y in range(6):
    loop(f"ldl, old value a load, {y}", P + ["addu $10,$5,$8"] + ["addu $9,$9,$0"] * 2 + ["addu $10,$10,$0"] * y + ["lbu $11,40($10)", "ldl $11,1($9)"] + TAIL)
    loop(f"ldl behind sd, {y}", P + ["addu $11,$8,$8"] + [WAIT] * y + ["sd $13,64($5)", "ldl $11,1($9)"] + TAIL)
    loop(f"ldl behind sd, other bank, {y}", P + ["addu $11,$8,$8"] + [WAIT] * y + ["sd $13,96($5)", "ldl $11,1($9)"] + TAIL)
    loop(f"ldl ldr, {y}", P + ["addu $10,$5,$8"] + ["addu $10,$10,$0"] * y + ["ldl $11,1($9)", "ldr $11,8($10)"] + TAIL)
    loop(f"ldl, sd, ld, {y}", P + ["addu $11,$8,$8"] + [WAIT] * y + ["ldl $11,1($9)", "sd $11,64($5)", "ld $11,64($5)"] + TAIL)
    loop(f"ldl behind a late sd, {y}", P + ["addu $11,$8,$8", "addu $12,$8,$8"] + [LATE] * y + ["sd $12,64($5)", "ldl $11,1($9)"] + TAIL)
    loop(f"ldl behind a late sd, other, {y}", P + ["addu $11,$8,$8", "addu $12,$8,$8"] + [LATE] * y + ["sd $12,96($5)", "ldl $11,1($9)"] + TAIL)
    loop(f"copy: sd ldl, {y}", P + ["addu $11,$8,$8"] + [WAIT] * y + ["sd $11,64($5)", "ldl $11,1($9)"] + TAIL)
    loop(f"copy: sd ldl, other bank, {y}", P + ["addu $11,$8,$8"] + [WAIT] * y + ["sd $11,96($5)", "ldl $11,1($9)"] + TAIL)
    loop(f"ldl behind a late sdl, {y}", P + ["addu $12,$8,$8"] + [LATE] * 4 + ["addu $11,$8,$8"] + [WAIT] * y + ["sdl $12,97($5)", "ldl $11,1($9)"] + TAIL)
for n in range(0, 13, 2): loop(f"ldl {n} nop behind a late sd", P + ["addu $12,$8,$8"] + [LATE] * 4 + ["addu $11,$8,$8", "sd $12,96($5)"] + ["nop"] * n + ["ldl $11,1($9)"] + TAIL)
