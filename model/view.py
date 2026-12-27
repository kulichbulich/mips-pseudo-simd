#!/usr/bin/env python3
"""view.py -- shows how the instructions of a loop go through the R10000, cycle by cycle.

    python3 view.py                       the loops of programs/kern-gcc3
    python3 view.py FILE.loops [NAME]     your own loops (needs the cross toolchain, as `model.py try`)
    python3 view.py FILE.c [NAME]         your own C functions, with the first of the file's sets of options
    python3 view.py PROGRAM [NAME]        the loops of another kern-* program

A row is an instruction, a column is a cycle.  The colour of a bar says what the
instruction does in that cycle; the letters say where.  Below the rows: which unit
began an instruction in which cycle, why decoding stopped, and how full the active
list and the queues were.

    click              selects an instruction and a cycle: arrows show where its operands
                       come from, the text below tells every time of it
    arrow keys         left, right: the cycle; up, down: the instruction
    + and -            wider and narrower columns
    "options"          are given to the simulator: -s load=3, -a 5, -c 1 ... (see r10k.c)

It needs Python 3 with tkinter (the package python3-tk)."""
import os, queue, re, subprocess, sys, threading
import tkinter as tk
from tkinter import filedialog, font as tkfont, ttk
import model
from pipeline import HELD, PHASES, UNITS, calculate, disassembly

# Three hues that every kind of colour vision keeps apart (blue, orange, aqua), for the
# three things an instruction can do: wait for its turn, work, wait for graduation.  What
# else there is to tell is told by a letter, a pattern or the thickness of the bar.
SURFACE, INK, INK2, GRID, AXIS, WASH = "#ffffff", "#191919", "#666666", "#e7e7e7", "#c2c2c2", "#f0f0f0"
WAIT, WORK, DONE, CRITICAL = "#257de0", "#f47230", "#00b894", "#dc3c3d"
RH = 18                                                 # height of a row
FULL = ["active list", "integer queue", "address queue", "FP queue", "spare registers", "branch stack"]


class View:
    def __init__(self, root, program, loop=""):
        self.root, self.trace, self.cw, self.selected, self.cycle, self.jobs, self.busy, self.words, self.program = root, None, 14, None, None, queue.Queue(), False, {}, None
        root.title("R10000 pipeline"); root.geometry("1500x900"); root.configure(bg=SURFACE)
        self.fixed = tkfont.nametofont("TkFixedFont").copy(); self.fixed.configure(size=9)
        self.small = tkfont.nametofont("TkDefaultFont").copy(); self.small.configure(size=8)
        self.bold = self.small.copy(); self.bold.configure(weight="bold")

        bar = ttk.Frame(root, padding=4); bar.pack(fill="x")
        ttk.Button(bar, text="Open .loops or .c ...", command=self.open).pack(side="left")
        ttk.Label(bar, text="  program").pack(side="left")
        self.programs = ttk.Combobox(bar, width=14, state="readonly"); self.programs.pack(side="left"); self.programs.bind("<<ComboboxSelected>>", lambda e: self.load(self.paths[self.programs.get()]))
        self.count, self.start, self.options = tk.StringVar(value="200"), tk.StringVar(value="0"), tk.StringVar()
        ttk.Label(bar, text="  instructions").pack(side="left"); ttk.Spinbox(bar, from_=20, to=5000, increment=100, width=6, textvariable=self.count, command=self.run).pack(side="left")
        ttk.Label(bar, text="  from the").pack(side="left"); ttk.Spinbox(bar, from_=0, to=10000000, increment=100, width=8, textvariable=self.start, command=self.run).pack(side="left")
        ttk.Label(bar, text="  options").pack(side="left"); e = ttk.Entry(bar, width=28, textvariable=self.options); e.pack(side="left")
        ttk.Button(bar, text="Calculate", command=self.run).pack(side="left", padx=4)
        ttk.Button(bar, text="+", width=2, command=lambda: self.zoom(2)).pack(side="right"); ttk.Button(bar, text="-", width=2, command=lambda: self.zoom(-2)).pack(side="right")
        ttk.Label(bar, text="columns ").pack(side="right")
        for w in bar.winfo_children():
            if isinstance(w, (ttk.Entry, ttk.Spinbox)): w.bind("<Return>", lambda e: self.run())

        self.legend = tk.Canvas(root, height=22, bg=SURFACE, highlightthickness=0); self.legend.pack(fill="x", padx=4)
        self.legend.bind("<Configure>", self.draw_legend)
        self.status = ttk.Label(root, anchor="w", padding=(6, 2)); self.status.pack(fill="x", side="bottom")
        self.details = tk.Text(root, height=7, font=self.fixed, bg=SURFACE, fg=INK, relief="flat", wrap="none", padx=6); self.details.pack(fill="x", side="bottom")
        self.details.configure(state="disabled")

        panes = ttk.Panedwindow(root, orient="horizontal"); panes.pack(fill="both", expand=True)
        left = ttk.Frame(panes); panes.add(left, weight=0)
        self.filter = tk.StringVar(); f = ttk.Entry(left, textvariable=self.filter); f.pack(fill="x"); f.bind("<KeyRelease>", lambda e: self.fill())
        self.list = tk.Listbox(left, width=34, exportselection=False, activestyle="none", font=self.small, relief="flat"); self.list.pack(side="left", fill="both", expand=True)
        s = ttk.Scrollbar(left, command=self.list.yview); s.pack(side="left", fill="y"); self.list.configure(yscrollcommand=s.set)
        self.list.bind("<<ListboxSelect>>", lambda e: self.run())

        d = ttk.Frame(panes); panes.add(d, weight=1)
        self.left_width = self.fixed.measure("0" * 46)
        self.corner = tk.Canvas(d, width=self.left_width, height=20, bg=SURFACE, highlightthickness=0)
        self.head = tk.Canvas(d, height=20, bg=SURFACE, highlightthickness=0)
        self.text = tk.Canvas(d, width=self.left_width, bg=SURFACE, highlightthickness=0)
        self.pipe = tk.Canvas(d, bg=SURFACE, highlightthickness=0)
        self.names = tk.Canvas(d, width=self.left_width, height=10, bg=SURFACE, highlightthickness=0)
        self.units = tk.Canvas(d, height=10, bg=SURFACE, highlightthickness=0)
        self.vbar = ttk.Scrollbar(d, orient="vertical", command=self.yview); self.hbar = ttk.Scrollbar(d, orient="horizontal", command=self.xview)
        self.corner.grid(row=0, column=0); self.head.grid(row=0, column=1, sticky="ew")
        self.text.grid(row=1, column=0, sticky="ns"); self.pipe.grid(row=1, column=1, sticky="nsew"); self.vbar.grid(row=1, column=2, sticky="ns")
        self.names.grid(row=2, column=0); self.units.grid(row=2, column=1, sticky="ew"); self.hbar.grid(row=3, column=1, sticky="ew")
        d.rowconfigure(1, weight=1); d.columnconfigure(1, weight=1)
        self.pipe.configure(xscrollcommand=self.hbar.set, yscrollcommand=self.vbar.set)
        for c in (self.pipe, self.text):
            c.bind("<Button-4>", lambda e: self.yview("scroll", -3, "units")); c.bind("<Button-5>", lambda e: self.yview("scroll", 3, "units"))
            c.bind("<MouseWheel>", lambda e: self.yview("scroll", -1 if e.delta > 0 else 1, "units"))
            c.bind("<Shift-Button-4>", lambda e: self.xview("scroll", -3, "units")); c.bind("<Shift-Button-5>", lambda e: self.xview("scroll", 3, "units"))
            c.bind("<Button-1>", self.click)
        self.units.bind("<Button-1>", self.click); self.head.bind("<Button-1>", self.click)
        self.pipe.bind("<Motion>", self.hover); self.pipe.bind("<Leave>", lambda e: self.pipe.delete("tip"))
        for key, f in (("<Left>", lambda: self.move(-1, 0)), ("<Right>", lambda: self.move(1, 0)), ("<Up>", lambda: self.move(0, -1)), ("<Down>", lambda: self.move(0, 1)),
                       ("<plus>", lambda: self.zoom(2)), ("<KP_Add>", lambda: self.zoom(2)), ("<minus>", lambda: self.zoom(-2)), ("<KP_Subtract>", lambda: self.zoom(-2))):
            root.bind(key, lambda e, f=f: None if isinstance(e.widget, (ttk.Entry, ttk.Spinbox)) else f())
        self.draw_legend(); self.find_programs(program); self.load(program, loop); self.poll()

    # ---- programs and loops ------------------------------------------------

    def find_programs(self, program):
        import glob
        paths = sorted(glob.glob(model.PROGRAMS + "/kern-*")) + [p for p in [os.path.join(model.WORK, "kern-try")] if os.path.exists(p)]
        if program and os.path.abspath(program) not in map(os.path.abspath, paths): paths.append(program)
        self.paths = {os.path.basename(p): p for p in paths}; self.programs.configure(values=list(self.paths))

    def open(self):
        path = filedialog.askopenfilename(title="Loops", initialdir=model.HERE, filetypes=[("loops and C functions", "*.loops *.c"), ("all files", "*")])
        if not path: return
        try: exe = model.program_of(path)
        except (SystemExit, subprocess.CalledProcessError) as e: self.say(f"{path}: {e}"); return
        self.find_programs(exe); self.load(exe)

    def load(self, program, loop=""):
        if not program or not os.path.exists(program): self.say("no program: give a .loops file, or build the programs with build.sh"); return
        self.program = program; self.programs.set(os.path.basename(program))
        r = subprocess.run([model.simulator(), "-N", program], capture_output=True, text=True)
        if r.returncode: self.say(r.stderr.strip()); return
        self.loops = r.stdout.splitlines(); self.words = disassembly(program)
        self.filter.set(loop if loop and not any(n == loop for n in self.loops) else ""); self.fill(loop)

    def fill(self, choose=""):
        part = self.filter.get().lower(); shown = [n for n in self.loops if part in n.lower()]
        self.list.delete(0, "end"); self.list.insert("end", *shown)
        if shown and (choose or not self.trace or part == ""):
            i = shown.index(choose) if choose in shown else 0
            if choose or not self.trace: self.list.selection_set(i); self.list.see(i); self.run()

    # ---- the calculation, beside the window --------------------------------

    def run(self):
        if not self.list.curselection() or self.busy: return
        loop = self.list.get(self.list.curselection()[0])
        try: count, first = max(1, min(5000, int(self.count.get()))), max(0, int(self.start.get()))
        except ValueError: self.say("instructions: a number"); return
        self.busy = True; self.say(f"{loop}: calculating ...")
        args = (self.program, loop, count, first, self.options.get().split(), self.words)
        def work():
            try: self.jobs.put(calculate(*args))
            except Exception as e: self.jobs.put(e)     # shown in the status line
        threading.Thread(target=work, daemon=True).start()

    def poll(self):
        try: r = self.jobs.get_nowait()
        except queue.Empty: r = None
        if r is not None:
            self.busy = False
            if isinstance(r, Exception): self.say(str(r))
            elif not r.rows: self.say(f"{r.name}: no instruction with these numbers")
            else: self.trace, self.selected, self.cycle = r, None, None; self.draw(); self.summary()
        self.root.after(50, self.poll)

    def say(self, text): self.status.configure(text=text)

    def summary(self):
        s, t = self.trace.summary, self.trace
        u = s.get("units") or 1; wrong = sum(x.squashed >= 0 for x in t.rows)
        self.say(f"{t.name}:  {s['cycles'] / u:.2f} cycles a round,  {s['graduated'] / u:.2f} instructions a round,  {s['graduated'] / s['cycles']:.2f} a cycle;  "
                 f"in the whole loop {s['mispredicted']:.0f} branches predicted wrongly, {s['l1d_misses']:.0f} L1 misses, {s['l2d_misses']:.0f} L2 misses;  "
                 f"shown: instructions {t.rows[0].id} to {t.rows[-1].id}" + (f", {wrong} of them thrown away" if wrong else ""))

    # ---- drawing -----------------------------------------------------------

    def X(self, cycle): return (cycle - self.trace.first) * self.cw
    def xview(self, *a):
        for c in (self.head, self.pipe, self.units): c.xview(*a)
    def yview(self, *a):
        for c in (self.text, self.pipe): c.yview(*a)

    def zoom(self, by):
        self.cw = max(4, min(30, self.cw + by))
        if self.trace: x, y = self.pipe.xview()[0], self.pipe.yview()[0]; self.draw(); self.xview("moveto", x); self.yview("moveto", y)

    def box(self, canvas, c0, c1, y0, y1, colour, letter="", pattern=False, ink="#ffffff", tags=()):
        x0, x1 = self.X(c0) + 1, self.X(c1) - 1
        canvas.create_rectangle(x0, y0, x1, y1, fill=colour, outline="", stipple="gray50" if pattern else "", tags=tags)
        if letter and self.cw >= 10 and x1 - x0 >= self.bold.measure(letter):
            canvas.create_text(x0 + min(x1 - x0, max(self.cw - 2, self.bold.measure(letter) + 2)) / 2, (y0 + y1) / 2, text=letter, fill=INK if pattern else ink, font=self.bold, tags=tags)

    def draw(self):
        t = self.trace; cw = self.cw; width = (t.last - t.first) * cw; height = len(t.rows) * RH
        for c in (self.head, self.text, self.pipe, self.names, self.units, self.corner): c.delete("all")
        self.left_width = self.fixed.measure("0" * max(40, min(70, 20 + max(len(x.text) + (15 if x.squashed >= 0 else 19 if x.wrong else 0) for x in t.rows))))
        for c in (self.corner, self.text, self.names): c.configure(width=self.left_width)
        self.corner.create_text(self.left_width - 6, 10, text="cycle", anchor="e", fill=INK2, font=self.small)
        self.corner.create_text(4, 10, text="number  address   instruction", anchor="w", fill=INK2, font=self.small)
        step = 5 if cw >= 12 else 10 if cw >= 6 else 20
        for c in range(t.first - t.first % step, t.last, step):
            if c < t.first: continue
            self.head.create_text(self.X(c) + cw / 2, 10, text=str(c), fill=INK2, font=self.small)
            self.pipe.create_line(self.X(c) + cw / 2, 0, self.X(c) + cw / 2, height, fill=GRID)
        before, rounds = None, 0
        for x in t.rows:
            y = x.row * RH; mid = y + RH // 2; gone = x.squashed >= 0
            if not x.spec:
                if before is not None and x.pc <= before:               # a jump back: the next round
                    rounds += 1
                    for c, w in ((self.text, self.left_width), (self.pipe, width)): c.create_line(0, y, w, y, fill=AXIS)
                before = x.pc
            note = "   thrown away" if gone else "   predicted wrongly" if x.wrong else ""
            self.text.create_text(4, mid, text=f"{x.id:6}  {x.pc:08x}  {x.text}{note}", anchor="w", font=self.fixed, fill=INK2 if gone else INK)
            h = 2 if gone else 5                                        # a thin bar: the instruction never happened
            for a, b, phase, letter in x.phases():
                if phase == "fetch": self.pipe.create_line(self.X(a) + 2, mid, self.X(b), mid, fill=AXIS, width=2)
                elif phase == "decode": self.box(self.pipe, a, b, y + 2, y + RH - 2, INK2, letter)
                elif phase == "grad": self.box(self.pipe, a, b, y + 2, y + RH - 2, INK, letter)
                elif phase == "squash": self.box(self.pipe, a, b, y + 2, y + RH - 2, CRITICAL, letter)
                else: self.box(self.pipe, a, b, mid - h, mid + h + 1, {"queue": WAIT, "held": WAIT, "exec": WORK, "data": WORK, "done": DONE}[phase], "" if gone else letter, phase in ("held", "data"))
        self.draw_units(width)
        for c, w, h in ((self.pipe, width, height), (self.text, self.left_width, height), (self.head, width, 20)): c.configure(scrollregion=(0, 0, w, h))
        self.xview("moveto", 0); self.yview("moveto", 0); self.mark()

    def draw_units(self, width):
        """Below the instructions: the units, why decoding stopped, how full the list and the queues are."""
        t, y, limits = self.trace, 2, dict(active=32, intq=16, addrq=16, fpq=16)
        for m in re.finditer(r"(active|queue)=(\d+)", self.options.get()):
            for k in limits: limits[k] = int(m[2]) if (m[1] == "active") == (k == "active") else limits[k]
        def name(text, y, h=RH): self.names.create_text(self.left_width - 6, y + h / 2, text=text, anchor="e", fill=INK2, font=self.small)
        for unit in "12AFMD":
            cells = {}
            for x in t.rows:
                if x.unit != unit or x.issued < 0: continue
                busy = range(x.issued, x.ready if x.ready > x.issued and (x.kind == "mult" or unit == "D") else x.issued + 1)       # only a multiplication and a division keep their unit
                for c in list(busy) + ([x.again] if unit == "A" else []): cells[c] = x
            if not cells: continue
            name(UNITS[unit].split(" and")[0], y)
            for c, x in cells.items(): self.box(self.units, c, c + 1, y + 2, y + RH - 2, WORK, str(x.id % 100) if self.cw >= 16 else "", tags=("cell",))
            y += RH
        stops = {c: e for c, e in t.events.items() if any(w in ("full", "code") for w, _ in e)}
        if stops:
            name("decoding stopped: no room in", y)
            for c, e in stops.items():
                what, v = next(x for x in e if x[0] in ("full", "code"))
                self.box(self.units, c, c + 1, y + 2, y + RH - 2, CRITICAL, "C" if what == "code" else "LIAFRB"[v])
            y += RH
        for key, text in (("active", "active list"), ("intq", "integer queue"), ("addrq", "address queue"), ("fpq", "FP queue")):
            if not any(s and s[key] for s in t.state.values()): continue
            h = 26; name(f"{text}, of {limits[key]}", y, h)
            self.units.create_line(0, y + h - 2, width, y + h - 2, fill=AXIS)
            for c, s in t.state.items():
                if s and s[key]:
                    full = s[key] >= limits[key]
                    self.units.create_rectangle(self.X(c) + 1, y + h - 2 - (h - 6) * min(1, s[key] / limits[key]), self.X(c + 1) - 1, y + h - 2, fill=CRITICAL if full else WAIT, outline="")
            y += h
        for c in (self.names, self.units): c.configure(height=y + 2)
        self.units.configure(scrollregion=(0, 0, width, y + 2))

    def draw_legend(self, event=None):
        c, x, y, wide = self.legend, 6, 11, max(400, self.legend.winfo_width())
        c.delete("all")
        def item(text, colour, letter="", pattern=False, mark=False):
            nonlocal x, y
            need = (22 if mark else 32) + self.small.measure(text) + 16
            if x + need > wide and x > 6: x, y = 6, y + 22
            h = 9 if mark else 6
            c.create_rectangle(x, y - h, x + (16 if mark else 26), y + h, fill=colour, outline="", stipple="gray50" if pattern else "")
            if letter: c.create_text(x + (8 if mark else 13), y, text=letter, fill=INK if pattern else "#ffffff", font=self.bold)
            c.create_text(x + (22 if mark else 32), y, text=text, anchor="w", fill=INK2, font=self.small); x += need
        item("decoded", INK2, "D", mark=True); item("waits in its queue", WAIT); item("at work (1, 2: ALU;  A: address unit and cache;  F, M, D: floating point)", WORK, "A")
        item("waits for a line from L2 or memory", WORK, "L2", pattern=True); item("access held back or tried again (s, w, m, b, o, T: see README)", WAIT, "s", pattern=True)
        item("finished, waits to graduate", DONE); item("graduates", INK, "G", mark=True); item("thrown away with its wrongly predicted path (thin bar)", CRITICAL, "x", mark=True)
        if int(c.cget("height")) != y + 11: c.configure(height=y + 11)

    # ---- what is selected --------------------------------------------------

    def click(self, e):
        if not self.trace: return
        t = self.trace; self.root.focus_set()
        self.cycle = max(t.first, min(t.last - 1, t.first + int(e.widget.canvasx(e.x) // self.cw))) if e.widget is not self.text else self.cycle
        if e.widget in (self.pipe, self.text):
            r = int(e.widget.canvasy(e.y) // RH)
            if 0 <= r < len(t.rows): self.selected = t.rows[r]
        self.mark()

    def move(self, cycles, rows):
        t = self.trace
        if not t: return
        if cycles: self.cycle = max(t.first, min(t.last - 1, (self.cycle if self.cycle is not None else t.first) + cycles))
        if rows:
            self.selected = t.rows[max(0, min(len(t.rows) - 1, (self.selected.row if self.selected else -1) + rows))]
            top, bottom = self.pipe.canvasy(0), self.pipe.canvasy(self.pipe.winfo_height())
            if not top <= self.selected.row * RH < bottom - RH: self.yview("moveto", max(0, self.selected.row * RH - (bottom - top) / 2) / max(1, len(t.rows) * RH))
        self.mark()

    def mark(self):
        """The selected row and cycle, the arrows from the instructions it waits for, and the text below."""
        t, x = self.trace, self.selected
        for c in (self.pipe, self.text, self.units, self.head): c.delete("mark")
        if x:
            y = x.row * RH
            for c, w in ((self.pipe, (t.last - t.first) * self.cw), (self.text, self.left_width)): c.tag_lower(c.create_rectangle(0, y, w, y + RH, fill=WASH, outline="", tags="mark"))
            to = (self.X(x.issued if x.issued >= 0 else x.decoded) + self.cw / 2, y + RH / 2)
            for p in t.producers(x):                                    # an operand: from the cycle its value is there
                at = p.ready if p.ready >= 0 else p.end
                self.pipe.create_line(self.X(at), p.row * RH + RH / 2, *to, fill=INK, width=1.5, arrow="last", tags="mark")
            if x.behind in t.by_id:
                p = t.by_id[x.behind]; self.pipe.create_line(self.X(p.end) + self.cw / 2, p.row * RH + RH / 2, self.X(x.again) + self.cw / 2, to[1], fill=INK, width=1.5, dash=(4, 3), arrow="last", tags="mark")
            for n in t.consumers(x):
                if n.issued >= 0: self.pipe.create_line(self.X(x.ready if x.ready >= 0 else x.end), to[1], self.X(n.issued) + self.cw / 2, n.row * RH + RH / 2, fill=INK2, width=1, arrow="last", tags="mark")
        if self.cycle is not None:
            cx = self.X(self.cycle) + self.cw / 2
            self.pipe.create_line(cx, 0, cx, len(t.rows) * RH, fill=INK, dash=(2, 2), tags="mark")
            self.units.create_line(cx, 0, cx, int(self.units.cget("height")), fill=INK, dash=(2, 2), tags="mark")
            i = self.head.create_text(cx, 10, text=str(self.cycle), fill=SURFACE, font=self.bold, tags="mark")
            self.head.tag_lower(self.head.create_rectangle(*self.head.bbox(i), fill=INK, outline=INK, width=3, tags="mark"), i)
        self.details.configure(state="normal"); self.details.delete("1.0", "end"); self.details.insert("end", self.describe()); self.details.configure(state="disabled")

    def phase_at(self, x, cycle):
        for a, b, phase, letter in x.phases():
            if a <= cycle < b:
                more = ""
                if phase == "exec": more = ": " + UNITS.get(letter, "address unit and cache")
                if phase == "held": more = ": " + HELD.get(letter, "")
                if phase == "data": more = (", which an earlier access asked for", " from the L2", " from memory")[x.level]
                if phase == "queue":
                    late = [f"number {p.id}" for p in self.trace.producers(x) if p.ready < 0 or p.ready > cycle]
                    more = ": for the result of " + ", ".join(late) if late else ": its operands are there, the unit is not free" if x.issued >= 0 else ""
                return PHASES[phase] + more
        return ""

    def describe(self):
        t, x, out = self.trace, self.selected, []
        if not t: return ""
        if x:
            n = lambda c: "-" if c < 0 else str(c)
            out.append(f"number {x.id}   {x.pc:08x}   {x.text}" + ("     on a wrongly predicted path, thrown away in cycle " + n(x.squashed) if x.squashed >= 0 else ""))
            out.append(f"  fetched {n(x.fetched)}, decoded {n(x.decoded)}, " + (f"address calculated {n(x.issued)}" + (f" and again {n(x.again)} ({x.tries} times)" if x.again > x.issued else "") if x.unit == "A"
                       else f"sent to its unit {n(x.issued)} ({UNITS.get(x.unit, 'none needed')})") + f", result {n(x.ready)}, may graduate {n(x.done)}, graduated {n(x.graduated)}")
            if x.unit == "A": out.append(f"  address {x.addr:08x}: " + ("hit in L1", "L1 miss, the line comes from L2", "L1 and L2 miss, the line comes from memory")[x.level] + (", TLB miss" if x.tlb else "")
                                         + ("".join("; " + HELD[k] for k, bit in (("s", 1), ("w", 2), ("m", 4), ("b", 8), ("o", 16)) if x.why & bit)) + (f" (number {x.behind})" if x.behind >= 0 else ""))
            if x.jump: out.append("  " + ("taken" if x.jump == 2 else "not taken") + (", predicted " + ("taken" if x.guess else "not taken") + (": wrongly" if x.wrong else "") if x.kind == "branch" else ""))
            p = t.producers(x)
            if p: out.append("  operands from: " + ";  ".join(f"number {q.id} ({q.text}), there in cycle {n(q.ready)}" for q in p))
            if self.cycle is not None and x.decoded <= self.cycle <= x.end: out.append(f"  in cycle {self.cycle}: {self.phase_at(x, self.cycle)}")
        else: out.append("Click on an instruction: this text tells its times, arrows show where its operands come from.")
        if self.cycle is not None:
            s = t.state.get(self.cycle); e = t.events.get(self.cycle, [])
            line = f"cycle {self.cycle}: " + (f"active list {s['active']}, integer queue {s['intq']}, address queue {s['addrq']}, FP queue {s['fpq']}, registers in use {s['registers']}, open branches {s['branches']}" if s else "")
            for what, v in e:
                line += {"full": f";  decoding stopped: no room in the {FULL[v]}" if what == "full" else "", "squash": f";  {v} instructions of a wrong path thrown away",
                         "code": f";  instruction cache miss, nothing new until cycle {v}"}.get(what, "")
            out.append(line)
        return "\n".join(out)

    def hover(self, e):
        t = self.trace; self.pipe.delete("tip")
        if not t: return
        r, c = int(self.pipe.canvasy(e.y) // RH), t.first + int(self.pipe.canvasx(e.x) // self.cw)
        if not 0 <= r < len(t.rows): return
        x = t.rows[r]; what = self.phase_at(x, c)
        if not what: return
        px, py = self.pipe.canvasx(e.x) + 14, self.pipe.canvasy(e.y) + 16
        i = self.pipe.create_text(px, py, text=f"{x.text}\ncycle {c}: {what}", anchor="nw", fill=INK, font=self.small, tags="tip")
        b = self.pipe.bbox(i); right = self.pipe.canvasx(self.pipe.winfo_width())
        if b[2] > right - 4: self.pipe.move(i, right - 4 - b[2], 0); b = self.pipe.bbox(i)
        self.pipe.tag_lower(self.pipe.create_rectangle(b[0] - 4, b[1] - 3, b[2] + 4, b[3] + 3, fill=SURFACE, outline=AXIS, tags="tip"), i)


def main(args):
    program, loop = os.path.join(model.PROGRAMS, "kern-gcc3"), ""
    if args and args[0].endswith((".loops", ".c")): program = model.program_of(args[0]); args = args[1:]
    elif args and os.path.isfile(args[0]): program = args[0]; args = args[1:]
    if args: loop = " ".join(args)
    root = tk.Tk(); View(root, program, loop); root.mainloop()

if __name__ == "__main__":
    if sys.argv[1:2] in (["-h"], ["--help"]): sys.exit(__doc__)
    main(sys.argv[1:])
