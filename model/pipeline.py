"""pipeline.py -- one loop as `r10k -v` calculated it: every instruction with its times.

view.py draws it, `model.py konata` writes it for the viewer Konata."""
import os, re, subprocess, tempfile
import model

UNITS = {"1": "ALU 1", "2": "ALU 2", "A": "address unit and cache", "F": "FP adder", "M": "FP multiplier", "D": "FP divider", "G": "graduation unit"}
HELD = {"s": "an older store writes the same bytes", "w": "its set of the cache is taken (two addresses 16 KB apart)", "m": "four misses are under way already",
        "T": "TLB miss: it waits until it is the oldest instruction",
        "b": "a store that has just graduated, or an older load, has the cache: again after 4 cycles",
        "o": "ldl and the like: the old value of the register, or an older store, is not finished: again after 4 cycles"}
PHASES = {"fetch": "fetched, not decoded yet", "decode": "decoded", "queue": "waits in its queue", "exec": "at work", "held": "the access is held back",
          "data": "waits for the line", "done": "finished, waits to graduate in order", "grad": "graduates", "squash": "thrown away: a wrongly predicted path"}


class Insn:
    """One line `i ...` of `r10k -v`."""
    def __init__(self, names, values):
        for n, v in zip(names, values):
            setattr(self, n, v if n in ("kind", "unit") else int(v, 16) if n in ("pc", "word", "addr") else int(v))
        self.end = self.graduated if self.graduated >= 0 else self.squashed
        self.text = ""

    def letter(self):
        return "T" if self.tlb else "s" if self.why & 1 else "w" if self.why & 2 else "m" if self.why & 4 else "b" if self.why & 8 else "o" if self.why & 16 else ""

    def phases(self):
        """[(first cycle, the cycle after the last one, phase, letter)]: what the bar is made of."""
        end, p = self.end, []
        if 0 <= self.fetched < self.decoded: p.append((self.fetched, self.decoded, "fetch", ""))
        p.append((self.decoded, self.decoded + 1, "decode", "D"))
        if self.issued < 0:
            if self.ready >= 0: p.append((self.ready, end, "done", ""))             # a nop or a jump: nothing to do
            else: p.append((self.decoded + 1, end, "queue", ""))                    # thrown away before its turn came
        else:
            ready = self.ready if self.ready >= 0 else min(end, self.again + 1) if self.kind == "pref" else end      # a prefetch does not wait for its line
            if self.issued > self.decoded + 1: p.append((self.decoded + 1, self.issued, "queue", ""))
            if self.unit == "A":
                p.append((self.issued, self.issued + 1, "exec", "A"))
                if self.again > self.issued: p += [(self.issued + 1, self.again, "held", self.letter()), (self.again, self.again + 1, "exec", "A")]
                elif self.ready < 0 and self.kind == "load": p.append((self.issued + 1, end, "held", self.letter()))
                waits = self.level or (self.kind == "load" and ready > self.again + 2)         # without a miss of its own: the line is on its way already
                if ready > self.again + 1: p.append((self.again + 1, ready, "data" if waits else "exec", {1: "L2", 2: "mem"}.get(self.level, "")))
            else: p.append((self.issued, max(ready, self.issued + 1), "exec", self.unit))
            if ready < end: p.append((max(ready, self.issued + 1), end, "done", ""))
        p = [(a, min(b, end), k, l) for a, b, k, l in p if a < end]
        return p + [(end, end + 1, "grad" if self.graduated >= 0 else "squash", "G" if self.graduated >= 0 else "x")]


class Trace:
    """What `r10k -v` printed for one loop."""
    def __init__(self, text, words):
        names, self.rows, self.events, self.state, self.summary, self.name = {}, [], {}, {}, {}, ""
        for l in text.splitlines():
            if l.startswith("# i:") or l.startswith("# c:") or l.startswith("# columns:"): names[l.split(":")[0][2:]] = l.split()[2:]
            elif l.startswith("i "): self.rows.append(Insn(names["i"], l.split()[1:]))
            elif l.startswith("e "): c, what, v = l.split()[1:]; self.events.setdefault(int(c), []).append((what, int(v)))
            elif l.startswith("c "): v = list(map(int, l.split()[1:])); self.state[v[0]] = dict(zip(names["c"][1:], v[1:]))
            elif "|" in l and not l.startswith("#"): n, v = l.rsplit("|", 1); self.name = n.strip(); self.summary = dict(zip(names["columns"], map(float, v.split())))
        self.rows.sort(key=lambda x: x.id)
        self.by_id = {x.id: x for x in self.rows}
        for i, x in enumerate(self.rows): x.row = i; x.text = words.get(x.pc, f"{x.word:08x}  ({x.kind})")
        self.first = min([x.fetched if x.fetched >= 0 else x.decoded for x in self.rows], default=0)
        self.last = max([x.end for x in self.rows], default=0) + 2
        last = None                                     # the simulator leaves out cycles in which nothing happens
        for c in range(min(self.state, default=0), max(self.state, default=-1) + 1): last = self.state.setdefault(c, last)

    def producers(self, x): return [self.by_id[i] for i in (x.from0, x.from1, x.from2) if i in self.by_id]
    def consumers(self, x): return [y for y in self.rows if x.id in (y.from0, y.from1, y.from2) and y is not x]


def disassembly(program):
    """{address: text} from objdump of the cross toolchain; without it the rows show the instruction word."""
    objdump = model.tool() + "/bin/mips-sgi-irix6n32-objdump"
    if not os.path.exists(objdump): return {}
    out = subprocess.run([objdump, "-d", "-z", "-m", "mips:10000", "-M", "gpr-names=numeric,fpr-names=numeric", program], capture_output=True, text=True).stdout
    return {int(m[1], 16): " ".join(re.sub(r" <.*?>", "", m[2]).split()) for m in re.finditer(r"^\s*([0-9a-f]+):\s+[0-9a-f]{8}\s+(.+)$", out, re.M)}


def calculate(program, loop, count, first, options, words):
    with tempfile.NamedTemporaryFile("w", suffix=".list", delete=False) as f: f.write(loop + "\n")
    try:
        r = subprocess.run([model.simulator(), *model.own_options(), *options, "-v", f"{count}@{first}", "-l", f.name, program], capture_output=True, text=True)
    finally: os.remove(f.name)
    if r.returncode: raise RuntimeError(r.stderr.strip() or f"r10k ended with {r.returncode}")
    return Trace(r.stdout, words)


STAGES = {"fetch": "F", "decode": "D", "queue": "Q", "exec": "X", "held": "R", "data": "Xm", "done": "C", "grad": "G", "squash": "Z"}

def konata(t, out):
    """The trace in the format of Konata (https://github.com/shioyadan/Konata, docs/kanata-log-format.md).
    The stages: F fetched, D decoded, Q waits in its queue, X at work (X1 and X2 the ALUs, XA the address unit,
    XF, XM and XD floating point), R held back or tried again, Xm waits for a line, C finished, G graduates."""
    lines, serial, first = {}, 0, t.first               # {cycle: lines}
    def put(cycle, *what): lines.setdefault(cycle, []).append("\t".join(map(str, what)))
    order = {x.id: i for i, x in enumerate(t.rows)}
    for x in t.rows:
        i, p = order[x.id], x.phases()
        put(p[0][0], "I", i, x.id, 0); put(p[0][0], "L", i, 0, f"{x.pc:08x}: {x.text}")
        for begin, end, phase, letter in p:
            stage = "X" + x.unit if phase == "exec" and x.unit != "-" else STAGES[phase]
            put(begin, "S", i, 0, stage)
            why = HELD.get(letter) if phase == "held" else PHASES[phase] + (f" ({letter})" if phase == "data" and letter else "")
            if why: put(begin, "L", i, 2, why)
        if x.unit == "A": put(p[0][0], "L", i, 1, f"address {x.addr:08x}")
        if x.issued >= 0:
            for y in t.producers(x):
                if y is not x: put(x.issued, "W", i, order[y.id], 0)
        put(p[-1][1], "R", i, serial if x.graduated >= 0 else 0, 0 if x.graduated >= 0 else 1); serial += x.graduated >= 0
    out.write("Kanata\t0004\n" + f"C=\t{first}\n"); now = first
    for c in sorted(lines):
        if c > now: out.write(f"C\t{c - now}\n"); now = c
        out.writelines(l + "\n" for l in sorted(lines[c], key=lambda l: l[0] != "I"))
