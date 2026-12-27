/* r10k.c -- a timing model of the R10000 with its caches and memory.

     r10k [-p PARAMETERS] [-s key=value]... [-t N] [-j PART/PARTS] [-c SEED] [-a WORDS]
          [-l FILE] [-q] [-w] [-N] [-v N[@FIRST]] BINARY [part of a loop's name]

   It loads the same IRIX binary that runs on the SGI (kern-*, N32), executes
   the loops instruction by instruction on real data, and calculates in which
   cycle each instruction is decoded, issued and finished.  The line
   "# columns:" names what it prints for each loop.  -t N shows N instructions
   one by one; -j 0/4 ... -j 3/4 divide the loops among four processes;
   -l FILE takes only the loops whose names are the lines of FILE.  -v N@FIRST
   writes N instructions, from the FIRST one decoded, as lines of numbers:
   view.py draws them.  -N only lists the names of the loops.

   -w adds two numbers to each line: how many cycles more one call takes when
   it finds the L1 cache empty, and when it finds everything empty, L1, L2 and
   TLB.  That is what another process can cost each time the processor comes
   back from it.

   r10k [-p PARAMETERS] [-s key=value]... -r ROOT [-i SAMPLE/PERIOD] [-k N] [-y] -x PROGRAM ARGUMENTS...

   runs a whole program with the libraries in ROOT and tells how many cycles it
   takes and which N functions they belong to (see irix.c).  -y shows its system calls.

   -q only executes every loop once, without any timing.  It ends with an
   error at an instruction the model does not know and at a word that is not
   at a multiple of its size, where the real processor would end the program:
   build.sh asks this before a program goes to an SGI.

   Two things the program cannot know, because the system decides them when
   the program starts, can be varied to see how much depends on them:
     -c SEED    the pages lie somewhere else in the second-level cache
                (0: where their virtual addresses say, as IRIX tries to),
     -a WORDS   the code lies WORDS instructions further on, so that other
                instructions share a line of the instruction cache.

   Two halves:
     execute()    what an instruction does (mips.h).  Always right, knows no time.
     the rest     when it does it, after the R10000 User's Manual, version 2.0,
                  and K. Yeager, "The MIPS R10000 Superscalar Microprocessor",
                  IEEE Micro, April 1996.  What those do not say, or what depends
                  on the machine around the processor, is a parameter (struct
                  params) and was measured with micro.loops and rules.loops.

   Instructions behind a wrongly predicted branch are fetched, decoded and
   issued like the others, until the branch is resolved: what they did to the
   caches and to the units stays.

   Not in the model: the second pass of an instruction that was issued too
   early behind a load that missed, and what the operating system does.  */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <fenv.h>
#include <sys/mman.h>


/* ---- parameters --------------------------------------------------------- */

static struct params {
  double decode, active, queue, regs, branches;           /* a cycle; entries; entries of each queue; spare registers; branch stack */
  double mult_lo, multu_lo, dmult_lo, dmultu_lo, div_lo, ddiv_lo;     /* until LO can be used; HI takes one more */
  double load, merge_load, fp_load;     /* latency of a load that hits; of ldl, ldr; the same if the old value comes from a load just before */
  double graduate_after;                                  /* cycles from the result to graduation; a load and a multiplication take one more */
  double reuse;                                           /* cycles until the entry of a graduated instruction can be used again */
  double store_to_load, set_wait;                         /* from the graduation of a store until a load of the same bytes can start; the same
                                                             for an access that waited for its set of the cache (two addresses 16 KB apart) */
  double retry;                                           /* a load that did not get at the cache, or an ldl whose old value was not there, tries
                                                             again so many cycles later */
  double load_waits;                                      /* 1: a load waits until the addresses of all stores before it are known */
  double mispredict;                                      /* from the issue of a wrongly predicted branch to the decoding of the right path */
  double squash;                                          /* cycles after that issue in which the wrong path still goes on */
  double bht, bht_delay;                                  /* the table of predictions: see write_bht(); cycles until a new value can be read */
  double fp_branch;                                       /* from the result of a comparison until a branch on it is resolved */
  double mult_stop;                                       /* cycles until ALU2 is free when a multiplication of a wrong path is given up */
  double l1_kb, l1_line, l2_kb, l2_line, misses;          /* both two-way; how many misses may be under way */
  double miss_hold;                                       /* cycles after its data until the place of a miss can be used for the next one */
  double l2_latency, l2_phase, l2_repeat, l2_writeback;   /* cycles of the L2 for a line of L1; the data come every l2_phase cycles only */
  double l2_way, l2_upgrade;                              /* the other way than predicted; telling the L2 that a line is written */
  double refill;                                          /* cycles the L1 is busy taking a line in */
  double icache_miss;                                     /* cycles without new instructions, from L2 */
  double mem_latency, mem_repeat, mem_gap, mem_writeback; /* a line of L2 from memory: alone; one behind the other; pause behind a line */
  double tlb_pages, tlb_user, tlb_kernel;                 /* pages a program has in the TLB: IRIX keeps 10 of the 64 entries, of two pages each, to
                                                             itself; cycles of a TLB miss that the counters see, and those they do not */
  double itlb_miss;                                       /* cycles without new instructions when the code goes to a page that is not among the
                                                             eight the fetch stage knows, but is in the TLB */
} P = { 4, 32, 16, 31, 4,  5, 6, 9, 10, 34, 66,  2, 2, 3,  1, 2, 2, 2, 4, 1, 3, 1, 1, 1, 0, 0,  32, 32, 1024, 64, 4, 0,  10, 3, 4, 6.7,  6, 0,  1,  14,  102.5, 143.3, 55.3, 14,  108, 15, 53,  3 };
static const char *const names[] = { "decode", "active", "queue", "regs", "branches", "mult_lo", "multu_lo", "dmult_lo", "dmultu_lo", "div_lo", "ddiv_lo",
  "load", "merge_load", "fp_load", "graduate_after", "reuse", "store_to_load", "set_wait", "retry", "load_waits", "mispredict", "squash", "bht", "bht_delay", "fp_branch", "mult_stop",
  "l1_kb", "l1_line", "l2_kb", "l2_line", "misses", "miss_hold", "l2_latency", "l2_phase", "l2_repeat", "l2_writeback", "l2_way", "l2_upgrade", "refill", "icache_miss",
  "mem_latency", "mem_repeat", "mem_gap", "mem_writeback", "tlb_pages", "tlb_user", "tlb_kernel", "itlb_miss" };

static void set(const char *key, double value)
{
  size_t i;
  for (i = 0; i < sizeof names / sizeof *names; i++) if (!strcmp(key, names[i])) { ((double *) &P)[i] = value; return; }
  fprintf(stderr, "unknown parameter %s\n", key); exit(2);
}
static void read_parameters(const char *file)
{
  char line[300], key[100]; double v; FILE *f = fopen(file, "r");
  if (!f) { perror(file); exit(1); }
  while (fgets(line, sizeof line, f)) if (sscanf(line, " %99[a-z0-9_] %lf", key, &v) == 2) set(key, v);
  fclose(f);
}

#define NAME "r10k"
#define LATENCY(what) ((int) P.what)
#include "mips.h"

/* ---- caches, memory, TLB ------------------------------------------------- */

/* A quantity of cycles need not be a whole number: 6.7 becomes 6, 7, 7, 6, 7 ...  */
static s64 whole(double x, double *rest) { const double y = x + *rest, n = floor(y + 1e-9); *rest = y - n; return (s64) n; }

typedef struct { u32 tag; int valid, dirty; s64 fill, used; } line;               /* fill: when the data arrives */
static line L1[2][8192], L2[2][65536], IC[2][512];
static u8 mru[65536];                                     /* the way prediction table of the L2: the way that was used last */
static struct { u32 pair; s64 used; } tlb[256];
static struct { u32 page; s64 used; } itlb[8]; static u32 code_page = 0xFFFFFFFF;       /* the pages of code the fetch stage knows; the one it is in */
static s64 now, use, l2_free, mem_data = -1000000, miss_end[16], busy_from[16], busy_to[16];
static double c_l1, c_l2, c_tlb, c_way, c_clean, c_code; static double r1, r2, r4, r5, r6, r7, r8;
static u32 colours, shift;                                /* -c and -a */

static line *lookup(line *w0, line *w1, u32 tag) { return w0->valid && w0->tag == tag ? w0 : w1->valid && w1->tag == tag ? w1 : NULL; }
static line *older(line *w0, line *w1) { return !w0->valid ? w0 : !w1->valid ? w1 : w0->used <= w1->used ? w0 : w1; }

static u32 random_state = 1;
static u32 random_number(void) { return random_state = random_state * 1103515245u + 12345u, random_state >> 8; }
static int in_tlb(u32 a)
{ int i; const int n = (int) P.tlb_pages / 2; for (i = 0; i < n; i++) if (tlb[i].used && tlb[i].pair == a >> 13) { tlb[i].used = ++use; return 1; } return 0; }
/* The entry that goes takes its pages out of the fetch stage's table, too: on the O2 a page of code
   that is in use all the time needs its entry of the TLB like any other (measured with tlbcap).  */
static void fill_tlb(u32 a)
{
  const int n = (int) P.tlb_pages / 2; int i, o = (int) (random_number() % (u32) n);
  for (i = 0; i < n; i++) if (!tlb[i].used) o = i;
  if (tlb[o].used) { for (i = 0; i < 8; i++) if (itlb[i].page >> 1 == tlb[o].pair) itlb[i].used = 0; if (code_page >> 1 == tlb[o].pair) code_page = 0xFFFFFFFF; }
  tlb[o].pair = a >> 13; tlb[o].used = ++use; c_tlb++;
}

/* Code needs the TLB as data do.  The fetch stage keeps the eight pages it used last and asks the TLB only about another one.  */
static int in_itlb(u32 a)
{ int i; for (i = 0; i < 8; i++) if (itlb[i].used && itlb[i].page == a >> 12) { itlb[i].used = ++use; return 1; } return 0; }
static void fill_itlb(u32 a)
{ int i, o = 0; for (i = 1; i < 8; i++) if (itlb[i].used < itlb[o].used) o = i; itlb[o].page = a >> 12; itlb[o].used = ++use; }

/* The L2 is addressed with physical addresses.  IRIX tries to give a page the
   place in the L2 that its virtual address has; -c puts every page somewhere else.  */
static u32 physical(u32 a)
{
  u32 h = (a >> 12) * 2654435761u + colours * 40503u;
  if (!colours) return a;
  h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
  return (h & 0xFFFFF) << 12 | (a & 4095);
}
static s64 up(s64 t, s64 step) { return step > 1 ? (t + step - 1) / step * step : t; }

/* When the data of address a can be used at the earliest if the cache is asked
   in cycle c; -1 if no further miss can be started now.  */
static s64 cache_access(u32 a, int write, s64 c, s64 hit)
{
  const u32 n1 = a / (u32) P.l1_line, sets1 = (u32) (P.l1_kb * 512 / P.l1_line), s1 = n1 % sets1;
  const u32 n2 = physical(a) / (u32) P.l2_line, sets2 = (u32) (P.l2_kb * 512 / P.l2_line), s2 = n2 % sets2;
  line *x = lookup(&L1[0][s1], &L1[1][s1], n1), *y; s64 start, done; int i, slot = -1, way;
  if (x) {
    x->used = ++use;
    if (write && !x->dirty) {                             /* the first store to a line that was only read: the L2 has to know */
      x->dirty = 1; start = c > l2_free ? c : l2_free; l2_free = start + whole(P.l2_upgrade, &r8);
      y = lookup(&L2[0][s2], &L2[1][s2], n2); if (y && !y->dirty) { y->dirty = 1; c_clean++; }
    }
    return x->fill > c + hit ? x->fill : c + hit;
  }
  for (i = 0; i < (int) P.misses; i++) if (miss_end[i] <= c) slot = i;
  if (slot < 0) return -1;
  c_l1++;
  start = c > l2_free ? c : l2_free;
  l2_free = start + whole(P.l2_repeat, &r1);
  x = older(&L1[0][s1], &L1[1][s1]);
  if (x->valid && x->dirty) {                             /* the old line has to go to L2 first */
    line *o; const u32 on2 = physical(x->tag * (u32) P.l1_line) / (u32) P.l2_line;
    l2_free += whole(P.l2_writeback, &r2); o = lookup(&L2[0][on2 % sets2], &L2[1][on2 % sets2], on2); if (o) o->dirty = 1;
  }
  done = start + (s64) P.l2_latency;
  way = L2[0][s2].valid && L2[0][s2].tag == n2 ? 0 : L2[1][s2].valid && L2[1][s2].tag == n2 ? 1 : -1;
  if (way >= 0) {
    /* Only one way is read at a time: the one that was used last in this set.
       If the line is in the other one, the L2 is read once more.  */
    y = &L2[way][s2]; y->used = ++use;
    if (way != mru[s2]) { c_way++; done += (s64) P.l2_way; l2_free += (s64) P.l2_way; mru[s2] = (u8) way; }
    done = up(done, (s64) P.l2_phase);
    if (y->fill > done) done = y->fill;
  } else {
    /* From memory.  A request that is waiting when the line before it arrives
       follows after mem_repeat cycles; a later one has to let mem_gap cycles
       pass, and then takes mem_latency.  The new line takes the way that was
       not used last, unless the other one is empty.  */
    s64 m;
    way = L2[mru[s2]][s2].valid ? !mru[s2] : mru[s2]; y = &L2[way][s2]; mru[s2] = (u8) way;
    c_l2++;
    if (done <= mem_data) m = mem_data + whole(P.mem_repeat, &r4);
    else { m = mem_data + (s64) P.mem_gap; if (m < done) m = done; m += whole(P.mem_latency, &r6); }
    if (y->valid && y->dirty) m += whole(P.mem_writeback, &r5);
    mem_data = done = m;
    y->tag = n2; y->valid = 1; y->dirty = 0; y->fill = done; y->used = ++use;
  }
  x->tag = n1; x->valid = 1; x->dirty = write; x->fill = done; x->used = ++use;
  miss_end[slot] = done + (s64) P.miss_hold; busy_from[slot] = done - 1; busy_to[slot] = done - 1 + whole(P.refill, &r7);
  return done;
}

/* ---- the pipeline --------------------------------------------------------- */

#define NEVER ((s64) 1 << 60)
#define W 256                                             /* instructions in flight; a power of 2, more than the active list */
typedef struct {
  insn x; s64 decoded, issued, ready, ready_hi, done, graduated;      /* ready: a dependent instruction may be issued */
  s64 from[3]; int from_hi[3];                            /* which instructions write the operands (their number), -1: nobody in flight */
  int slots, needs_queue, isint, isfp, mem, queued; s64 wait;         /* queued: it has a place in a queue; wait: a load may be tried again */
  int pending, holds;                                     /* a branch that is not resolved; a jump whose target only its register tells */
  int place; s64 behind;                                  /* place in its queue; the instruction an access waits for */
  s64 complete;                                           /* when this one and everything before it was finished */
  int retry;                                              /* the access did not get at the cache and is made again */
  s64 poll;                                               /* it asks again in this cycle, but only something else that happens can help it */
  s64 asked;                                              /* when only the old value of an ldl was missing */
  int has_line, conflict, oldest;                         /* the access was made (2: in the reserved way); it had to wait for the set; it was the oldest there */
  /* Only for -v: its number among all decoded instructions and those of its operands; the first
     calculation of an address and how many there were; the unit; where the data came from
     (0 L1, 1 L2, 2 memory); a TLB miss; why an access waited (1 store before it, 2 its set, 4 no place for a miss,
     8 a store or an older load had the cache, 16 the old value of an ldl).  */
  s64 id, from_id[3], first_issue, behind_id; int tries, unit, level, tlb, why;
} entry;
static entry E[W];
#define OF(i) E[(i) & (W - 1)]

static s64 writer[REGS]; static u8 bht[512];              /* two bits for each pair of instructions */
#define BHT(at) bht[((at) + 4 * shift) >> 3 & 511]
#define LINE(at) (((at) + 4 * shift) >> 6)
static struct { double cycles, kernel, graduated, issued, branches, wrong, alu1, alu2, agu, full, lost; } T;
/* The system fills the TLB.  The counters stand still meanwhile, the L2 and the memory do not.  */
static void system_fills_tlb(u32 a)
{
  const s64 k = (s64) P.tlb_kernel; int i;
  fill_tlb(a); T.kernel += P.tlb_kernel;
  mem_data -= k; l2_free -= k; for (i = 0; i < (int) P.misses; i++) { miss_end[i] -= k; busy_from[i] -= k; busy_to[i] -= k; }
}
static int round_robin;                                   /* where the search for ALU2 begins */
#define P1(e) ((e)->place)                                /* also in the queue of the floating-point instructions */
#define P2(e) (((e)->place - round_robin) & 15)
static int trace;                                         /* how many instructions -t still shows */
static void show(const entry *e, s64 base);
static s64 detail_first, detail_count, detail_on, serial, run_begin;       /* -v: which instructions, counted as they are decoded */
static void detail(const entry *e, s64 squashed);
#define EVENT(what, value) { if (detail_on && serial >= detail_first && serial < detail_first + detail_count) printf("e %lld %s %lld\n", (long long) (now - run_begin), what, (long long) (value)); }

/* What run() keeps from cycle to cycle.  */
static insn buffer[16]; static int count;                 /* fetched, not decoded yet */
static s64 head, tail, fetch_at, code_at;                 /* the instructions in flight; fetching goes on at ..., and the line of code is there at ... */
static int place[16], fp_place[16], active, intq, addrq, fpq, iregs, fregs, pending, after_branch, finished;
static int f_slot, f_divert; static u32 f_wrong;          /* the next instruction is the last before a jump; behind it the wrong path begins, there */
static u64 saved_R[REGS]; static u32 saved_pc, saved_npc; /* the right path, while the wrong one is followed */
static s64 alu2_from, alu2_blocked[3], alu2_owner;         /* a multiplication keeps ALU2; which instruction it is */
#define BANK(x) ((x)->addr / (u32) P.l1_line & 1)         /* the L1 has two banks, lines take turns */
static double window; static int profiling;        /* -x: how many instructions may still be fetched; its cycles are counted */
static u32 *profile_of(u32 at);
static s64 written[2];                                    /* when a store graduated last that writes to each bank */
static s64 squash_at, squash_branch, restart;             /* when the wrong path ends, behind which branch, and when the right one is fetched */
static struct { s64 at; insn x; } bht_queue[16]; static int bht_first, bht_last;

/* Do two instructions touch the same bytes?  The processor compares the number
   of the doubleword and a mask of its eight bytes.  */
static int same_bytes(const insn *a, const insn *b)
{
  const u32 x = a->addr + (u32) a->first, y = b->addr + (u32) b->first;
  if ((x ^ y) >> 3) return 0;
  return (((1u << a->bytes) - 1) << (x & 7) & ((1u << b->bytes) - 1) << (y & 7)) != 0;
}

/* Two lines of the same set.  One way is free for accesses in any order: the
   first line that is used keeps it until its last access graduates.  The other
   way is reserved for the oldest access to the set, so that the processor
   cannot block itself.  Who wants it, or has already waited, waits until it is
   the oldest.  The result is the instruction to wait for, or -1.  */
static s64 set_conflict(s64 j)
{
  entry *const e = &OF(j); const u32 line = e->x.addr / (u32) P.l1_line, sets = (u32) (P.l1_kb * 1024 / P.l1_line / 2);
  s64 k, older = -1; int held = 0, leaving = !e->conflict;
  for (k = head; k < tail; k++) {
    const entry *o = &OF(k); u32 other;
    if (o->done > now + 1 || k - head > 3) leaving = 0;    /* those before it graduate while this address is calculated */
    if (k == j || o->issued < 0 || (o->x.kind != LOAD && o->x.kind != STORE)) continue;
    other = o->x.addr / (u32) P.l1_line;
    if (other % sets != line % sets) continue;
    if (k < j && !leaving) older = k;                     /* in the end the last one before it */
    if (o->has_line == 1 && other != line) held = 1;
  }
  if (older < 0) { if (held || e->conflict) e->oldest = 1; return -1; }
  return held || e->conflict ? older : -1;
}

static s64 operand(const entry *e, int i)                 /* the cycle from which on operand i can be used */
{
  const entry *p;
  if (e->from[i] < 0) return 0;
  p = &OF(e->from[i]);
  if (p->x.pc == 0 && p->decoded < 0) return 0;
  /* A jump through a register reads it from the register file: the value has to be written there.  */
  if (e->x.kind == JUMPREG) return p->done;
  /* fr of a madd is added two cycles after the madd has begun; only the sum of another madd comes straight to that place.  */
  if (i == 0 && e->x.madd && p->x.madd && p->ready < NEVER) return p->ready - 2;
  return e->from_hi[i] ? p->ready_hi : p->ready;
}
/* The divider and the square-root unit work side by side.  Each can begin again two cycles after its result.
   An rsqrt takes the root first and then waits for the divider; it holds the square-root unit until four
   cycles after it got there.  Measured: the manual lists only how long one kind of instruction takes.  */
static s64 root_free, div_free, root_ready = NEVER, rsqrt_id; static entry *rsqrt;
static int can_divide(const insn *x) { return x->root ? root_ready == NEVER && root_free <= now : div_free <= now; }

static void divide(entry *e)
{
  const s64 end = e->ready + 2;
  if (!e->x.root) div_free = end;
  else if (e->x.root == e->x.latency) root_free = end;
  else { root_ready = now + e->x.root; rsqrt = e; rsqrt_id = e->id; e->ready = e->done = NEVER; }
}

static void second_half(void)                             /* of an rsqrt, in the divider */
{
  const int latency = rsqrt->x.latency - rsqrt->x.root;
  root_free = now + 4; root_ready = NEVER;
  if (rsqrt->id != rsqrt_id) return;                      /* it was on a wrong path */
  rsqrt->ready = now + latency; rsqrt->done = rsqrt->ready + (s64) P.graduate_after; div_free = now + latency + 2;
}

/* Whether a store that has not graduated holds back the ldl, ldr, lwl or lwr number j.  It does if its data
   are not there yet, or if it stands between the ldl and the instruction that writes the old value of the
   ldl's register.  Found by trying: it is what fits the loops of rules.loops, bank.loops and combos.loops best;
   nothing written about the processor mentions it.  */
static int store_holds_back(s64 j)
{
  const s64 old_value = OF(j).from[1]; s64 i;
  for (i = head; i < j; i++) if (OF(i).x.kind == STORE && (OF(i).done > now || i > old_value)) return 1;
  return 0;
}

static s64 operands(const entry *e)
{ s64 r = operand(e, 0); const s64 q = operand(e, 1), s = operand(e, 2); if (q > r) r = q; if (s > r) r = s; return r; }

/* The first cycle in which an access that waited for another instruction can go on.  */
static s64 go_on(const entry *e)
{
  const entry *b = &OF(e->behind); s64 a, c;
  a = b->graduated + 1; c = b->complete + (s64) (e->conflict ? P.set_wait : P.store_to_load); return a > c ? a : c;
}

/* The two bits of a branch.  They are read when the branch is fetched and go
   with it; when it is resolved they are moved one step towards what it did and
   written back.  What another instance of the branch wrote in between is lost
   (P.bht = 1).  P.bht = 0 would be the table of the textbook, which counts on
   from what is in it at that moment.  */
static void write_bht(const insn *x)
{
  u8 *const h = &BHT(x->pc); int c = (int) P.bht & 1 ? x->bits : *h;
  c += x->taken ? 1 : -1; *h = (u8) (c < 0 ? 0 : c > 3 ? 3 : c);
}
static void resolve_bht(const insn *x)
{
  if (x->kind != BRANCH || !x->conditional || x->likely || x->spec) return;
  if (P.bht_delay < 1) { write_bht(x); return; }
  bht_queue[bht_last & 15].at = now + (s64) P.bht_delay; bht_queue[bht_last++ & 15].x = *x;
}

/* After a wrongly predicted path: the counts of everything that is still in flight.  */
static void recount(void)
{
  s64 j; int i;
  active = intq = addrq = fpq = iregs = fregs = pending = 0;
  for (i = 0; i < 16; i++) place[i] = fp_place[i] = 0;
  for (i = 0; i < REGS; i++) writer[i] = -1;
  for (j = head; j < tail; j++) {
    const entry *e = &OF(j);
    active += e->slots; addrq += e->mem; pending += e->pending;
    if (e->queued) { intq += e->isint; fpq += e->isfp; if (e->isint) place[e->place] = 1; else fp_place[e->place] = 1; }
    if (e->x.kind == MULT) { iregs += 2; writer[LO] = writer[HI] = j; }
    else if (e->x.dst) { writer[e->x.dst] = j; if (e->x.dst < F) iregs++; else if (e->x.dst < FCC) fregs++; }
  }
}

/* The branch `b` was predicted wrongly: what was fetched behind it (and behind
   the instruction after it) goes, the registers and the memory get back what
   the right path had.  The caches and the units keep what was done to them.  */
static void squash(s64 b)
{
  s64 j; int i, n = 0;
  after_branch = 0;
  if (spec) {
    memcpy(R, saved_R, sizeof R); pc = saved_pc; npc = saved_npc; spec = 0; f_slot = 0;
    while (undone) { undone--; *AT(undo[undone].a) = undo[undone].old; }
  } else if (f_divert) {                                  /* the instruction behind the branch has not even been fetched */
    f_slot = OF(b).x.taken; if (f_slot) after_branch = 2;
  }
  f_divert = 0; halted = 0;
  for (j = b + 1; j < tail && !OF(j).x.spec; j++) { }
  if (detail_on) { s64 k; if (tail > j) printf("e %lld squash %lld\n", (long long) (now - run_begin), (long long) (tail - j)); for (k = j; k < tail; k++) detail(&OF(k), now); }
  tail = j;
  if (alu2_owner >= tail) { alu2_owner = alu2_blocked[0] = alu2_blocked[1] = alu2_blocked[2] = -1; alu2_from = now + (s64) P.mult_stop; }       /* a multiplication of the wrong path is given up */
  for (i = 0; i < count; i++) if (!buffer[i].spec) buffer[n++] = buffer[i];
  count = n;
  recount();
}

/* A branch, or a jump through a register, has been executed.  */
static void resolved(s64 j)
{
  entry *e = &OF(j);
  if (e->pending) { e->pending = 0; pending--; }
  if ((int) P.bht < 2) resolve_bht(&e->x);
  if (e->x.wrong) { squash_at = now + (s64) P.squash; squash_branch = j; restart = now + (s64) P.mispredict - 1; }
  if (e->holds && tail > j + 1 && fetch_at == NEVER && !spec) fetch_at = now + (s64) P.mispredict - 1;       /* now the target is known */
}

/* From pc on until the outermost function returns or, with -x, `window` instructions later or at a system call.  */
static void timing(void)
{
  s64 last = now, complete = now, stalled = -1, shown = -1, adder[4] = { -1, -1, -1, -1 }, cvt[2] = { -9, -9 };
  int moved, late, freed[8] = { 0 }; s64 freed_at[8] = { -9, -9, -9, -9, -9, -9, -9, -9 };
  int i; const s64 begin = now;
  run_begin = now; serial = 0;
  spec = halted = unknown = undone = 0;
  for (i = 0; i < REGS; i++) writer[i] = -1;
  for (i = 0; i < W; i++) { E[i].x.pc = 0; E[i].decoded = -1; }
  for (i = 0; i < 16; i++) place[i] = fp_place[i] = 0;
  head = tail = fetch_at = code_at = 0; count = active = intq = addrq = fpq = iregs = fregs = pending = after_branch = finished = f_slot = f_divert = 0;
  written[0] = written[1] = -1;
  squash_at = alu2_owner = alu2_blocked[0] = alu2_blocked[1] = alu2_blocked[2] = -1; alu2_from = 0; bht_first = bht_last = 0;

  while (!finished || head < tail) {
    s64 j; int l1_busy = 0; const double before = T.graduated + T.issued; const s64 tail0 = tail; const int count0 = count; int n, stores = 0, a1 = 0, a2 = 0, agu = 0; const int limit = (int) P.active;

    /* Graduation: up to four of the oldest, in order; one store a cycle.  A
       store changes the cache only now, so its line has to be there.  */
    for (n = 0; n < 4 && head < tail; n++) {
      entry *e = &OF(head);
      if (e->done > now) break;
      if (e->x.spec) { fprintf(stderr, "r10k: %s: the wrong path graduates: impossible parameters\n", running); exit(4); }
      if (e->x.kind == STORE) { if (stores++) break; written[BANK(&e->x)] = now; }
      if (e->done > complete) complete = e->done;
      e->complete = complete;
      if (profiling) *profile_of(e->x.pc) += (u32) (now - last);
      e->graduated = last = now; T.graduated += e->slots; active -= e->slots;       /* the processor counts a multiplication twice, too */
      if ((int) P.bht >= 2) resolve_bht(&e->x);
      if (freed_at[now & 7] != now) { freed_at[now & 7] = now; freed[now & 7] = 0; }
      freed[now & 7] += e->slots;
      addrq -= e->mem;
      if (e->x.kind == MULT) iregs -= 2; else if (e->x.dst >= F && e->x.dst < FCC) fregs--; else if (e->x.dst && e->x.dst < F) iregs--;
      if (trace > 0) { if (shown < 0) shown = e->decoded; show(e, shown); trace--; }
      if (detail_on) detail(e, -1);
      head++;
    }

    /* A TLB miss is an exception: it waits until it is the oldest, and then
       everything behind it starts again.  */
    if (head < tail && (OF(head).x.kind == LOAD || OF(head).x.kind == STORE) && OF(head).issued >= 0 && OF(head).done == NEVER && OF(head).wait == NEVER) {
      entry *e = &OF(head);
      for (j = head; j < tail; j++) if (OF(j).issued >= 0 && OF(j).done == NEVER && OF(j).wait == NEVER) { OF(j).issued = -1; OF(j).wait = 0; }
      if (!in_tlb(e->x.addr)) { system_fills_tlb(e->x.addr); stalled = now + (s64) P.tlb_user; e->tlb = 1; }
    }

    for (i = 0; i < (int) P.misses; i++) if (now >= busy_from[i] && now < busy_to[i]) l1_busy = 1;
    if (now >= stalled) {
      /* Which instructions can go: the oldest first, but what only one ALU can do has priority there.  */
      if (root_ready <= now && div_free <= now) second_half();
      s64 pick1 = -1, pick2 = -1, any1 = -1, any2 = -1, pick_add = -1, pick_mult = -1, again = -1; int lost = 0, unknown_address = 0;
      /* An access that is made again needs the cache but not the address unit: another load may be sent
         there in the same cycle.  Only one of the two gets its data, the older one.  */
      for (j = head; j < tail && again < 0; j++) if (OF(j).retry && OF(j).wait <= now && !OF(j).has_line) again = j;
      for (j = head; j < tail; j++) {
        entry *e = &OF(j); s64 r;
        if (e->x.kind == STORE && e->issued < 0) unknown_address = 1;
        if (e->issued >= 0 && !(!e->has_line && e->mem && e->done == NEVER && e->wait != NEVER && e->wait <= now)) continue;
        if (!e->needs_queue || e->decoded >= now) continue;
        switch (e->x.kind) {
        case ALU: case SHIFT: case BRANCH: case MULT: case JUMPREG: case TOFP:
          r = operands(e);
          if (e->x.fp_cond) {                             /* no ALU: the graduation unit looks at the bit of the comparison */
            if (r + (s64) P.fp_branch > now) break;
            e->issued = e->first_issue = now; e->unit = 'G'; e->ready = now + 1; e->done = e->ready + (s64) P.graduate_after; T.issued++; resolved(j);
            break;
          }
          if (r > now) break;
          /* The place in the queue decides, not the age (Yeager, "Integer queue").  For
             ALU2 the order goes round, so that nobody waits for ever.  */
          { const int p1 = P1(e), p2 = P2(e);
            if (e->x.kind == MULT) { if (alu2_from <= now && (pick2 < 0 || p2 < P2(&OF(pick2)))) pick2 = j; }
            else if (e->x.kind == ALU) { if (any1 < 0 || p1 < P1(&OF(any1))) any1 = j; if (any2 < 0 || p2 < P2(&OF(any2))) any2 = j; }
            else if (pick1 < 0 || p1 < P1(&OF(pick1))) pick1 = j; }
          break;
        case FADD: case FMUL: case FDIV: case FROMFP:
          if (operands(e) > now) break;
          if (e->x.kind == FDIV && !can_divide(&e->x)) break;
          if (e->x.long_cvt && now - cvt[0] < 4) break;   /* two of them, then two cycles nothing */
          /* The place decides here, too: the article calls this queue very similar to the integer one.  */
          if (e->x.kind == FADD && !e->x.madd) {
            if (adder[0] == now || adder[1] == now || adder[2] == now || adder[3] == now) break;                                       /* a madd adds now */
            if (pick_add < 0 || P1(e) < P1(&OF(pick_add))) pick_add = j;
          } else if (pick_mult < 0 || P1(e) < P1(&OF(pick_mult))) pick_mult = j;
          break;
        case LOAD: case STORE: case PREFETCH: {
          s64 k, t; int blocked = 0; const int first = e->issued < 0;
          if (again >= 0 ? j != again && (agu || (!first && j > again)) : agu) break;
          if (j == again && lost) { e->wait = now + (s64) P.retry; again = -1; break; }     /* an older access was faster */
          if (l1_busy) break;
          r = operand(e, 0); if (e->x.kind != STORE) { const s64 q = operand(e, 2), s = operand(e, 1); if (q > r) r = q; if (s > r && !e->x.merge) r = s; }
          if (r > now) break;
          if (e->x.kind == LOAD && unknown_address && P.load_waits) break;
          if (j != again) { agu = 1; if (first && again > j && e->x.kind == LOAD) lost = 1; }
          if (first) { T.issued++; T.agu++; e->first_issue = now; }
          e->issued = now; e->unit = 'A'; e->tries++;
          if (!in_tlb(e->x.addr)) { if (e->x.kind == PREFETCH) { e->done = now + 1; break; } e->wait = NEVER; e->done = NEVER; break; }
          if (e->x.kind != PREFETCH) {
            if (e->x.kind == LOAD) for (k = j - 1; k >= head; k--)          /* bytes that an older store has not written yet */
              if (OF(k).x.kind == STORE && same_bytes(&OF(k).x, &e->x)) { e->behind = k; e->behind_id = OF(k).id; blocked = 1; e->why |= 1; break; }
            if (!blocked && (k = set_conflict(j)) >= 0) { e->behind = k; e->behind_id = OF(k).id; e->conflict = blocked = 1; e->why |= 2; }
            if (!blocked && e->behind >= 0 && now < go_on(e)) blocked = 1;
            if (blocked) { e->wait = e->poll = now + 1; e->done = NEVER; e->retry = 0; if (j != again) agu = first; break; }
            if (!first && again > j) lost = 1;
            /* An ldl does not wait in the queue for the old value of its register.  It is not successful as
               long as that is missing, or a store holds it back.  */
            if (e->x.merge && e->x.kind == LOAD) {
              const int store = store_holds_back(j);
              if (store || operand(e, 1) > now) { if (!store) e->asked = now; e->wait = now + (s64) P.retry; e->done = NEVER; e->retry = 1; e->why |= 16; break; }
            }
            /* A store writes in the cycle after its graduation, and a load issued now would read in the same.  */
            if (e->x.kind == LOAD && written[BANK(&e->x)] == now) { e->wait = now + (s64) P.retry; e->done = NEVER; e->retry = 1; e->why |= 8; break; }
            if (again >= 0 && again < j && e->x.kind == LOAD) { e->wait = now + (s64) P.retry; e->done = NEVER; e->retry = 1; e->why |= 8; break; }
          }
          { const double l1 = c_l1, l2 = c_l2;
            t = cache_access(e->x.addr + (u32) e->x.first, e->x.kind == STORE || (e->x.kind == PREFETCH && e->x.hint & 1), now, e->x.latency);
            if (c_l2 > l2) e->level = 2; else if (c_l1 > l1) e->level = 1; }
          if (t >= 0 && e->x.kind != PREFETCH) { e->has_line = 1 + e->oldest; T.issued += e->conflict; }
          /* No miss can be started while four are under way: it is tried again.  */
          if (t < 0) { e->wait = e->poll = now + 1; e->done = NEVER; e->why |= 4; if (e->x.kind == STORE) { e->issued = -1; unknown_address = 1; } break; }
          if (e->x.kind == LOAD) { e->ready = t; e->done = t + (s64) P.graduate_after + 1; }
          else if (e->x.kind == PREFETCH) { e->done = now + 1; e->has_line = 1; }          /* it does not wait for its line */
          else e->done = NEVER, e->wait = t;              /* a store also needs its data, see below */
          break; }
        default: break;
        }
      }
      /* ALU2 multiplies alone, but an addition loses it in the first cycle of
         a multiplication and in the two in which LO and HI are written.  */
      { const int busy2 = alu2_blocked[0] == now || alu2_blocked[1] == now || alu2_blocked[2] == now;
        s64 one = pick1, two = busy2 ? -1 : pick2;
        if (two < 0 && !busy2) two = any2;
        if (one < 0) {                                    /* ALU1 is free for an addition: not the one ALU2 took */
          if (any1 >= 0 && any1 != two) one = any1;
          else for (j = head; j < tail; j++) { entry *e = &OF(j);
            if (j != two && e->x.kind == ALU && e->issued < 0 && e->needs_queue && e->decoded < now && operands(e) <= now && (one < 0 || P1(e) < P1(&OF(one)))) one = j; }
        }
        if (one >= 0) { entry *e = &OF(one); a1 = 1; e->unit = '1';
          e->issued = e->first_issue = now; e->ready = e->ready_hi = now + e->x.latency; e->done = e->ready + (s64) P.graduate_after; intq--; e->queued = 0; T.issued++; place[e->place] = 0;
          if (e->x.kind == BRANCH || e->x.kind == JUMPREG) resolved(one); }
        if (two >= 0) { entry *e = &OF(two); a2 = 1; e->unit = '2';
          e->issued = e->first_issue = now; e->ready = now + e->x.latency; e->ready_hi = e->ready + 1; e->done = e->ready + (s64) P.graduate_after + (e->x.kind == MULT); intq--; e->queued = 0; T.issued++; place[e->place] = 0; round_robin = (e->place + 1) & 15;
          if (e->x.kind == MULT) { alu2_owner = two; alu2_from = now + e->x.latency + 1; alu2_blocked[0] = e->ready - 1; alu2_blocked[1] = e->ready; alu2_blocked[2] = now + 1; } }
        T.alu1 += a1; T.alu2 += a2; }
      /* One instruction for the adder and one for the multiplier, which is also the way to the divider.  */
      for (i = 0; i < 2; i++) if ((j = i ? pick_mult : pick_add) >= 0) { entry *e = &OF(j);
        if (e->x.madd) adder[now & 3] = now + 2;          /* it multiplies for two cycles and then adds for two */
        if (e->x.long_cvt) { cvt[0] = cvt[1]; cvt[1] = now; }
        e->issued = e->first_issue = now; e->ready = now + e->x.latency; e->done = e->ready + (s64) P.graduate_after; T.issued++; fpq--; e->queued = 0; fp_place[e->place] = 0;
        e->unit = e->x.kind == FDIV ? 'D' : i ? 'M' : 'F';
        if (e->x.kind == FDIV) divide(e);
      }
      /* The old value of an ldl may be calculated in the very cycle in which it is issued.  */
      for (j = head; j < tail; j++) { entry *e = &OF(j);
        if (e->x.merge && e->x.kind == LOAD && e->asked == now && !e->has_line && operand(e, 1) <= now + 1 && OF(e->from[1]).x.kind != LOAD && written[BANK(&e->x)] != now) {
          const s64 t = cache_access(e->x.addr + (u32) e->x.first, 0, now, e->x.latency);
          if (t >= 0) { e->has_line = 1; e->retry = 0; e->ready = t; e->done = t + (s64) P.graduate_after + 1; } } }
      /* A store can graduate when its data are there.  A load that waits for it goes on afterwards.  */
      for (j = head; j < tail; j++) { entry *e = &OF(j);
        if (e->x.kind == STORE && e->has_line && e->done == NEVER) {
          s64 r = operand(e, 1); const s64 s = operand(e, 2); if (s > r) r = s;
          if (r < NEVER) { e->done = r + (s64) P.graduate_after; if (e->done < e->wait + 1) e->done = e->wait + 1; if (e->done < e->issued + 3) e->done = e->issued + 3; e->ready = e->done; } } }
    }
    /* The wrong path ends here.  */
    if (squash_at >= 0 && squash_at <= now) { squash(squash_branch); squash_at = -1; fetch_at = restart; }

    /* Decoding: up to four a cycle; the second branch, a multiplication and
       every full resource end the group.  */
    for (late = 0, i = 0; i < 8; i++) if (freed_at[i] > now - (s64) P.reuse) late += freed[i];      /* free, but not yet to be used */
    { int used = 0, branches = 0;
      while (used < count && used < (int) P.decode && now >= stalled) {
        insn *x = &buffer[used]; entry *e; int slots = x->kind == MULT ? 2 : 1, k, jump = x->kind == BRANCH || x->kind == JUMP || x->kind == JUMPREG, quick = 0;
        const int isfp = x->kind == FADD || x->kind == FMUL || x->kind == FDIV || x->kind == FROMFP, mem = x->kind == LOAD || x->kind == STORE || x->kind == PREFETCH;
        int isint = !isfp && !mem && x->kind != NOP && x->kind != JUMP && !x->fp_cond;
        if (jump) { if (branches) break; if (x->kind != JUMP && pending >= (int) P.branches) { EVENT("full", 5) break; } }
        if (x->kind == MULT && used == 3) break;
        if (x->kind == JUMPREG) {                         /* the register is there already: like any other jump */
          const s64 p = writer[x->src[0]];
          quick = !x->src[0] || p < head || OF(p).done <= now; if (quick) isint = 0;
        }
        if (active + late + slots > limit || (isint && intq >= (int) P.queue) || (mem && addrq >= (int) P.queue) || (isfp && fpq >= (int) P.queue)) {
          EVENT("full", active + late + slots > limit ? 0 : isint && intq >= (int) P.queue ? 1 : mem && addrq >= (int) P.queue ? 2 : 3) T.full++; break; }
        if (x->kind == MULT ? iregs + 2 > (int) P.regs : x->dst && x->dst < F ? iregs >= (int) P.regs : 0) { EVENT("full", 4) T.full++; break; }
        if (x->dst >= F && x->dst < FCC && fregs >= 32) { EVENT("full", 4) T.full++; break; }
        e = &OF(tail); memset(e, 0, sizeof *e); e->x = *x; e->decoded = now; e->issued = -1; e->ready = e->ready_hi = e->done = NEVER; e->graduated = -1; e->slots = slots; e->behind = -1; e->place = -1;
        for (k = 0; k < 3; k++) { const int s = x->src[k]; e->from[k] = s && writer[s] >= head ? writer[s] : -1; e->from_hi[k] = s == HI; e->from_id[k] = e->from[k] >= 0 ? OF(e->from[k]).id : -1; }
        e->id = serial++; e->first_issue = e->behind_id = -1;
        if (x->kind == MULT) { writer[LO] = writer[HI] = tail; iregs += 2; } else if (x->dst) { writer[x->dst] = tail; if (x->dst < F) iregs++; else if (x->dst < FCC) fregs++; }
        e->isint = isint; e->isfp = isfp; e->mem = mem; e->needs_queue = isint || isfp || mem || x->fp_cond; e->queued = isint || isfp;
        if (isint || isfp) { int *const p = isint ? place : fp_place; for (k = 0; k < 15 && p[k]; k++) { } p[k] = 1; e->place = k; }
        if (!e->needs_queue) { e->ready = now + 1; e->done = now + 1 + (s64) P.graduate_after; }
        active += slots; intq += isint; addrq += mem; fpq += isfp;
        if (jump) {
          branches = 1; T.branches++;
          if (x->kind == BRANCH || (x->kind == JUMPREG && !quick)) { e->pending = 1; pending++; }
          e->holds = x->kind == JUMPREG && !quick;
          after_branch = x->redirect ? 2 : 0;
        } else if (after_branch) {
          /* After the instruction behind a jump the next ones come one cycle later than usual.  */
          const entry *b = &OF(tail - 1);
          if (b->holds) fetch_at = b->issued >= 0 ? b->issued + (s64) P.mispredict - 1 : NEVER;
          else fetch_at = b->decoded + 2 <= now ? now : now + 1;
          after_branch = 0;
        }
        tail++; used++;
        if (x->kind == MULT) break;
      }
      if (used) { memmove(buffer, buffer + used, (size_t) (count - used) * sizeof *buffer); count -= used; } else if (!count) T.lost++; }

    /* Fetching: up to four instructions, all from one line of 64 bytes.  A
       jump takes the instruction behind it along; then nothing comes until the
       jump has been decoded.  Behind a branch the predicted path is fetched,
       be it right or wrong.  */
    while (bht_first != bht_last && bht_queue[bht_first & 15].at <= now) write_bht(&bht_queue[bht_first++ & 15].x);
    if (!finished && !halted && now >= fetch_at && now >= code_at && count <= 4 && pc >> 12 != code_page) {
      /* Another page of code.  If the fetch stage does not know it, it asks the TLB; if the TLB does not have it either,
         the system fills it in, as for data.  On a wrong path nobody does: the fetching stops.  */
      if (!in_itlb(pc)) {
        if (in_tlb(pc)) { fill_itlb(pc); code_at = now + (s64) P.itlb_miss; }
        else if (spec) halted = 1;
        else { system_fills_tlb(pc); fill_itlb(pc); code_at = now + (s64) P.tlb_user + (s64) P.itlb_miss; EVENT("code", code_at - run_begin) }      /* and then the fetch stage asks the TLB */
      }
      if (!halted) code_page = pc >> 12;
    }
    if (!finished && !halted && now >= fetch_at && now >= code_at && count <= 4) {
      const u32 group = LINE(pc); int got;
      line *l = lookup(&IC[0][group & 255], &IC[1][group & 255], group);
      if (!l) {                                           /* the line comes from the L2; on a wrong path nobody waits for it */
        l = older(&IC[0][group & 255], &IC[1][group & 255]); l->tag = group; l->valid = 1; l->used = ++use; c_code++;
        if (spec) halted = 1; else { code_at = now + (s64) P.icache_miss; EVENT("code", code_at - run_begin) }
      } else for (l->used = ++use, got = 0; got < 4 && LINE(pc) == group && !finished && !halted && now >= fetch_at; got++) {
        insn *x = &buffer[count]; const u32 at = pc; const int last_one = f_slot, divert = f_divert;
        if (pc == STOP) { halted = 1; break; }            /* a wrong path that leaves the function */
        if (program && !spec) { if (!f_slot && (window <= 0 || get(at, 4) == 12)) { finished = 1; break; } window--; }
        execute(x);
        if (unknown) { unknown = 0; halted = 1; break; }
        x->spec = spec; x->fetched = now; count++; f_slot = f_divert = 0;
        if (divert) { memcpy(saved_R, R, sizeof R); saved_pc = pc; saved_npc = npc; spec = 1; pc = f_wrong; npc = pc + 4; }
        if (last_one) { if (!spec && pc == STOP) finished = 1; fetch_at = NEVER; break; }       /* decoding sets it */
        if (x->kind == BRANCH) {
          x->bits = BHT(at); x->guess = x->likely || !x->conditional ? 1 : x->bits >= 2;
          if (spec) {                                     /* here the prediction is all there is */
            pc = at + 4; npc = x->guess ? x->target : at + 8; x->redirect = f_slot = x->guess;
          } else if (x->guess == x->taken) x->redirect = f_slot = x->taken;
          else {
            x->wrong = 1; T.wrong++;
            if (x->likely) {                              /* predicted taken: the instruction behind it is on the wrong path already */
              memcpy(saved_R, R, sizeof R); saved_pc = pc; saved_npc = npc; spec = 1; pc = at + 4; npc = x->target; x->redirect = f_slot = 1;
            } else { f_divert = 1; f_wrong = x->guess ? x->target : at + 8; x->redirect = f_slot = x->guess; }
          }
        } else if (x->kind == JUMP) x->redirect = f_slot = 1;
        else if (x->kind == JUMPREG) { if (spec) halted = 1; else x->redirect = f_slot = 1; }
        if (!spec && pc == STOP && !f_slot) finished = 1;
      }
    }
    if (detail_on && serial > detail_first && (head < tail ? OF(head).id : serial) < detail_first + detail_count)
      printf("c %lld %d %d %d %d %d %d\n", (long long) (now - run_begin), active, intq, addrq, fpq, iregs, pending);
    /* Waiting for the memory: go straight to the next cycle in which something is due.  */
    moved = T.graduated + T.issued != before || tail != tail0 || count != count0;
    now++;
    if (!moved) {
      s64 next = fetch_at > now ? fetch_at : NEVER;
#define DUE(t) { const s64 t_ = (t); if (t_ >= now && t_ < next) next = t_; }
      for (i = 0; i < 8; i++) DUE(freed_at[i] + (s64) P.reuse)
      DUE(stalled) DUE(alu2_from) DUE(alu2_blocked[0] + 1) DUE(alu2_blocked[1] + 1) DUE(root_free) DUE(div_free) DUE(root_ready) DUE(squash_at) DUE(code_at)
      if (bht_first != bht_last) DUE(bht_queue[bht_first & 15].at)
      if (fetch_at <= now && code_at <= now && count <= 4 && !finished && !halted) next = now;
      for (j = head; j < tail; j++) { const entry *e = &OF(j); DUE(e->done) DUE(e->ready) DUE(e->ready_hi) if (e->done == NEVER && e->wait != e->poll) DUE(e->wait) if (e->x.fp_cond && e->issued < 0) DUE(operand(e, 0) + (s64) P.fp_branch) if (e->behind >= 0) DUE(go_on(e)) }
      for (i = 0; i < (int) P.misses; i++) { DUE(miss_end[i]) DUE(busy_to[i]) }
      if (next < NEVER && next > now) now = next;
    }
    if (now - last > 100000) { fprintf(stderr, "r10k: %s: stuck at %08x\n", running, pc); exit(4); }
  }
  T.cycles += (double) (now - begin);
}

/* Calls a function.  With `timed` 0 it is only executed.  */
static void run(u32 function, u32 argument, int timed)
{
  memset(R, 0, sizeof R); R[29] = 0x7FF00000; R[31] = STOP; R[4] = argument; R[25] = function; pc = function; npc = pc + 4;
  if (!timed) { insn x; spec = 0; while (pc != STOP) execute(&x); return; }
  timing();
}

/* One line for -t: the instruction and D decoded, I issued, = result not there yet, G graduated.  */
static void show(const entry *e, s64 base)
{
  static const char *const kinds[] = { "nop", "alu", "shift/alu1", "branch", "jump", "jump reg", "mult/div", "load", "store", "prefetch", "fp add", "fp mult", "fp div", "to fp", "from fp" };
  char s[101]; s64 i, end;
  for (i = 0; i < 100; i++) s[i] = i % 10 ? ' ' : '.';
  s[100] = 0;
#define PUT(at, c) if ((at) - base >= 0 && (at) - base < 100) s[(at) - base] = c
  end = e->graduated; for (i = e->decoded; i < end; i++) PUT(i, '-');
  if (e->issued >= 0) { for (i = e->issued; i < e->ready && i < end; i++) PUT(i, '='); PUT(e->issued, 'I'); }
  PUT(e->decoded, 'D'); PUT(end, 'G');
  printf("%08x %08x %-11s |%s%s\n", e->x.pc, e->x.w, kinds[e->x.kind], s, e->x.wrong ? "  predicted wrongly" : "");
}

/* One line for -v, for view.py: every time of the instruction as a number.  */
static void detail(const entry *e, s64 squashed)
{
  static const char *const kinds[] = { "nop", "alu", "shift", "branch", "jump", "jr", "mult", "load", "store", "pref", "fadd", "fmul", "fdiv", "tofp", "fromfp" };
#define REL(t) ((long long) ((t) < 0 || (t) >= NEVER ? -1 : (t) - run_begin))
  if (e->id < detail_first || e->id >= detail_first + detail_count) return;
  printf("i %lld %08x %08x %s %d %lld %lld %lld %lld %lld %lld %lld %lld %c %08x %d %d %d %d %lld %lld %lld %d %d %d %d %lld\n", (long long) e->id, e->x.pc, e->x.w, kinds[e->x.kind], e->x.spec,
         REL(e->x.fetched), REL(e->decoded), REL(e->first_issue), REL(e->issued), REL(e->ready), REL(e->done), REL(e->graduated), REL(squashed), e->unit ? e->unit : '-',
         e->mem ? e->x.addr : 0, e->level, e->tlb, e->why, e->tries, (long long) e->from_id[0], (long long) e->from_id[1], (long long) e->from_id[2],
         e->x.kind == BRANCH || e->x.kind == JUMP || e->x.kind == JUMPREG ? 1 + e->x.taken : 0, e->x.guess, e->x.wrong, e->x.dst, (long long) e->behind_id);
}

#include "irix.c"
static u32 *profile_of(u32 at) { return &profile.cycles[at >> 2 & 0x1FFFFFFF]; }

int main(int argc, char **argv)
{
  static const char *const tables[3] = { "micro_kernels", "combo_kernels", "lib_kernels" };
  const char *only = NULL, *not_these = NULL, *file = NULL; int i, t, want = 0, any = 0, part = 0, parts = 1, number = 0, quick = 0, titles = 0, switches = 0;
  static char list[1 << 20]; double call[4], before, sample = 4000, period = 50000; int top = 20;
  for (i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "-p") && i + 1 < argc) read_parameters(argv[++i]);
    else if (!strcmp(argv[i], "-s") && i + 1 < argc) { char *e = strchr(argv[++i], '='); if (!e) return 2; *e = 0; set(argv[i], atof(e + 1)); }
    else if (!strcmp(argv[i], "-t") && i + 1 < argc) want = atoi(argv[++i]);
    else if (!strcmp(argv[i], "-n") && i + 1 < argc) not_these = argv[++i];
    else if (!strcmp(argv[i], "-c") && i + 1 < argc) colours = (u32) atoi(argv[++i]);
    else if (!strcmp(argv[i], "-a") && i + 1 < argc) shift = (u32) atoi(argv[++i]) & 15;
    else if (!strcmp(argv[i], "-q")) quick = 1;
    else if (!strcmp(argv[i], "-N")) titles = 1;
    else if (!strcmp(argv[i], "-w")) switches = 1;
    else if (!strcmp(argv[i], "-y")) show_calls = 1;
    else if (!strcmp(argv[i], "-r") && i + 1 < argc) root = argv[++i];
    else if (!strcmp(argv[i], "-i") && i + 1 < argc) { if (sscanf(argv[++i], "%lf/%lf", &sample, &period) != 2 || period < sample) return 2; }
    else if (!strcmp(argv[i], "-k") && i + 1 < argc) top = atoi(argv[++i]);
    else if (!strcmp(argv[i], "-x") && i + 1 < argc) { program = i + 1; break; }          /* everything behind it is the program and its arguments */
    else if (!strcmp(argv[i], "-v") && i + 1 < argc) { long long n = 0, f = 0; sscanf(argv[++i], "%lld@%lld", &n, &f); detail_count = n; detail_first = f; }
    else if (!strcmp(argv[i], "-l") && i + 1 < argc) {  /* a file with the names of the loops, one in a line */
      FILE *f = fopen(argv[++i], "r"); size_t n; if (!f) { perror(argv[i]); return 2; }
      list[0] = '\n'; n = fread(list + 1, 1, sizeof list - 3, f); fclose(f); list[n + 1] = '\n'; list[n + 2] = 0;
    }
    else if (!strcmp(argv[i], "-j") && i + 1 < argc) { if (sscanf(argv[++i], "%d/%d", &part, &parts) != 2 || parts < 1) return 2; }
    else if (!file) file = argv[i];
    else only = argv[i];
  }
  if (program) {
    M = mmap(NULL, SPACE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (M == MAP_FAILED) { perror("mmap"); return 1; }
    running = argv[program]; return whole_program(argc - program, argv + program, sample, period, top);
  }
  if (!file) { fprintf(stderr, "usage: r10k [-p PARAMETERS] [-s key=value]... [-t N] [-j PART/PARTS] [-c SEED] [-a WORDS] [-l FILE] [-q] [-w] BINARY [part of a loop's name]\n"); return 2; }
  M = mmap(NULL, SPACE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (M == MAP_FAILED) { perror("mmap"); return 1; }
  load(file);
  if (titles) {                                           /* -N: only the names of the loops */
    for (t = 0; t < 3; t++) { u32 k = symbol(tables[t]); if (k) for (; get(k, 4); k += 32) puts((char *) AT(get(k, 4))); }
    return 0;
  }
  /* What a call costs when the routine does nothing: kern takes that off, too.  */
#define EMPTY 0x7FD00000u
  put(EMPTY, 4, 0x03E00008); put(EMPTY + 4, 4, 0);
  run(EMPTY, 0, 1); memset(&T, 0, sizeof T); run(EMPTY, 0, 1);
  call[0] = T.cycles; call[1] = T.graduated; call[2] = T.issued; call[3] = T.branches;
  if (!quick) printf("# columns: units cycles graduated issued branches mispredicted l1d_misses l2d_misses tlb_misses clock l1i_misses l2_way_wrong to_clean%s\n",
                     switches ? " without_l1 without_l2" : "");
  for (t = 0; t < 3; t++) {
    u32 k = symbol(tables[t]);
    if (k) for (; get(k, 4); k += 32) {
      const char *name = (char *) AT(get(k, 4)); const u32 f = (u32) get(k + 16, 4), n = (u32) get(k + 20, 4);
      if (only && !strstr(name, only)) continue;
      if (not_these && strstr(name, not_these)) continue;
      if (list[0]) { char key[256]; snprintf(key, sizeof key, "\n%s\n", name); if (!strstr(list, key)) continue; }
      if (number++ % parts != part) { any = 1; continue; }
      any = 1; running = name;
      run((u32) get(k + 8, 4), (u32) get(k + 12, 4), 0);  /* the data */
      if (quick) { run(f, n, 0); continue; }              /* -q: can the loop run at all? */
      if (get(k + 4, 4) <= 8192) for (i = 0; i < 30; i++) run(f, n, 0);            /* the data change from call to call */
      /* Caches, TLB and prediction warm: until two runs take the same time.  One is
         not always enough: the loads behind a loop's wrongly predicted end reach the
         line behind the data only when the loop itself is fast.  */
      trace = 0;
      for (i = 0, before = -1; i < 4; i++) {
        memset(&T, 0, sizeof T); run(f, n, 1);
        if (fabs(T.cycles - before) <= .0005 * before) break;
        before = T.cycles;
      }
      memset(&T, 0, sizeof T); c_l1 = c_l2 = c_tlb = c_way = c_clean = c_code = 0; trace = want;
      if (detail_count) {
        detail_on = 1;
        puts("# i: id pc word kind spec fetched decoded issued again ready done graduated squashed unit addr level tlb why tries from0 from1 from2 jump guess wrong dst behind");
        puts("# c: cycle active intq addrq fpq registers branches");
      }
      run(f, n, 1); detail_on = 0;
      printf("%-34s | %d %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f", name, (int) get(k + 4, 4), T.cycles - call[0], T.graduated - call[1], T.issued - call[2], T.branches - call[3],
             T.wrong, c_l1, c_l2, c_tlb, T.cycles - call[0] + T.kernel, c_code, c_way, c_clean);
      if (switches) {
        const double warm = T.cycles + T.kernel;
        for (i = 0; i < 2; i++) {
          memset(L1, 0, sizeof L1); memset(IC, 0, sizeof IC);
          if (i) { memset(L2, 0, sizeof L2); memset(tlb, 0, sizeof tlb); memset(itlb, 0, sizeof itlb); code_page = 0xFFFFFFFF; memset(bht, 0, sizeof bht); }
          memset(&T, 0, sizeof T); trace = 0; run(f, n, 1); printf(" %.1f", T.cycles + T.kernel - warm);
        }
      }
      puts("");
      if (want) printf("  ALU1 busy %.0f %%, ALU2 %.0f %%, loads and stores %.0f %%; decoding stopped by a full queue or list in %.0f %% of the cycles, nothing to decode in %.0f %%\n",
                       100 * T.alu1 / T.cycles, 100 * T.alu2 / T.cycles, 100 * T.agu / T.cycles, 100 * T.full / T.cycles, 100 * T.lost / T.cycles);
    }
  }
  if (!any) { fprintf(stderr, "no such loop\n"); return 1; }
  if (quick) printf("%d loops: every instruction is known, every address is a multiple of its size\n", number);
  return 0;
}
