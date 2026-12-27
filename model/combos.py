#!/usr/bin/env python3
"""combos.py [COUNT [SEED [NAME [STYLE]]]] > NAME.loops -- random loops of the instructions pseudo-SIMD code uses.

They show how good the model is with code nobody chose: the mix, the dependencies, the
length and the order are all random.  The same seed always gives the same loops, so a
result from another machine still belongs to them.

Three styles.  "fixed" (the first one): the pointers stand still, every access is a doubleword,
the loop begins at the start of a line of the instruction cache and its branches never jump.
"moving": the pointers walk through 8 KB each, loads and stores have every size, the loop
begins at a random word of its line, and branches depend on the data.
"float": floating point, with integer instructions between; every other loop moves its pointers.

    combo   120 loops, seed 1, fixed    the model was calibrated with them
    check   120 loops, seed 3, fixed    made after that; they only tell how good it is
    walk    120 loops, seed 11, moving  calibration
    proof   120 loops, seed 13, moving  never looked at while the model was made
    float   120 loops, seed 17, float   calibration
    fresh   120 loops, seed 19, float   never looked at while the model was made"""
import random, sys

def loop(r):
    kinds = r.choice([dict(alu=6, shift=3, load=2, store=1), dict(alu=8, shift=2, load=1, store=1, dmult=1),
                      dict(alu=4, shift=4), dict(alu=3, load=4, store=3), dict(alu=6, shift=2, load=2, anyload=1, anystore=1),
                      dict(alu=6, mult=1, load=2, store=1), dict(alu=5, shift=1, load=2, store=1, branch=1)])
    regs = [f"${i}" for i in (2, 3, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25)]
    near = r.random()                                   # how often an operand is one of the latest results
    recent, out, label = regs[:3], [], 0
    src = lambda: r.choice(recent[-3:]) if r.random() < near else r.choice(regs)
    def dst():
        d = r.choice(regs); recent.append(d); return d
    names, weights = list(kinds), list(kinds.values())
    for _ in range(r.randint(3, 26)):
        k = r.choices(names, weights)[0]
        if k == "alu":
            a, b = src(), src(); out.append(f"{r.choice(['daddu', 'dsubu', 'and', 'or', 'xor'])} {dst()},{a},{b}")
        elif k == "shift": a = src(); out.append(f"{r.choice(['dsll', 'dsrl'])} {dst()},{a},{r.choice([1, 8, 15, 16])}")
        elif k == "load": out.append(f"ld {dst()},{8 * r.randrange(16)}({r.choice(['$5', '$6'])})")
        elif k == "store": out.append(f"sd {src()},{8 * r.randrange(16)}($7)")
        elif k == "anyload": o, d = 8 * r.randrange(8) + 2, dst(); out += [f"ldl {d},{o}($5)", f"ldr {d},{o + 7}($5)"]
        elif k == "anystore": o, s = 8 * r.randrange(8) + 2, src(); out += [f"sdl {s},{o}($7)", f"sdr {s},{o + 7}($7)"]
        elif k in ("mult", "dmult"): a, b = src(), src(); out += [f"{k} {a},{b}", f"mflo {dst()}"]
        elif k == "branch": label += 1; out += ["bne $0,$0,2f", f"daddu {dst()},{src()},{src()}"]
    return out + (["2:"] if label else [])

LOADS = [("lbu", 1), ("lb", 1), ("lhu", 2), ("lh", 2), ("lw", 4), ("lwu", 4), ("ld", 8)]
STORES = [("sb", 1), ("sh", 2), ("sw", 4), ("sd", 8)]

def moving(r):
    """The second style.  $5 and $6 walk through what is read, $7 through what is written."""
    kinds = r.choice([dict(alu=6, shift=3, load=3, store=1), dict(alu=5, shift=2, load=3, store=2, branch=1), dict(alu=4, shift=2, load=4, store=2),
                      dict(alu=6, shift=2, load=2, store=1, branch=2), dict(alu=6, shift=2, load=2, store=1, dmult=1, branch=1),
                      dict(alu=5, shift=2, load=3, store=1, move=1), dict(alu=5, shift=1, load=2, store=1, anyload=1, anystore=1, branch=1)])
    regs = [f"${i}" for i in (2, 3, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25)]
    near = r.random(); recent, out, skip = regs[:3], [], 0
    src = lambda: r.choice(recent[-3:]) if r.random() < near else r.choice(regs)
    def dst():
        d = r.choice(regs); recent.append(d); return d
    names, weights = list(kinds), list(kinds.values())
    def one(k):
        if k == "alu": a, b = src(), src(); return [f"{r.choice(['daddu', 'dsubu', 'and', 'or', 'xor', 'addu'])} {dst()},{a},{b}"]
        if k == "shift": a = src(); return [f"{r.choice(['dsll', 'dsrl', 'sll', 'srl'])} {dst()},{a},{r.choice([1, 8, 15, 16])}"]
        if k == "load": op, size = r.choice(LOADS); return [f"{op} {dst()},{size * r.randrange(64 // size)}({r.choice(['$5', '$6'])})"]
        if k == "store": op, size = r.choice(STORES); return [f"{op} {src()},{size * r.randrange(64 // size)}($7)"]
        if k == "anyload": o, d = 8 * r.randrange(7) + r.randrange(1, 8), dst(); return [f"ldl {d},{o}($5)", f"ldr {d},{o + 7}($5)"]
        if k == "anystore": o, v = 8 * r.randrange(7) + r.randrange(1, 8), src(); return [f"sdl {v},{o}($7)", f"sdr {v},{o + 7}($7)"]
        if k == "dmult": a, b = src(), src(); return [f"dmult {a},{b}", f"mflo {dst()}"]
        if k == "move": a, c = src(), src(); return [f"{r.choice(['movn', 'movz'])} {dst()},{a},{c}"]
    for _ in range(r.randint(4, 24)):
        k = r.choices(names, weights)[0]
        if k == "branch":                               # on a bit, or on three bits, of something just calculated; it skips 1 to 3 instructions
            if skip: continue
            out += [f"andi $1,{src()},{r.choice([1, 1, 2, 7, 12])}".replace("$1,", "$3,", 1), f"{r.choice(['beq', 'bne'])} $3,$0,2f"]
            out += one(r.choice(["alu", "shift"])) if r.random() < .5 else ["nop"]          # the instruction behind the branch is always executed
            skip = r.randint(1, 3)
        else:
            out += one(k)
            if skip:
                skip -= 1
                if not skip: out.append("2:")
    if skip: out.append("2:")
    # A halfword, word or doubleword must lie at a multiple of its size (the offsets do): the step keeps it so.
    widest = max([n for x in out for op, n in LOADS + STORES if x.startswith(op + " ")], default=1)
    step = r.choice([s for s in (1, 2, 4, 8, 16) if s % widest == 0])
    return out + [f"addiu $5,$5,{step}", f"addiu $6,$6,{step}", f"addiu $7,$7,{step}"], r.randrange(16)

def floating(r, moves):
    """The third style.  $f0..$f9 hold doubles and $f10..$f15 floats, all of them zero (setup_float in kmain.c says
    why); $f16..$f18 hold 4.0, $f19 what is compared with it.  $3 is the index for ldxc1, $5, $6 and $7 as above."""
    kinds = r.choice([dict(dadd=4, dmul=3, dload=3, dstore=2), dict(madd=4, dload=4, dstore=2, alu=2), dict(dadd=3, dmul=3, dload=2, dstore=1, alu=4, load=1),
                      dict(sadd=4, smul=3, sload=3, sstore=2, alu=2), dict(dadd=3, dmul=2, convert=2, dload=2, dstore=1, move=2),
                      dict(dadd=3, dmul=3, dload=2, dstore=1, branch=2, alu=2), dict(dadd=4, dmul=3, dload=3, dstore=1, divide=1),
                      dict(dadd=3, madd=2, indexed=4, dload=1, alu=1), dict(sadd=3, smul=2, smadd=2, sload=3, sstore=1, load=1, store=1, alu=2)])
    ints = [f"${i}" for i in (2, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25)]
    near = r.random(); skip = 0; out = []
    files = dict(i=ints, d=[f"$f{i}" for i in range(10)], s=[f"$f{i}" for i in range(10, 16)]); recent = {k: v[:3] for k, v in files.items()}
    src = lambda k: r.choice(recent[k][-3:]) if r.random() < near else r.choice(files[k])
    def dst(k):
        d = r.choice(files[k]); recent[k].append(d); return d
    def one(k):
        t = "s" if k[0] == "s" and k != "store" else "d"
        if k == "alu": a, b = src("i"), src("i"); return [f"{r.choice(['daddu', 'dsubu', 'and', 'or', 'xor', 'addu'])} {dst('i')},{a},{b}"]
        if k == "load": return [f"ld {dst('i')},{8 * r.randrange(8)}($6)"]
        if k == "store": return [f"sd {src('i')},{8 * r.randrange(8)}($7)"]
        if k[1:] == "add": a, b = src(t), src(t); return [f"{r.choice(['add', 'add', 'sub'])}.{t} {dst(t)},{a},{b}"]
        if k[1:] == "mul": a, b = src(t), src(t); return [f"mul.{t} {dst(t)},{a},{b}"]
        if k in ("madd", "smadd"):
            t = "s" if k == "smadd" else "d"; a, b, c = src(t), src(t), src(t); return [f"{r.choice(['madd', 'madd', 'msub'])}.{t} {dst(t)},{a},{b},{c}"]
        if k == "dload": return [f"ldc1 {dst('d')},{8 * r.randrange(8)}($5)"]
        if k == "sload": return [f"lwc1 {dst('s')},{4 * r.randrange(16)}($5)"]
        if k == "dstore": return [f"sdc1 {src('d')},{8 * r.randrange(8)}($7)"]
        if k == "sstore": return [f"swc1 {src('s')},{4 * r.randrange(16)}($7)"]
        if k == "indexed": return [f"ldxc1 {dst('d')},$3($5)"] if r.random() < .7 else [f"sdxc1 {src('d')},$3($7)"]
        if k == "convert": op, a, b = r.choice([("cvt.s.d", "d", "s"), ("cvt.d.s", "s", "d"), ("trunc.w.d", "d", "d")]); x, d = src(a), dst(b); return [f"{op} {d},{x}"] + ([f"cvt.d.w {d},{d}"] if op == "trunc.w.d" else [])
        if k == "move":
            op, a = r.choice(["mov.d", "neg.d", "abs.d", "movn.d", "dmfc1", "dmtc1"]), src("d")
            return [f"dmfc1 {dst('i')},{a}"] if op == "dmfc1" else [f"dmtc1 $0,{dst('d')}"] if op == "dmtc1" else [f"{op} {dst('d')},{a}" + (f",{src('i')}" if op == "movn.d" else "")]
        if k == "divide": a = src("d"); return [r.choice([f"div.d {dst('d')},{a},$f16", f"div.s {dst('s')},{src('s')},$f18", f"sqrt.d {dst('d')},{a}"])]
    names, weights = list(kinds), list(kinds.values())
    for _ in range(r.randint(4, 24)):
        k = r.choices(names, weights)[0]
        if k == "branch":                               # on a number that was just read: 0 to 7, less than 4 or not
            if skip: continue
            out += [f"ldc1 $f19,{8 * r.randrange(8)}($6)", "c.lt.d $f19,$f16", f"{r.choice(['bc1t', 'bc1f'])} 2f"]
            out += one("dadd") if r.random() < .5 else ["nop"]
            skip = r.randint(1, 3)
        else:
            out += one(k)
            if skip:
                skip -= 1
                if not skip: out.append("2:")
    if skip: out.append("2:")
    if moves: step = r.choice([8, 16]); out += [f"addiu $5,$5,{step}", f"addiu $6,$6,{step}", f"addiu $7,$7,{step}"]
    return out, r.randrange(16) if moves else 0

if __name__ == "__main__":
    count, seed = int(sys.argv[1]) if len(sys.argv) > 1 else 120, int(sys.argv[2]) if len(sys.argv) > 2 else 1
    name = sys.argv[3] if len(sys.argv) > 3 else "combo"; style = sys.argv[4] if len(sys.argv) > 4 else "fixed"
    r = random.Random(seed)
    print(f"# written by combos.py {count} {seed} {name} {style}")
    for i in range(count):
        if style == "fixed":
            print(f"@ {name} {i:03d}\n%setup random\n%init addiu $7,$5,4096")
            for x in loop(r): print(x if x.endswith(":") else "\t" + x)
        elif style == "float":
            body, align = floating(r, i % 2)            # the stores go behind the 8 KB that are read, in bufb
            print(f"@ {name} {i:03d}\n%setup float\n%iter 512\n%align {align}\n%init li $7,24576\n%init addu $7,$7,$6\n%init li $3,24\n%init li $2,4")
            print("%init mtc1 $2,$f16\n%init cvt.s.w $f18,$f16\n%init cvt.d.w $f16,$f16\n%init dmtc1 $0,$f19")
            print("\n".join(f"%init dmtc1 $0,$f{k}" for k in range(16)))
            for x in body: print(x if x.endswith(":") else "\t" + x)
        else:
            body, align = moving(r)                     # 512 rounds of at most 16 bytes: 8 KB of each of the three arrays
            print(f"@ {name} {i:03d}\n%setup random\n%iter 512\n%align {align}\n%init li $7,24576\n%init addu $7,$7,$6")
            for x in body: print(x if x.endswith(":") else "\t" + x)
