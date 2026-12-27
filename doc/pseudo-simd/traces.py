#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Milan Malich
"""traces.py -- the register pictures of ../pseudo-simd.md.

Each picture is calculated with the formulas of the text and compared with
plain arithmetic, so a wrong formula stops the script.

  traces.py            print all pictures
  traces.py --check    is every picture in ../pseudo-simd.md as calculated?"""
import os, struct, sys

M = (1 << 64) - 1
def ALL4(x): return x * 0x0001000100010001 & M
BIAS, ONE, LOW, HIGH = ALL4(0x8000), ALL4(1), ALL4(0xFF), ALL4(0xFF00)
EVEN, ODD, LOWER = 0x0000FFFF0000FFFF, 0xFFFF0000FFFF0000, 0xFFFFFFFF
def total(a): return sum(x << 16 * (3 - i) for i, x in enumerate(a)) & M    # a[0] = lane 3; sum form
def memory(a): return sum((x & 0xFFFF) << 16 * (3 - i) for i, x in enumerate(a))
def lanes(v): return [v >> 16 * i & 0xFFFF for i in (3, 2, 1, 0)]
def numbers(s): return [x - 32768 for x in lanes(s + BIAS & M)]             # what a sum form means
def signed(v): return [x - 65536 if x > 32767 else x for x in lanes(v)]
def data(v): return [v >> 8 * i & 0xFF for i in range(7, -1, -1)]

# ---- drawing: a lane is 9 characters wide, a byte 4, half a register 19 ----
def h4(v): return ["%04x" % x for x in lanes(v)]
def h8(v): return ["%02x" % x for x in data(v)]
def dec(a): return [str(x) for x in a]
def lst(a): return ", ".join(str(x) for x in a)
WIDTH = 39
def box(rows, label, head=("lane 3", "lane 2", "lane 1", "lane 0")):
    """rows: (label, cells from the upper end, note), None = a line between"""
    def cuts(cells): w = (WIDTH + 1) // len(cells); return {w * i - 1 for i in range(1, len(cells))}
    def rule(up, down):
        l, r = ("┌", "┐") if up is None else ("└", "┘") if down is None else ("├", "┤")
        u, d = up or set(), down or set()
        return " " * label + l + "".join("┼" if i in u and i in d else "┴" if i in u else "┬" if i in d else "─" for i in range(WIDTH)) + r
    out, last = [], None
    if head: out.append((" " * (label + 1) + " ".join(x.center(9) for x in head)).rstrip())
    for r in rows:
        if r is None: line = True; continue
        text, cells, note = r; c = cuts(cells)
        if last is None or c != last or line: out.append(rule(last, c))
        line = False; w = (WIDTH + 1) // len(cells) - 1
        out.append((text.ljust(label) + "│" + "│".join(x.center(w) for x in cells) + "│  " + note).rstrip())
        last = c
    out.append(rule(last, None))
    return "\n".join(out)

T = {}
# ---- the register ----
T["views"] = box([("", ["1 number of 64 bits"], ""),
    ("", ["32 bits", "32 bits"], "2 numbers, for example 16.16 fixed point"),
    ("", ["lane 3", "lane 2", "lane 1", "lane 0"], "4 numbers of 16 bits: the usual case"),
    ("", ["b"] * 8, "8 bytes, for example pixels")], 0, None).replace("┌", "bit 63" + " " * 30 + "bit 0\n┌", 1)
a, b = [7, 300, 100, 5], [40, 30, 20, 10]; r = [x + y for x, y in zip(a, b)]
assert lanes(total(a) + total(b)) == r
T["add"] = box([("a", h4(total(a)), lst(a)), ("b", h4(total(b)), lst(b)), None, ("a + b", h4(total(a) + total(b)), lst(r))], 9)

# ---- what the hardware does not do ----
a, b = [7, 300, 65530, 5], [0, 0, 10, 0]; s = total(a) + total(b)
assert lanes(s) == [7, 301, 4, 5]
T["overflow"] = box([("a", h4(total(a)), lst(a)), ("b", h4(total(b)), lst(b)), None,
    ("a + b", h4(s), "lane 1: 65540 = 10004 in hex, the 1 went to lane 2")], 9)
a = [7, 300, 100, 5]; v = total(a); assert lanes(v >> 4 & ALL4(0x0FFF)) == [x >> 4 for x in a]
T["leak"] = box([("a", h4(v), lst(a)), ("a >> 4", h4(v >> 4), "the first digit of each lane came from the left"),
    ("& 0fff each", h4(v >> 4 & ALL4(0x0FFF)), lst(x >> 4 for x in a) + ": right")], 13)

# ---- eight pixels ----
px, t = [60, 0, 90, 10, 128, 255, 40, 200], 160
x = sum(p << 8 * (7 - i) for i, p in enumerate(px)); e, o = x & LOW, x >> 8 & LOW; y = (e * t >> 8 & LOW) | (o * t & HIGH)
want = [p * t // 256 for p in px]; assert data(y) == want and e * t <= M and o * t <= M
assert lanes(e * t) == [p * t for p in px[1::2]] and lanes(o * t) == [p * t for p in px[::2]]
T["fade"] = box([("x", h8(x), lst(px)),
    ("even = x & LOW", h4(e), lst(px[1::2])), ("even * t", h4(e * t), "four products from one dmult"),
    ("(even * t >> 8) & LOW", h4(e * t >> 8 & LOW), "/ 256: the upper byte of each product"), None,
    ("odd = (x >> 8) & LOW", h4(o), lst(px[::2])), ("odd * t", h4(o * t), "four products from the second dmult"),
    ("odd * t & HIGH", h4(o * t & HIGH), "/ 256, and already in the right place"),
    ("both joined with |", h8(y), lst(want))], 23)

# ---- negative numbers ----
assert 300000 - 1 == 299999 and 299999 + 3 == 300002 and 299999 + 500500 == 800499
n = [-7, 300, -1, 5]; m, s = memory(n), total(n); u = s + BIAS & M
assert u == m ^ BIAS and lanes(u) == [z + 32768 for z in n] and numbers(s) == n and (u ^ BIAS) == m
T["bias"] = box([("the four numbers", dec(n), ""), None, ("s, their sum form", h4(s), "012b is 299: lane 1 borrowed from lane 2"),
    ("u = s + BIAS", h4(u), "every lane is its number + 8000")], 19)
c = [0, 0, 5, 0]; bad, good = m + memory(c) & M, s + total(c) & M
assert signed(bad) == [-7, 301, 4, 5] and numbers(good) == [-7, 300, 4, 5] == signed(good)
T["repair"] = box([("as in memory", h4(m), lst(n)), ("+ 5 in lane 1", h4(bad), "lane 2 is 301: wrong"), None,
    ("sum form", h4(s), lst(n)), ("+ 5 in lane 1", h4(good), "300 and 4: the carry paid the borrow back")], 15)
b = [40, 30, 20, 10]; w = memory(b); r = [p + q for p, q in zip(n, b)]
two = (m ^ BIAS) + (w ^ BIAS) & M; one = two - BIAS & M; assert signed(one ^ BIAS) == r and lanes(one) == [z + 32768 for z in r]
T["signed-add"] = box([("x", h4(m), "from memory: " + lst(n)), ("y", h4(w), "from memory: " + lst(b)), None,
    ("x ^ BIAS", h4(m ^ BIAS), "BIAS once"), ("y ^ BIAS", h4(w ^ BIAS), "BIAS once"),
    ("both added", h4(two), "BIAS twice: nobody can read this, but it is exact"),
    ("- BIAS", h4(one), "BIAS once: every lane is its number + 8000"),
    ("^ BIAS", h4(one ^ BIAS), "for memory: " + lst(r))], 13)

# ---- operations ----
sh = [0x1000, 0x1001, 0x1002, 0x1003]; raw = struct.pack(">4H", *sh); pc = struct.pack("<4H", *sh)
def order(v): return ["x[%d]" % (i & 15) for i in lanes(v)]
big, little = int.from_bytes(raw, "big"), int.from_bytes(pc, "little"); assert lanes(big) == sh and lanes(little) == sh[::-1]
T["order"] = box([("on an SGI (big-endian)", order(big), "the same order as in memory"), ("on a PC (little-endian)", order(little), "the other way round")], 25)
q = u >> 4; k = q & ALL4(0x0FFF); z = k - ALL4(0x0800) & M; assert numbers(z) == [p >> 4 for p in n]
T["shift"] = box([("a", h4(s), "sum form: " + lst(n)), ("+ BIAS", h4(u), "every lane is its number + 8000"),
    (">> 4", h4(q), "the first digit came from the lane above"), ("& 0fff each", h4(k), "every lane is its result + 0800"),
    ("- 0800 each", h4(z), "sum form: " + lst(numbers(z)))], 13)
v = [255, 300, 100, -20]; f = total(v) + BIAS & M; rows = [("f = a + BIAS", h4(f), "a = " + lst(v))]
t = f & BIAS; rows.append(("t = f & BIAS", h4(t), "8000 where the number is not negative"))
g = t - (t >> 15); rows.append(("t - (t >> 15)", h4(g), "8000 - 1 = 7fff: a mask from one bit"))
f &= g; assert lanes(f) == [max(p, 0) for p in v]; rows += [("f &= that", h4(f), "bias gone, negative number 0: " + lst(lanes(f))), None]
t = f & ALL4(0x100); rows.append(("t = f & 0100 each", h4(t), "0100 where the number is above 255"))
g = t - (t >> 8); rows.append(("t - (t >> 8)", h4(g), "0100 - 1 = 00ff"))
f = (f | g) & LOW; assert lanes(f) == [min(max(p, 0), 255) for p in v]; rows.append(("(f | that) & LOW", h4(f), lst(lanes(f))))
T["limit"] = box(rows, 19)
v, w = [30000, -30000, 1000, -5], [10000, -10000, -3000, 7]; a, b = memory(v), memory(w); K, H = ALL4(0x7FFF), BIAS
f = (a & K) + (b & K) ^ (a ^ b) & H; over = (a ^ f) & (b ^ f) & H; mask = over - (over >> 15) | over; end = K + (a >> 15 & ONE); r = f ^ (f ^ end) & mask
assert signed(r) == [max(-32768, min(32767, p + q)) for p, q in zip(v, w)] and lanes(f) == [p + q & 0xFFFF for p, q in zip(v, w)]
T["saturate"] = box([("a", h4(a), "in memory form: " + lst(v)), ("b", h4(b), lst(w)), None,
    ("s", h4(f), "each sum modulo 65536: " + lst(signed(f))), ("over", h4(over), "8000 where the sum went over"),
    ("m", h4(mask), "ffff where the sum went over"), ("end", h4(end), "7fff, or 8000 where a is negative"),
    ("s ^ ((s ^ end) & m)", h4(r), lst(signed(r)))], 21)
a, b = [10, 200, 90, 0], [50, 100, 90, 255]; A, B = total(a), total(b); d = A - B + BIAS & M; g = d >> 15 & ONE; mask = (g << 16) - g & M
c = B ^ ((A ^ B) & mask); assert lanes(c) == [max(p, q) for p, q in zip(a, b)]
T["choose"] = box([("a", h4(A), lst(a)), ("b", h4(B), lst(b)), None,
    ("a - b + BIAS", h4(d), "8000 and more where a >= b"), ("m = (that >> 15) & ONE", h4(g), "1 where a >= b"),
    ("m = (m << 16) - m", h4(mask), "ffff where a >= b"), ("b ^ ((a ^ b) & m)", h4(c), "a or b: " + lst(lanes(c)))], 24)
v, c = [100, -50, 7, -300], 362; u = total(v) + BIAS & M; e, o = u & EVEN, u >> 16 & EVEN
un = ((1 << 23) - c * 32768) * 0x100000001 & M; pe, po = e * c + un & M, o * c + un & M
r = ((pe >> 8 & EVEN) | (po << 8 & ODD)) - BIAS & M; assert numbers(r) == [p * c >> 8 for p in v]
def h32(v): return ["%s %s %s" % (s[:2], s[2:6], s[6:]) for s in ("%08x" % (v >> 32), "%08x" % (v & LOWER))]
T["multiply"] = box([("u = a + BIAS", h4(u), "a = " + lst(v)), None,
    ("e = u & EVEN", h4(e), "lanes 2 and 0, with 32 bits of room each"), ("e * c + UNBIAS", h32(pe), "result + 8000 in the middle 16 bits"), None,
    ("o = (u >> 16) & EVEN", h4(o), "lanes 3 and 1"), ("o * c + UNBIAS", h32(po), "the same"),  None,
    ("middle parts joined", h4(r + BIAS & M), "every lane is its result + 8000"), ("- BIAS", h4(r), "sum form: " + lst(numbers(r)))], 22)
v, c = [100, -50, 7, -300], 106; u = total(v) + BIAS & M; h, l = u >> 8 & LOW, u & LOW
hc, lc = h * c, l * c; t = hc + (lc >> 8 & LOW); r = t - ALL4(128 * c) & M; assert numbers(r) == [p * c >> 8 for p in v]
T["fraction"] = box([("u = a + BIAS", h4(u), "a = " + lst(v)), None,
    ("h = (u >> 8) & LOW", h4(h), "the upper byte of each lane"), ("h * c", h4(hc), "at most 255 * 256, so it fits"), None,
    ("l = u & LOW", h4(l), "the lower byte"), ("l * c", h4(lc), "the same"), ("(l * c >> 8) & LOW", h4(lc >> 8 & LOW), "divided by 256, rounded down"), None,
    ("h * c + that", h4(t), "every lane is its result + 128 * c, here + 3500"), ("- 128 * c each", h4(r), "sum form: " + lst(numbers(r)))], 22)
for c in (39, 99, 255, 256):                              # a negative constant: rounded up, then taken off
    for v in ([100, -50, 7, -300], [32767, -32767, 1, -1], [0, 255, 256, -256]):
        u = total(v) + BIAS & M; h, l = u >> 8 & LOW, u & LOW; r = ALL4(128 * c) - (h * c + (l * c + LOW >> 8 & LOW)) & M
        assert numbers(r) == [p * -c >> 8 for p in v]
x = 0x0041000000FF0100; L7, H1, ONE8 = 0x7F7F7F7F7F7F7F7F, 0x8080808080808080, 0x0101010101010101
z = ~((x & L7) + L7 | x) & H1 & M; assert data(z) == [0x80 * (b == 0) for b in data(x)]
y = 0x00417FFF80FFFEFF; f = (y & L7) + ONE8 & y & H1; assert data(f) == [0x80 * (b == 255) for b in data(y)]
T["bytes"] = box([("x", h8(x), ""), ("((x & L7) + L7) | x", h8((x & L7) + L7 | x), "below 80 only where the byte is 0"), ("~that & H1", h8(z), "80 in each byte that is 0"), None,
    ("y", h8(y), ""), ("(y & L7) + ONE8", h8((y & L7) + ONE8), "80 where the lower seven bits are all set"), ("that & y & H1", h8(f), "80 in each byte that is 255")], 22, None)
def D8(v): return sum((x & 0xFF) << 8 * (7 - i) for i, x in enumerate(v))
def pick(v, w): return [p if q else 0 for p, q in zip(v, w)]
pa, pb = [200, 16, 128, 255, 0, 100, 127, 60], [100, 32, 128, 1, 5, 200, 1, 60]; a, b = D8(pa), D8(pb); differ = (a ^ b) & H1
s = (a & L7) + (b & L7); assert s <= M and data(s ^ differ) == [p + q & 255 for p, q in zip(pa, pb)]
T["add8"] = box([("a", h8(a), lst(pa)), ("b", h8(b), lst(pb)), None, ("s = (a & L7) + (b & L7)", h8(s), "at most 7f + 7f = fe: nothing leaves a byte"),
    ("(a ^ b) & H1", h8(differ), "the two upper bits added, without a carry"), ("s ^ that", h8(s ^ differ), lst(data(s ^ differ)))], 24, None)
carry = (a ^ ((a ^ s) & (a ^ b))) & H1; assert data(carry) == [0x80 * (p + q > 255) for p, q in zip(pa, pb)]
mask = (carry << 1) - (carry >> 7) & M; r = (s ^ differ) | mask; assert data(r) == [min(p + q, 255) for p, q in zip(pa, pb)]
T["carry8"] = box([("s ^ ((a ^ b) & H1)", h8(s ^ differ), "the sum modulo 256, as above"), ("carry", h8(carry), "80 where the sum is above 255"),
    ("(carry << 1) - (carry >> 7)", h8(mask), "100 - 1 = ff: a mask"), ("both joined with |", h8(r), lst(data(r)))], 28, None)
t = (a | H1) - (b & L7); assert t >= 0; ge = (t ^ ((t ^ a) & (a ^ b))) & H1; assert data(ge) == [0x80 * (p >= q) for p, q in zip(pa, pb)]
mask = (ge << 1) - (ge >> 7) & M; c = b ^ ((a ^ b) & mask); assert data(c) == [max(p, q) for p, q in zip(pa, pb)]
T["compare8"] = box([("a", h8(a), lst(pa)), ("b", h8(b), lst(pb)), None, ("t = (a | H1) - (b & L7)", h8(t), "80 and more: a's lower bits >= b's"),
    ("ge", h8(ge), "80 where a >= b"), ("m = (ge << 1) - (ge >> 7)", h8(mask), "ff where a >= b"), ("b ^ ((a ^ b) & m)", h8(c), "the larger: " + lst(data(c)))], 26, None)
sg = lambda v: [x - 256 if x > 127 else x for x in v]
assert data((t ^ ((t ^ b) & (a ^ b))) & H1) == [0x80 * (p >= q) for p, q in zip(sg(pa), sg(pb))]
d = (t ^ ~((a ^ b) | L7)) & M; assert data(d) == [p - q & 255 for p, q in zip(pa, pb)] and data(d & mask) == [max(p - q, 0) for p, q in zip(pa, pb)]
big = c - (c ^ a ^ b); assert data(big) == [abs(p - q) for p, q in zip(pa, pb)]
f = D8([0, 0, 0, 128, 0, 0, 128, 0]); g1 = f | f >> 8; g2 = g1 | g1 >> 16; g3 = g2 | g2 >> 32; o = g3 >> 7; o2 = o + (o >> 8); o3 = o2 + (o2 >> 16); o4 = o3 + (o3 >> 32); assert 8 - (o4 & 15) == 3
T["first8"] = box([("f", h8(f), "from a test: bytes 3 and 6 (from 0) passed it"), ("f |= f >> 8", h8(g1), "each flag also in the byte behind it"),
    ("f |= f >> 16", h8(g2), "and in the next two"), ("f |= f >> 32", h8(g3), "the first flag and everything behind it"), None,
    ("f >>= 7", h8(o), "ones, to be counted"), ("f += f >> 8", h8(o2), "pairs"), ("f += f >> 16", h8(o3), "groups of four"),
    ("f += f >> 32", h8(o4), "the last byte is the sum: 5, and 8 - 5 = 3")], 13, None)
q4 = [[200, 16, 128, 255, 0, 100, 127, 60], [100, 32, 128, 255, 5, 200, 1, 60], [101, 33, 127, 255, 0, 100, 0, 61], [102, 35, 128, 254, 0, 100, 0, 61]]
L2, L6, TWO = 3 * ONE8, 0x3F * ONE8, 2 * ONE8; v = [D8(x) for x in q4]; up = sum(x >> 2 & L6 for x in v); lo = sum(x & L2 for x in v) + TWO; r = up + (lo >> 2 & L2)
want = [(sum(x) + 2) >> 2 for x in zip(*q4)]; assert data(r) == want and max(data(up)) <= 252 and max(data(lo)) <= 14
T["quarter"] = box([(n, h8(x), lst(p)) for n, x, p in zip("abcd", v, q4)] + [None, ("upper", h8(up), "the four (x >> 2) & 3f added: at most fc"),
    ("lower", h8(lo), "the four x & 03 added, and 2: at most 0e"), ("upper + ((lower >> 2) & 03)", h8(r), lst(want))], 28, None)
p4 = [60, 0, 90, 10]; x = sum(p << 8 * (3 - i) for i, p in enumerate(p4)); y = (x | x << 16) & EVEN; z = (y | y << 8) & LOW; assert lanes(z) == p4
T["expand"] = box([("x", h8(x), "four bytes from memory: " + lst(p4)), ("x | (x << 16)", h8(x | x << 16), "a copy two bytes further up"), ("& EVEN", h8(y), "two bytes in each half"),
    ("x | (x << 8)", h8(y | y << 8), "a copy one byte further up"), ("& LOW", h8(z), "one byte in each lane: " + lst(p4))], 16)
q = (z | z >> 8) & EVEN; assert (q | q >> 16) & LOWER == x
a, b, c, d = [sum(((0xA + i) * 16 + j) << 16 * (3 - j) for j in range(4)) for i in range(4)]; M0 = [a, b, c, d]
def rows4(v, notes): return [(f"{n}", h4(x), t) for n, x, t in zip("abcd", v, notes)]
t = (b >> 16 ^ a) & EVEN; a ^= t; b ^= t << 16; t = (d >> 16 ^ c) & EVEN; c ^= t; d ^= t << 16; M1 = [a, b, c, d]
t = (c >> 32 ^ a) & LOWER; a ^= t; c ^= t << 32; t = (d >> 32 ^ b) & LOWER; b ^= t; d ^= t << 32; M2 = [a, b, c, d]
assert all(lanes(M2[j])[i] == lanes(M0[i])[j] for i in range(4) for j in range(4))
T["transpose"] = "\n\n".join([box(rows4(M0, ["before: the rows a0 to a3, b0 to b3, ...", "", "", ""]), 4),
    box(rows4(M1, ["after lines 1 and 2: pairs exchanged", "", "", ""]), 4, None), box(rows4(M2, ["after lines 3 and 4: halves exchanged", "", "", ""]), 4, None)])
name = {0: "00"}
def col(base, ch): return total([name.setdefault(base + i, f"{ch}{i}") and base + i for i in (3, 2, 1, 0)])
r, g, b = col(0x10, "R"), col(0x20, "G"), col(0x30, "B")
def nm(v): return [name[i] for i in data(v)]
rg = r | g << 8; t = (rg >> 16 ^ b) & EVEN; p, q = b ^ t, rg ^ t << 16
assert nm(p) == "00 B3 G3 R3 00 B1 G1 R1".split() and nm(q) == "00 B2 G2 R2 00 B0 G0 R0".split()
T["pixels"] = box([("r", nm(r), "red, 0..255 in each lane"), ("g", nm(g), "green"), ("b", nm(b), "blue"), None, ("r |= g << 8", nm(rg), "green moved into the empty bytes"), None,
    ("p", nm(p), "pixels 3 and 1"), ("q", nm(q), "pixels 2 and 0")], 13)
def four(base, ch, first):                                # the colour of the pixels first, first + 2, ...
    return total([name.setdefault(base + i, f"{ch}{i}") and base + i for i in range(first, 8, 2)])
a, b, c = four(16, "R", 0) << 8 | four(32, "G", 0), four(48, "B", 0) << 8 | four(16, "R", 1), four(32, "G", 1) << 8 | four(48, "B", 1)
p, q, r = a & ODD | b >> 16 & EVEN, c & ODD | a & EVEN, b << 16 & ODD | c & EVEN; v = [nm(x) for x in (p, q, r)]
assert v[0][:4] + v[1][:4] + v[2][:4] + v[0][4:] + v[1][4:] + v[2][4:] == [f"{ch}{i}" for i in range(8) for ch in "RGB"]
T["rgb24"] = box([("a = re << 8 | ge", nm(a), "red and green of the pixels 0, 2, 4, 6"), ("b = be << 8 | ro", nm(b), "their blue, and red of 1, 3, 5, 7"),
    ("c = go << 8 | bo", nm(c), "green and blue of 1, 3, 5, 7"), None, ("p", v[0], "the first and the fourth word of the picture"),
    ("q", v[1], "the second and the fifth"), ("r", v[2], "the third and the sixth")], 17, None)

# ---- other widths ----
z, dz = 0x00401234, 0x00019000; zs = [z + i * dz for i in range(4)]; a, b = zs[0] << 32 | zs[2], zs[1] << 32 | zs[3]; r = a & ODD | b >> 16 & EVEN
assert b == a + (dz << 32 | dz) and lanes(r) == [i >> 16 for i in zs]
T["pairs"] = box([("", ["whole", "fraction", "whole", "fraction"], ""), None, ("a", h4(a), "numbers 0 and 2"), ("b = a + step", h4(b), "numbers 1 and 3"), None,
    ("a & ODD", h4(a & ODD), "the whole parts of 0 and 2"), ("(b >> 16) & EVEN", h4(b >> 16 & EVEN), "the whole parts of 1 and 3"),
    ("joined with |", h4(r), "numbers 0, 1, 2, 3 for one store")], 18, None)
addr, frac, step = 0x10012340, 0xC000, 0x6000; v = addr << 32 | frac << 16; st = 1 << 32 | step << 16; rows = [("", ["address", "fraction", "free"], "")]
def three(v): return ["%08x" % (v >> 32), "%04x" % (v >> 16 & 0xFFFF), "%04x" % (v & 0xFFFF)]
def box3(rows, label):
    f = lambda c: "│" + c[0].center(19) + "│" + c[1].center(9) + "│" + c[2].center(9) + "│"
    l = lambda x, y, z: " " * label + x + "─" * 19 + y + "─" * 9 + y + "─" * 9 + z
    out = [l("┌", "┬", "┐"), " " * label + f(rows[0][1]), l("├", "┼", "┤")]
    return "\n".join(out + [(t.ljust(label) + f(c) + "  " + n).rstrip() for t, c, n in rows[1:]] + [l("└", "┴", "┘")])
pos = (addr << 16) + frac
for i in range(4):
    assert v >> 32 == pos >> 16 and v >> 16 & 0xFFFF == pos & 0xFFFF
    old = (v - st) >> 16 & 0xFFFF
    rows.append(("x" if i == 0 else "x += dx", three(v), "dx is 1 and 6000/10000" if i == 0 else f"{old:04x} + 6000 = {old + step:x}: " + ("the 1 goes into the address" if old + step > 0xFFFF else "no carry")))
    v += st; pos += (1 << 16) + step
T["carry"] = box3(rows, 9)

if __name__ == "__main__":
    if sys.argv[1:] == ["--check"]:
        text = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "pseudo-simd.md"), encoding="utf-8").read()
        missing = [k for k, v in T.items() if f"```\n{v}\n```\n" not in text]
        print("missing or different: " + ", ".join(missing) if missing else f"all {len(T)} pictures are in the text as calculated")
        sys.exit(bool(missing))
    for k, v in T.items(): print(f"---- {k}\n{v}\n")
