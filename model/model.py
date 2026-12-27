#!/usr/bin/env python3
"""model.py -- how long do these instructions take on an SGI, without an SGI?

    model.py try FILE.loops [MACHINE] [-t N] [-m OUTPUT]
    model.py try FILE.c [MACHINE] [-o "OPTIONS"]... [-m OUTPUT]
                                          calculates your own loops, or C functions compiled with
                                          several sets of options (needs the cross toolchain);
                                          -t N: the first N instructions one by one;
                                          -m OUTPUT: what kern-try printed on the SGI, beside it
    model.py run [-k N] [-i SAMPLE/PERIOD] [-r ROOT] PROGRAM ARGUMENTS...
                                          runs a whole IRIX program (N32, one thread) with the libraries
                                          under ROOT, by default the cross toolchain's: how many cycles
                                          it takes, and which N functions they belong to (see irix.c)
    model.py add result-*.txt             puts measurements of an SGI (run.sh) into the database
    model.py list                         the machines in the database
    model.py compare [MACHINE] [PART] [--ranges]
                                          calculated against measured; PART: part of a loop's name;
                                          --ranges: is a difference inside the limits of what the model cannot know?
    model.py guard [MACHINE] [--store]    did a change of r10k.c or r5k.c make the model worse than it was
                                          at the last --store?  Ends with an error if it did
    model.py fit MACHINE                  adapts the parameters of caches and memory to that machine
    model.py search MACHINE [NAME[=V,V...]]...
                                          tries other values for the rules of the processor itself
                                          (all of them, or those named) with the calibration loops
    model.py pack                         one archive with everything: run.sh for an SGI, the model for a PC
    model.py view [FILE.loops | FILE.c | PROGRAM] [NAME]
                                          a window that shows the instructions going through the
                                          processor, cycle by cycle (see view.py)
    model.py konata FILE.loops|FILE.c|PROGRAM NAME [-n N[@FIRST]] [-o "OPTIONS"] [-s KEY=VALUE]... > FILE
                                          the same as a file for the viewer Konata

MACHINE may be shortened as long as it fits one machine only.  JOBS=N in the environment:
at most N simulators at once (default: the processors of this machine, but not more than 12)."""
import csv, glob, os, re, shutil, subprocess, sys, tempfile, threading
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.environ.get("WORK") or os.path.join(HERE, "..", "build", "model")
PROGRAMS, DB, PARAMS = (os.path.join(HERE, x) for x in ("programs", "db", "params"))
TABLE = os.path.join(DB, "measurements.csv")
JOBS = max(1, min(int(os.environ.get("JOBS") or 12), os.cpu_count() or 1))
GATE = threading.BoundedSemaphore(JOBS)

# One row of the database is one loop of one program on one machine: the fastest of its
# runs.  `spread` tells how much slower the slowest run was, in percent, and `third` the
# third fastest: when three runs agree, the fastest is no accident.  `busy` is the part of
# the time, in percent, in which the machine did something else (see kmain.c).
COUNTS = ["units", "cycles", "graduated", "issued", "branches", "mispredicted", "l1d_misses", "l2d_misses", "tlb_misses", "clock",
          "issued_loads", "issued_stores", "loads", "stores", "fp", "l1i_misses", "l2i_misses", "l2_way_wrong_i", "l2_way_wrong",
          "l1_written_back", "l2_written_back", "to_clean"]
FIELDS = ["machine", "date", "program", "checksum", "method", "runs", "spread", "third", "busy", "loop"] + COUNTS
# kern prints the processor's 32 event counters, e0 ... e31 (`man perfex`).  These are the
# ones with a name here.  The numbers hold for the R10000 and for the R12000/R14000, with
# two differences there: events 1 to 3 count decoded instead of issued instructions, and
# event 6 only conditional branches.  Event 18 does not count every load: two that
# graduate in the same cycle count once (measured).
EVENTS = dict(cycles=0, issued=1, issued_loads=2, issued_stores=3, branches=6, l2_written_back=7, l1i_misses=9, l2i_misses=10, l2_way_wrong_i=11,
              graduated=15, loads=18, stores=19, fp=21, l1_written_back=22, tlb_misses=23, mispredicted=24, l1d_misses=25, l2d_misses=26,
              l2_way_wrong=27, to_clean=30)
SPREAD = 2.0        # percent.  A loop whose three fastest runs differ by more depends on something that is not in the program.
BUSY = 15.0         # percent.  An idle machine shows 3 to 5.

# What belongs to the machine around the processor, with the loops that show it.  The
# first value of each list is where the search starts.
FIT = [("L2", ["chase 64 KB", "chase 192", "chase 384", "read 192", "write 192", "L2, ", "L2: "],
        dict(l2_latency=[10, 8, 9, 11, 12, 13, 14, 16, 20], l2_phase=[3, 1, 2, 4], l2_repeat=[4, 2, 3, 5, 6, 8], l2_writeback=[6.7, 2, 4, 5.7, 7.7, 10],
             l2_way=[6, 0, 3, 9, 12], refill=[1, 1.4, 2])),
       ("instruction cache", ["code of"], dict(icache_miss=list(range(14, 5, -1)) + list(range(15, 31)))),
       ("memory", ["chase 4 MB", "read 4 MB", "write 4 MB", "copy 4 MB", "pref: 4 MB", "memory: "],
        dict(mem_repeat=[1.0, .9, .95, 1.05, 1.1], mem_gap=[.35, 0, .1, .2, .3, .4, .5, .6], mem_writeback=[14, 0, 7, 20, 40, 70])),
       ("TLB", ["tlb 256"], dict(tlb_user=[15] + list(range(8, 15)) + list(range(16, 41))))]

# What a program cannot know of the machine it will run on, and what the model can only
# give limits for.  Each line: the cause, and the simulator's options that vary it.
PAGES = ("where the system puts the pages", [["-c", str(i)] for i in (1, 2, 3)])
CODE = ("where the code lies in its cache line", [["-a", str(i)] for i in range(1, 16)])

# Sets of options for C functions.  The file can name its own ones, in lines like /*% -O2 */.
OPTIONS = ["-O2", "-O3", "-march=mips4 -mtune=r10000 -O3", "-march=mips4 -mtune=r5000 -fno-schedule-insns -O3 -funroll-loops -mno-shared -ffp-contract=off"]
SLICE = .02         # seconds.  IRIX lets another process of the same priority run after this time (measured with switch.c).

def fail(text): sys.exit("model.py: " + text)

BUILDING = threading.Lock()

SOURCES = {"r10k": ("r10k.c", "mips.h", "irix.c"), "r5k": ("r5k.c", "mips.h")}      # the simulators: one for each processor that has a model

def cpu_of(machine):
    """The simulator for a machine of the database: the R10000 has r10k, the R5000 r5k."""
    return "r10k" if machine.startswith("R10000-") or not machine else "r5k" if machine.startswith("R5000-") else None

def simulator(cpu="r10k"):
    """r10k or r5k, compiled when it is missing or older than its source."""
    exe, src = os.path.join(WORK, cpu), os.path.join(HERE, cpu + ".c")
    with BUILDING:                                      # several threads ask at once; and a running simulator must not be written over
        if not os.path.exists(exe) or os.path.getmtime(exe) < max(os.path.getmtime(os.path.join(HERE, x)) for x in SOURCES[cpu]):
            os.makedirs(WORK, exist_ok=True); new = f"{exe}.{os.getpid()}"
            subprocess.run([os.environ.get("CC", "cc"), "-O2", "-frounding-math", "-o", new, src, "-lm"], check=True)  # the simulated program may change the rounding mode
            os.replace(new, exe)
    return exe

def numbers(text):
    """The lines `name | values` of kern and r10k.  The line `# columns:` before them names
    the values; the counters of kern get their names from EVENTS."""
    out, names = {}, []
    for l in text.splitlines():
        if l.startswith("# columns:"): names = l.split()[2:]
        elif "|" in l and not l.startswith("#"):
            name, v = l.rsplit("|", 1); v = dict(zip(names, map(float, v.split())))
            if "e0" in v: v = {"units": v["units"], "clock": v["clock"], "busy": v.get("busy", 0), **{k: v[f"e{e}"] for k, e in EVENTS.items()}}
            out[name.strip()] = v
    return out

def simulate(program, parts=("",), options=(), names=None, cpu="r10k"):
    """{loop: counts}, calculated by several processes at once: one for each part of the
    loops' names or, without parts, one for every n-th loop.  names: only these loops."""
    exe, options, listed = simulator(cpu), list(options), None
    if names is not None:
        if not names: return {}
        os.makedirs(WORK, exist_ok=True)
        with tempfile.NamedTemporaryFile("w", dir=WORK, suffix=".list", delete=False) as f: f.write("".join(n + "\n" for n in names)); listed = f.name
        options += ["-l", listed]
    n = 4 * JOBS if names is None or len(names) > 2 * JOBS else 1      # small parts: some loops take a hundred times longer than others
    jobs = [[program, p] for p in parts] if any(parts) else [["-j", f"{i}/{n}", program] for i in range(n)]
    def one(job):
        with GATE: r = subprocess.run([exe, *options, *job], capture_output=True, text=True)
        if r.returncode and "no such loop" not in r.stderr: fail(r.stderr.strip() or f"{cpu} ended with {r.returncode}")
        return numbers(r.stdout)
    out = {}
    try:
        with ThreadPoolExecutor(len(jobs)) as pool:
            for r in pool.map(one, jobs): out.update(r)
    finally:
        if listed: os.remove(listed)
    return out

def checksum(path): return subprocess.run(["cksum", path], capture_output=True, text=True, check=True).stdout.split()[0]
def programs(): return {os.path.basename(p): checksum(p) for p in sorted(glob.glob(PROGRAMS + "/kern-*"))}
def rows():
    if not os.path.exists(TABLE): return []
    with open(TABLE, newline="", encoding="utf-8") as f: return list(csv.DictReader(f))

def read_result(path):
    """The head of a result file and its parts: one for each run of each program."""
    lines = open(path, encoding="ascii", errors="replace").read().splitlines()
    if not lines or lines[0].strip() != "# mips-timing 2": fail(f"{path} is not a result of this version of run.sh")
    head, parts = {}, []
    for l in lines[1:]:
        m = re.match(r"# (\w+): (.*)", l)
        if m and m[1] == "program": parts.append(dict(name=m[2].split()[0], checksum=m[2].split()[1], method="", run=1, lines=[], complete=False))
        elif m and m[1] == "hinv": head.setdefault("hinv", []).append(m[2].strip())
        elif m and not parts: head[m[1]] = m[2].strip()
        elif m and m[1] == "run": parts[-1]["run"] = int(m[2])
        elif m and m[1] == "method": parts[-1]["method"] = m[2].strip()
        elif m and m[1] == "columns": parts[-1]["lines"].append(l)
        elif l.startswith("# complete"): parts[-1]["complete"] = True
        elif "|" in l and parts: parts[-1]["lines"].append(l)
    return head, parts

def machine_of(head):
    size = lambda what: next((m[1] + m[2][0] for h in head.get("hinv", []) for m in [re.search(what + r".*?size:? (\d+) (Kbytes|Mbytes?)", h)] if m), "")
    l2 = size("Secondary")
    return f"{head['cpu']}-{head['mhz']}-{head['board']}" + (f"-L2.{l2}" if l2 else "")

def time_of(v): return v["cycles"] if v.get("cycles") is not None else v["clock"]       # a processor without counters has only the clock

def add(files):
    old = rows(); have = {(r["machine"], r["date"], r["checksum"]) for r in old}; known = {c: n for n, c in programs().items()}
    new = []
    for path in files:
        head, parts = read_result(path)
        if not all(k in head for k in ("cpu", "mhz", "board", "date")) or not parts: fail(f"{path} is not a result of run.sh")
        machine, runs = machine_of(head), {}
        for p in parts:
            if not p["complete"]: print(f"{path}: run {p['run']} of {p['name']} did not come to its end, left out"); continue
            runs.setdefault((p["name"], p["checksum"], p["method"]), []).append(numbers("\n".join(p["lines"])))
        for (name, check, method), r in runs.items():
            if check not in known: print(f"{path}: {name} is another version of the program (checksum {check}), left out"); continue
            if (machine, head["date"], check) in have: print(f"{path}: {name} of {machine}, {head['date']}, is in the database already"); continue
            loops = list(dict.fromkeys(l for x in r for l in x)); wide = 0
            for loop in loops:
                v = sorted((x[loop] for x in r if loop in x), key=time_of)
                spread, third = (100 * (time_of(x) / max(time_of(v[0]), 1e-9) - 1) for x in (v[-1], v[min(2, len(v) - 1)])); wide += third > SPREAD
                new.append({"machine": machine, "date": head["date"], "program": known[check], "checksum": check, "method": method, "runs": len(v), "spread": f"{spread:.2f}",
                            "third": f"{third:.2f}", "busy": f"{v[0].get('busy', 0):.1f}",
                            "loop": loop, **{k: "" if v[0].get(k) is None else f"{v[0][k]:g}" if k == "units" else f"{v[0][k]:.1f}" for k in COUNTS}})
            have.add((machine, head["date"], check))
            print(f"{machine}: {name}, {len(loops)} loops, {len(r)} runs; the three fastest runs of {wide} loops differ by more than {SPREAD:g} %")
    if new:
        os.makedirs(DB + "/results", exist_ok=True)
        for path in files:
            to = os.path.join(DB, "results", os.path.basename(path))
            if os.path.abspath(path) != os.path.abspath(to): shutil.copy(path, to)
        with open(TABLE, "w", newline="", encoding="utf-8") as f:
            w = csv.DictWriter(f, FIELDS, lineterminator="\n"); w.writeheader(); w.writerows(old + new)

def machine_named(part):
    names = sorted({r["machine"] for r in rows()})
    hit = [n for n in names if part.lower() in n.lower()] if part else names
    if len(hit) != 1: fail(("no machine " if not hit else "several machines ") + f"for {part!r}; there are: {', '.join(names) or 'none'}")
    return hit[0]

def measured(machine):
    """{program: {loop: counts}} for the programs as they are now; of several days the fastest."""
    out, now = {}, programs()
    for r in rows():
        if r["machine"] != machine or now.get(r["program"]) != r["checksum"]: continue
        v = {k: float(r[k]) if r.get(k) else None for k in COUNTS + ["spread", "third", "busy"]}
        if v["cycles"] is None: v["cycles"] = v["clock"]            # a processor without counters
        o = out.setdefault(r["program"], {}); b = o.get(r["loop"])
        if b is None or v["cycles"] < b["cycles"]: o[r["loop"]] = v
    return out

def options(machine):
    p = os.path.join(PARAMS, machine + ".txt")
    return ["-p", p] if os.path.exists(p) else []

def steady(a): return (a["spread"] if a["third"] is None else a["third"]) <= SPREAD and (a["busy"] or 0) <= BUSY
def has_model(machine): return cpu_of(machine) is not None

def group(loop):
    if loop.startswith("combo"): return "random loops, used for the calibration"
    if loop.startswith("check"): return "random loops the model had never seen"
    if loop.startswith("walk"): return "random loops with moving pointers, used for the calibration"
    if loop.startswith("proof"): return "random loops with moving pointers, never seen"
    if loop.startswith("float"): return "random loops with floating point, used for the calibration"
    if loop.startswith("fresh"): return "random loops with floating point, never seen"
    return "routines of the library" if re.search(r", (plain|lanes)$|full any", loop) else "calibration loops"

NEVER_SEEN = re.compile("check|proof|fresh")            # these loops must never decide about a rule or a parameter

def pages(a, b):
    """L2 is addressed with physical addresses.  Pages that IRIX happened to put on the same
    place of the L2 cause misses that no calculation can know."""
    more = (a["l2d_misses"] or 0) - b["l2d_misses"]
    return "  (pages collide in L2)" if more * 100 > .05 * a["cycles"] else ""

def vary(program, names, variants, base=(), cpu="r10k"):
    """{loop: [cycles of each variant]}: the same loops with other options of the simulator."""
    with ThreadPoolExecutor(len(variants)) as pool: runs = list(pool.map(lambda v: simulate(program, options=[*base, *v], names=names, cpu=cpu), variants))
    return {n: [r[n]["cycles"] for r in runs if n in r] for n in names}

def simulate_all(machine, part=""):
    """[(program, measured, calculated)], all programs at once."""
    m = sorted(measured(machine).items())
    with ThreadPoolExecutor(len(m) or 1) as pool: return [(p, a, s) for (p, a), s in zip(m, pool.map(lambda x: simulate(os.path.join(PROGRAMS, x[0]), [part], options(machine), cpu=cpu_of(machine)), m))]

def compare(machine, part="", ranges=False):
    machine = machine_named(machine)
    if not has_model(machine): fail(f"{machine}: there is no model of this processor so far; the measurements are in {os.path.relpath(TABLE)}")
    errors, unsteady, explained = {}, [], {}
    for program, m, s in simulate_all(machine, part):
        m = {loop: a for loop, a in m.items() if loop in s and part in loop}
        good = {loop: a for loop, a in m.items() if steady(a)}
        unsteady += [(max(a["third"], a["busy"] if a["busy"] > BUSY else 0), program, loop) for loop, a in m.items() if not steady(a)]
        off = [loop for loop, a in good.items() if abs(s[loop]["cycles"] / a["cycles"] - 1) > .02]
        limits = [(cause, vary(os.path.join(PROGRAMS, program), off, variants, options(machine), cpu_of(machine))) for cause, variants in (PAGES,)] if ranges else []
        for loop, a in good.items():
            b, u = s[loop], a["units"]; e = b["cycles"] / a["cycles"] - 1; note = pages(a, b)
            for cause, l in limits:
                v = l.get(loop, []) + [b["cycles"]]
                if loop in l and .99 * min(v) <= a["cycles"] <= 1.01 * max(v):
                    note = f"  (within {min(v) / u:.3f} .. {max(v) / u:.3f}: {cause.split(':')[0]})"; explained[cause] = explained.get(cause, 0) + 1; break
            errors.setdefault((group(loop), program), []).append(e)
            if part or abs(e) > .1 or group(loop).startswith("routines"):
                print(f"{program:10} {loop:36} measured {a['cycles'] / u:8.3f}  calculated {b['cycles'] / u:8.3f}  {100 * e:+6.1f} %" + note)
    print("\n| Loops | Program | Number | Median error | Mean error | 90 % are within | Largest |\n|---|---|---:|---:|---:|---:|---:|")
    for (g, p), e in sorted(errors.items()):
        a = sorted(map(abs, e)); print(f"| {g} | {p} | {len(a)} | {100 * a[len(a) // 2]:.1f} % | {100 * sum(a) / len(a):.1f} % | {100 * a[int(len(a) * .9)]:.1f} % | {100 * a[-1]:.0f} % |")
    if ranges:
        print("\nDifferences over 2 % that are inside the limits of something the model cannot know:")
        for cause, n in explained.items(): print(f"  {n:4} loops: {cause}")
    if unsteady:
        print(f"\nLeft out, because the three fastest runs differ by more than {SPREAD:g} % or the machine was busy: {len(unsteady)} loops.")
        for spread, program, loop in sorted(unsteady, reverse=True)[:None if part else 8]: print(f"  {program:10} {loop:36} {spread:6.1f} %")

def fit(machine):
    machine = machine_named(machine)
    if cpu_of(machine) != "r10k": fail(f"{machine}: `fit` knows only the machines around an R10000 so far")
    every = measured(machine)["kern-gcc3"]; m = {loop: a for loop, a in every.items() if steady(a)}
    program = os.path.join(PROGRAMS, "kern-gcc3"); found = {}
    size = re.search(r"L2\.(\d+)([KM])", machine)
    if size: found["l2_kb"] = int(size[1]) * (1024 if size[2] == "M" else 1)
    need = ["chase 4 MB by pages", "read 4 MB, one word a line", "read 4 MB", "alu chain"]
    if any(n not in m for n in need): fail("the runs of these loops differ too much on that machine: " + ", ".join(n for n in need if n not in m))
    found["l2_line"] = 64 if m["read 4 MB"]["l2d_misses"] is None or m["read 4 MB"]["l2d_misses"] / m["read 4 MB"]["units"] > .4 else 128
    chase, line = (m[n]["cycles"] / m[n]["units"] for n in need[:2])
    def real(p):
        """The memory is searched in units of what the machine shows directly: a new line
        every `line` cycles when the requests wait for each other, every `chase` cycles when
        each one starts with the data of the one before; mem_gap is a part of the latter."""
        p = dict(p)
        if "mem_repeat" in p: p["mem_repeat"] = round(p["mem_repeat"] * line, 1)
        if "mem_gap" in p: p["mem_gap"] = round(p["mem_gap"] * chase, 1); p["mem_latency"] = round(chase - p["mem_gap"], 1)
        return p
    for what, loops, grid in FIT:
        ref, note = m, ""
        def error(p):
            s = simulate(program, loops, sum((["-s", f"{k}={v}"] for k, v in {**found, **real(p)}.items()), []))
            e = [abs(s[n]["cycles"] / ref[n]["cycles"] - 1) for n in s if n in ref]; return sum(e) / len(e) if e else None
        best = {k: v[0] for k, v in grid.items()}; low = error(best); again = True
        if low is None:                                 # no steady loop in this group: the fastest run is the best there is
            ref, note = every, f"; from the fastest of runs that differ by more than {SPREAD:g} %"; low = error(best)
        if low is None: print(f"{what}: none of its loops was measured, so it stays as in r10k.c", flush=True); continue
        while again:                                    # one parameter after the other, until nothing gets better
            again = False
            for k, v in grid.items():
                others = [x for x in v if x != best[k]]
                with ThreadPoolExecutor(len(others)) as pool: errors = list(pool.map(lambda x: error({**best, k: x}), others))
                if min(errors) < low - 1e-6: low, again = min(errors), True; best[k] = others[errors.index(low)]
        found.update(real(best)); print(f"{what}: {', '.join(f'{k} {v:g}' for k, v in real(best).items())}  (mean error {100 * low:.1f} %{note})", flush=True)
    t = m.get("chase 4 MB, 64 bytes")                   # the time in the system, which the counters do not see
    if t and t["clock"] and t["tlb_misses"]:
        short = m["alu chain"]; rate = short["cycles"] / short["clock"]
        found["tlb_kernel"] = round(max(0, t["clock"] * rate - t["cycles"]) / t["tlb_misses"]); print(f"time in the system for one TLB miss: {found['tlb_kernel']} cycles")
    os.makedirs(PARAMS, exist_ok=True); path = os.path.join(PARAMS, machine + ".txt")
    with open(path, "w", encoding="utf-8") as f:
        f.write(f"# {machine}: written by `model.py fit`; everything else is as in r10k.c\n" + "".join(f"{k} {v:g}\n" for k, v in found.items()))
    print("written:", os.path.relpath(path))

CALCULATED = os.path.join(DB, "calculated.csv")

def guard(machine, store=False):
    """Every loop, as calculated now and at the last --store, against the measurement.  Without a machine: all that have a model."""
    machines = [machine_named(machine)] if machine else [n for n in sorted({r["machine"] for r in rows()}) if has_model(n) and measured(n)]
    now = {}
    for mach in machines:
        for program, m, s in simulate_all(mach):
            for loop, a in m.items():
                if steady(a) and loop in s: now[mach, program, loop] = 100 * (s[loop]["cycles"] / a["cycles"] - 1)
    then = {}
    if os.path.exists(CALCULATED):
        with open(CALCULATED, newline="", encoding="utf-8") as f: then = {(r["machine"], r["program"], r["loop"]): float(r["error"]) for r in csv.DictReader(f)}
    if store:
        keep = {k: e for k, e in then.items() if k[0] not in machines}                 # another machine's stay as they are
        with open(CALCULATED, "w", newline="", encoding="utf-8") as f:
            w = csv.writer(f, lineterminator="\n"); w.writerow(["machine", "program", "loop", "error"]); w.writerows([*k, f"{e:.2f}"] for k, e in {**keep, **now}.items())
        print("written:", os.path.relpath(CALCULATED)); return
    if not then: fail("nothing to compare with: `model.py guard --store` writes it")
    mean = lambda v: sum(v) / len(v); median = lambda v: sorted(v)[len(v) // 2]; worse = []
    for mach in machines:
        both, groups = [k for k in now if k in then and k[0] == mach], {}
        if not both: fail(f"{os.path.relpath(CALCULATED)} has no loop of {mach} and the present programs: `model.py guard {mach} --store` writes them")
        for k in both: groups.setdefault((group(k[2]), k[1]), []).append((abs(then[k]), abs(now[k])))
        print(f"{mach:62} {'number':>6}   mean error, then and now   median")
        for (g, p), e in sorted(groups.items()):
            a, b = zip(*e); bad = mean(b) > mean(a) * 1.02 + .05
            if bad: worse.append(g)
            print(f"{g:51} {p:10} {len(e):6}   {mean(a):8.2f} % {mean(b):8.2f} %   {median(a):6.2f} % {median(b):6.2f} %" + ("   WORSE" if bad else "   better" if mean(b) < mean(a) * .98 - .05 else ""))
        change = sorted(both, key=lambda k: abs(now[k]) - abs(then[k]))
        for what, some in (("most improved", change[:5]), ("most worsened", change[:-6:-1])):
            some = [k for k in some if abs(abs(now[k]) - abs(then[k])) > 1]
            if some: print(f"{what}: " + "; ".join(f"{k[2]} ({k[1]}) {then[k]:+.1f} -> {now[k]:+.1f} %" for k in some))
    if worse: sys.exit(1)

def search(machine, wanted):
    """The rules of the processor itself, one after the other, until no other value is better.
    Only short loops, and none of those that are kept to test the model.  It changes no file."""
    machine = machine_named(machine); program = os.path.join(PROGRAMS, "kern-gcc3"); base = options(machine); cpu = cpu_of(machine)
    if not cpu: fail(f"{machine}: there is no model of this processor so far")
    m = {loop: a for loop, a in measured(machine)["kern-gcc3"].items() if steady(a) and a["cycles"] < 1e5 and not NEVER_SEEN.match(loop) and not group(loop).startswith("routines")}
    source = open(os.path.join(HERE, cpu + ".c"), encoding="utf-8").read()
    names = re.findall(r'"(\w+)"', source[source.index("names[] = {"):].split("};")[0])
    start = dict(zip(names, map(float, re.findall(r"[-\d.]+", re.search(r"\} P = \{(.*?)\};", source, re.S)[1]))))
    around = {"l1_kb", "l1_line", "l2_kb", "l2_line", "tlb_pages", "tlb_pairs", "dtlb", "itlb", *(k for _, _, g in FIT for k in g), "mem_latency", "tlb_kernel"}      # not the processor: `fit` finds them
    tries = {}
    for w in wanted or [n for n in names if n not in around]:
        n, _, v = w.partition("=")
        if n not in start: fail(f"no parameter {n}; there are: {' '.join(names)}")
        tries[n] = [float(x) for x in v.split(",")] if v else None
    def error(changed):
        s = simulate(program, options=[*base, *sum((["-s", f"{k}={v:g}"] for k, v in changed.items()), [])], names=list(m), cpu=cpu)
        return 100 * sum(abs(s[n]["cycles"] / a["cycles"] - 1) for n, a in m.items()) / len(m)
    best, now, again = {}, error({}), True
    print(f"{len(m)} loops, mean error {now:.3f} % with the values of {cpu}.c", flush=True)
    while again:
        again = False
        for n, v in tries.items():
            here = best.get(n, start[n]); others = [x for x in (v or [here - 1, here + 1]) if x != here and x >= 0]
            e = {}
            for x in others:
                try: e[x] = error({**best, n: x})
                except SystemExit: pass                 # impossible, such as no queue at all
            low = min(e, key=e.get) if e else here; better = bool(e) and e[low] < now - .02
            print(f"{n:14} {here:5g}: {now:.3f} %   " + "   ".join(f"{x:g}: {y:.3f} %" for x, y in e.items()) + ("   <- better" if better else ""), flush=True)
            if better: best[n], now, again = low, e[low], True
        if not best: break
    print(f"nothing is better than {cpu}.c" if not best else "better: " + " ".join(f"-s {k}={v:g}" for k, v in best.items()) + "\nThis is only a hint: a parameter can make up for a rule that is missing.  Make loops in which one thing changes (see bank.py) before believing it.")

def tool(): return os.environ.get("TOOL") or os.path.join(HERE, "../../SGI_Toolchain/tmp/install/irix-gcc-16.2.0-n32")

def compile_c(options, sources, exe):
    gcc = tool() + "/bin/mips-sgi-irix6n32-gcc"
    if not os.path.exists(gcc): fail("no cross compiler; set TOOL to the directory of SGI_Toolchain")
    if subprocess.run([gcc, *options, "-I", HERE, "-I", HERE + "/../src", *sources, "-o", exe]).returncode: fail("the compiler gave up with " + " ".join(options))
    return exe

def build(files):
    """kern-try: the loops of these files as a program for IRIX.  The simulator reads the same file."""
    os.makedirs(WORK, exist_ok=True); s, exe = WORK + "/try.s", WORK + "/kern-try"
    with open(s, "w") as f: subprocess.run([sys.executable, "-B", HERE + "/loops.py", "micro", *files], stdout=f, check=True)
    return compile_c(["-march=mips4", "-O2", "-fno-builtin", "-DNO_LIB"], [HERE + "/kmain.c", HERE + "/no_loops.c", s], exe)

def build_c(file, sets=()):
    """[(options, program)]: the functions of a C file, compiled with every set of options.  A comment before a
    function makes it a loop of the model:    /*@ NAME | n 4096 | units 4096 | setup random */  void f(int n)"""
    text = open(file, encoding="utf-8").read(); table, os_ = [], sets or re.findall(r"/\*%\s*(.*?)\s*\*/", text) or OPTIONS
    for m in re.finditer(r"/\*@\s*(.*?)\s*\*/\s*void\s+(\w+)\s*\(\s*int\b", text, re.S):
        name, *more = [x.strip() for x in m[1].split("|")]; v = dict(x.split(None, 1) for x in more)
        n = int(v.get("n", 4096)); table.append((name, int(v.get("units", n)), v.get("setup", "random"), int(v.get("arg", 0)), m[2], n))
    if not table: fail(f"{file}: no function with a comment like  /*@ sum | n 4096 */  before it (see example.c)")
    os.makedirs(WORK, exist_ok=True); own = WORK + "/try_table.c"
    with open(own, "w", encoding="utf-8") as f:
        f.write('#include "kern.h"\n' + "".join(f"void setup_{x}(int);\n" for x in sorted({t[2] for t in table})) + "".join(f"void {t[4]}(int);\n" for t in table) + "const kernel micro_kernels[] = {\n"
                + "".join(f'  {{ "{t[0]}", {t[1]}, setup_{t[2]}, {t[3]}, {t[4]}, {t[5]}, 0, 0 }},\n' for t in table) + "  { 0, 0, 0, 0, 0, 0, 0, 0 } };\n")
    def one(i):
        # The simulator has no system library: the compiler must not make calls of memcpy or memset out of loops.
        exe = f"{WORK}/kern-try-{i + 1}"; o = os_[i].split() + ["-fno-builtin", "-fno-tree-loop-distribute-patterns", "-DNO_LIB"]
        return os_[i], compile_c(o, [file, own, HERE + "/kmain.c", HERE + "/no_loops.c", HERE + "/../src/pseudo_simd.c"], exe)
    with ThreadPoolExecutor(min(JOBS, 4)) as pool: return list(pool.map(one, range(len(os_))))

def program_of(file, sets=()):
    """FILE.loops, FILE.c (with the first set of options) or a program."""
    return build([file]) if file.endswith(".loops") else build_c(file, sets)[0][1] if file.endswith(".c") else file if os.path.exists(file) else os.path.join(PROGRAMS, file)

def own_options():
    """The parameters of the machine in the database, if there is exactly one with parameters of its own."""
    p = glob.glob(PARAMS + "/*.txt")
    return ["-p", p[0]] if len(p) == 1 else []

def take(args, *names):
    """The options with a value, taken out of the list: {name: [values]}."""
    out, i = {n: [] for n in names}, 0
    while i < len(args):
        if args[i] in names and i + 1 < len(args): out[args[i]].append(args[i + 1]); del args[i:i + 2]
        else: i += 1
    return out

def try_loops(args):
    o = take(args, "-t", "-m", "-o"); files = [a for a in args if a.endswith((".loops", ".c"))]; machine = next((a for a in args if a not in files), "")
    if not files: fail("which file?  See micro.loops for the format, or example.c")
    c = files[0].endswith(".c"); programs_ = build_c(files[0], o["-o"]) if c else [("", build(files))]
    known = sorted({r["machine"] for r in rows()}); first = [n for n in known if n.startswith("R10000-")]
    machine = "" if not known else first[0] if not machine and len(first) == 1 else machine_named(machine); p = options(machine) if machine else []; cpu = cpu_of(machine)
    if not cpu: fail(f"{machine}: there is no model of this processor so far")
    if o["-t"]:
        for what, exe in programs_: print(what + "".join("\n" + l for l in subprocess.run([simulator(cpu), *p, "-t", o["-t"][0], exe], capture_output=True, text=True).stdout.splitlines() if l[:1] != "#" and " | " not in l) + "\n")
    text = open(o["-m"][0], encoding="ascii", errors="replace").read() if o["-m"] else ""      # of C functions: the programs' outputs, each behind a line `== N`
    reals = {int(x.split("\n")[0]) - 1: numbers(x) for x in re.split(r"^== *(?=\d)", text, flags=re.M)[1:]} or {0: numbers(text)}
    turn = SLICE * 1e6 * float((machine.split("-") + ["195"])[1] if machine else 195)          # cycles
    results, notes = [], {}
    for what, exe in programs_:
        base = simulate(exe, options=[*p, "-w"], cpu=cpu); results.append((base, [(cause, vary(exe, list(base), variants, p, cpu)) for cause, variants in (CODE, PAGES)]))
    width = max(32, max(map(len, results[0][0])) + 1)
    print(f"{'function' if c else 'loop':{width}} {'cycles a round' if not c else 'cycles a unit':>14} {'from .. to':>18} {'instructions':>13} {'per cycle':>10}  L1 misses  L2 misses  a switch costs" + ("   measured" if text else ""))
    for n in results[0][0]:
        best = min(b[n]["cycles"] for b, _ in results)
        for i, (base, limits) in enumerate(results):
            v = base[n]; u = v["units"]; all_ = [v["cycles"]] + [x for _, l in limits for x in l[n]]; real = reals.get(i, {}).get(n)
            why = [cause for cause, l in limits if l[n] and max(abs(x / v["cycles"] - 1) for x in l[n]) > .01]
            for w in why: notes.setdefault(w, len(notes) + 1)
            span = f"{min(all_) / u:.2f} .. {max(all_) / u:.2f}" if why else ""; cold = max(0, v["without_l2"])
            title = n if not c else f"{n if i == 0 else '':{width - 6}} [{'abcdefghijklmnopqrstuvwxyz'[i % 26]}]{'*' if v['cycles'] <= best * 1.005 else ' '}"
            print(f"{title:{width}} {v['cycles'] / u:14.2f} {span:>18} {v['graduated'] / u:13.2f} {v['graduated'] / v['cycles']:10.2f} {v['l1d_misses'] / u:10.3f} {v['l2d_misses'] / u:10.3f}"
                  + f" {cold:8.0f} {'+%.1f %%' % (100 * cold / (turn - cold)) if cold < turn / 2 else '':>7}" + (f" {real['cycles'] / u:10.2f}" if real else "") + "".join(f"  [{notes[w]}]" for w in why))
    if c:
        print("* the fastest one")
        for i, (what, exe) in enumerate(programs_): print(f"[{'abcdefghijklmnopqrstuvwxyz'[i % 26]}] {what}")
    for w, i in notes.items(): print(f"[{i}] depends on {w}")
    print(f"a switch: cycles to get everything back into the caches after another process used them, and what that is when both run {1000 * SLICE:.0f} ms each")
    if not text:
        exe = os.path.relpath(programs_[0][1])
        if c: print(f"\nTo check it on the SGI, copy {exe[:-1]}? there, run `for i in {' '.join(str(i + 1) for i in range(len(programs_)))}; do echo \"== $i\"; ./kern-try-$i MHZ; done > out.txt` in sh,\nand give that file to `model.py try ... -m out.txt`.")
        else: print(f"\nTo check it on the SGI, copy {exe} there, run `./kern-try MHZ > out.txt` and give that file to `model.py try ... -m out.txt`.")

def run(args):
    o, i = [], 0
    while i + 1 < len(args) and args[i] in ("-k", "-i", "-r"): o += args[i:i + 2]; i += 2
    if i >= len(args): fail("run needs a program")
    root = [] if "-r" in o else ["-r", tool() + "/sysroot"]
    if root and not os.path.exists(root[1] + "/usr/lib32/libc.so.1"): fail("the IRIX libraries are not in " + root[1] + "; -r tells where they are")
    sys.exit(subprocess.run([simulator(), *own_options(), *root, *o, "-x", *args[i:]]).returncode)

def konata(args):
    o = take(args, "-n", "-o", "-s", "-a", "-c"); import pipeline
    if len(args) != 2: fail("konata needs a file and the name of one of its loops")
    program = program_of(args[0], o["-o"]); names = subprocess.run([simulator(), "-N", program], capture_output=True, text=True).stdout.splitlines()
    hit = [n for n in names if n == args[1]] or [n for n in names if args[1].lower() in n.lower()]
    if len(hit) != 1: fail(("no loop " if not hit else "several loops ") + f"with {args[1]!r} in its name" + "".join("\n    " + n for n in (hit or names)[:20]))
    count, _, first = (o["-n"] or ["400"])[0].partition("@")
    t = pipeline.calculate(program, hit[0], int(count), int(first or 0), sum(([k, x] for k in ("-s", "-a", "-c") for x in o[k]), []), pipeline.disassembly(program))
    pipeline.konata(t, sys.stdout)

def pack():
    top = os.path.join(WORK, "mips-timing"); archive = os.path.join(WORK, "mips-timing.tar.gz")
    if os.path.exists(top): shutil.rmtree(top)          # only what an earlier `pack` made
    shutil.copytree(HERE, top, ignore=shutil.ignore_patterns("__pycache__", "programs"))
    for f in glob.glob(PROGRAMS + "/kern-*"): shutil.copy(f, top)
    os.symlink(".", os.path.join(top, "programs"))
    subprocess.run(["tar", "--format=ustar", "--owner=0", "--group=0", "--numeric-owner", "-C", WORK, "-czf", archive, "mips-timing"], check=True)
    print("written:", os.path.relpath(archive), os.path.getsize(archive), "bytes")

if __name__ == "__main__":
    a = sys.argv[1:]
    if a[:1] == ["add"] and a[1:]: add(a[1:])
    elif a == ["list"]:
        now = set(programs().values())
        for n in sorted({r["machine"] for r in rows()}):
            r = [x for x in rows() if x["machine"] == n]; old = sum(x["checksum"] not in now for x in r)
            print(f"{n:28} {', '.join(sorted({x['date'] for x in r}))}  {len(r)} loops, {', '.join(sorted({x['program'] for x in r}))}; {r[0]['method']}"
                  + (f"; {old} of an older version of the programs" if old else "") + ("; own parameters" if options(n) else "") + ("" if has_model(n) else "; no model of this processor"))
    elif a[:1] == ["compare"]:
        b = [x for x in a[1:] if x != "--ranges"]; compare(b[0] if b else "", " ".join(b[1:]), "--ranges" in a)
    elif a[:1] == ["guard"]: guard(next((x for x in a[1:] if x != "--store"), ""), "--store" in a)
    elif a[:1] == ["fit"] and len(a) == 2: fit(a[1])
    elif a[:1] == ["search"] and a[1:]: search(a[1], a[2:])
    elif a[:1] == ["konata"]: konata(a[1:])
    elif a[:1] == ["run"]: run(a[1:])
    elif a[:1] == ["try"] and a[1:]: try_loops(a[1:])
    elif a == ["pack"]: pack()
    elif a[:1] == ["view"]:
        import view; view.main(a[1:])
    else: sys.exit(__doc__)
