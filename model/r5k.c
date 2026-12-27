/* r5k.c -- a timing model of the R5000 with its caches and memory.

     r5k [-p PARAMETERS] [-s key=value]... [-t N] [-j PART/PARTS] [-c SEED] [-a WORDS]
         [-l FILE] [-q] [-w] [-N] BINARY [part of a loop's name]

   The options, the input and the output are those of r10k.c: it loads the same IRIX binary
   that runs on the SGI (kern-*), executes the loops on real data and tells how many cycles
   a call takes.  -t N shows N instructions one by one, with the cycle in which each was issued
   and what it had to wait for.

   The R5000 is a much simpler machine than the R10000, and so is this file.  Instructions are
   issued in the order of the program, and nothing is predicted or tried in advance.  An
   instruction that cannot go on makes all those behind it wait ("the pipeline slips").  So
   one number per instruction is enough: the cycle in which it is issued, which is its stage A
   of the five stages I, R, A, D, W.

   From the data sheet (IDT 79RC5000) and the R5000 pages of MIPS:
     - one instruction a cycle, and a second one beside it if one of the two belongs to the
       floating-point ALU and the other one does not;
     - two instructions are fetched a cycle, from an address that is a multiple of 8;
     - the value of a load can be used two cycles after the load was issued, any other
       integer result in the next cycle;
     - a branch and the instruction behind it take a cycle each, and the target follows
       without a pause, whether the branch is taken or not;
     - multiplication and division have a unit of their own: the pipeline waits only when
       HI or LO are read too early, or when the unit is asked again;
     - division and square root of the floating-point unit have theirs as well;
     - the caches hold 32 KB each, in two ways and lines of 32 bytes.  While a line is
       fetched, everything waits.
   Everything else is a parameter (struct params) and was measured on an O2 with an R5000 of
   200 MHz and a second-level cache of 1 MB.  */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <fenv.h>
#include <sys/mman.h>

/* ---- parameters --------------------------------------------------------- */

static struct params {
  double load;                                         /* cycles from the issue of a load until its value can be used */
  double fp_load;
  double merge_early;                                  /* ldl, ldr, lwl, lwr need the old value of their register so many cycles later than an addition would */
  double store_early;                                  /* a store needs its data so many cycles later */
  double fp_store_early;                               /* a store of a floating-point register */
  double fp_store_load;                                /* ... that a load has written: so many cycles later still */
  double waw_load;                                     /* the wait for the register that is written is so much shorter after a load */
  double fp_index;                                     /* ldxc1, sdxc1, lwxc1, swxc1: so many cycles after theirs nothing is issued */
  double fp_index_load;                                /* and their value comes so many cycles later */
  double mtc1_early;                                   /* mtc1 and dmtc1 as well */
  double jr_early;                                     /* jr needs its register so many cycles earlier */
  double mult;                                         /* cycles from a multiplication until HI and LO can be read */
  double dmult;
  double div;
  double ddiv;
  double mult_free;                                    /* until the unit takes the next one */
  double dmult_free;
  double hilo_gap;                                     /* cycles from an instruction that reads HI or LO to the next multiplication or division */
  double fadd;                                         /* latencies of the floating-point ALU */
  double fmul_s;
  double fmul_d;
  double fmadd_s;
  double fmadd_d;
  double fmul_d_again;                                 /* cycles from a multiplication in double precision to the next instruction of the ALU */
  double fmov;                                         /* mov, abs, neg, the conditional moves */
  double fcmp;                                         /* from a comparison to the branch that reads it */
  double fcvt_fix;                                     /* to an integer */
  double fcvt_d;                                       /* from an integer to .d */
  double fcvt_s;                                       /* from an integer to .s */
  double fcvt_s_again;                                 /* the ALU is busy that long with it */
  double fcvt_fmt;                                     /* .s to .d and back */
  double fdiv_s;                                       /* the unit for division and square root */
  double fdiv_d;
  double fsqrt_s;
  double fsqrt_d;
  double frsqrt_s;
  double frsqrt_d;
  double fdiv_free;                                    /* it takes the next one so many cycles before the result of the last one is there */
  double fp_odd;                                       /* cycles more for a division or root of or by infinity, or by zero */
  double waw;                                          /* 1: an instruction that writes a floating-point register waits until its last value is there */
  double mtc1;                                         /* a value on its way into a floating-point register, and out of one */
  double mfc1;
  double branch;                                       /* cycles from the issue of a jump to the issue of its target */
  double likely;                                       /* cycles lost when a branch-likely is not taken and its delay slot is given up */
  double l1_kb;                                        /* L1: two ways.  L2: one */
  double l1_line;
  double l2_kb;
  double l2_line;
  double l2_hit;                                       /* cycles the pipeline waits for a line that is in L2, at least */
  double mem;                                          /* that is in memory only */
  double bus;                                          /* the pipeline goes on only in a cycle that is a multiple of this: the clock of the bus */
  double dword;                                        /* the other three doublewords of the line follow, one in so many cycles */
  double early;                                        /* a load that has waited so long takes its doubleword from the bus, a step sooner; 0: never */
  double apart;                                        /* 1: two loads from a line that is still coming are served a step apart */
  double store_miss;                                   /* cycles more when the miss belongs to a store */
  double refill;                                       /* after a line has come, the next miss cannot begin for so many cycles */
  double evict;                                        /* ... when a changed line had to leave the L1: it is written to the L2 while the pipeline goes on */
  double evict_l2;                                     /* the L2 */
  double code_l2;                                      /* the same for a line of code */
  double code_mem;
  double tlb_pairs;                                    /* entries of the TLB a program has, of two pages each */
  double tlb_miss;                                     /* cycles of a miss, with the system's part */
  double pte;                                          /* bytes of the system's table for each entry: reading them can miss the cache, too; 0: never */
  double dtlb;                                         /* the small tables in front of the TLB: entries */
  double dtlb_miss;                                    /* cycles when the TLB has to be asked */
  double itlb;
  double itlb_miss;
} P = { 2, 2, 1, 0, 0, 1, 1, 1, 1, 0, 0, 4, 9, 36, 68, 4, 8, 3, 4, 4, 5, 4, 5, 2, 1, 1, 4, 4, 6, 3, 4, 21, 36, 21, 36, 38, 68, 2, 3, 1, 2, 2, 2, 1, 32, 32, 1024, 32, 9, 66, 2, 2, 2, 1, 0, 5, 19, 6, 16, 73, 37, 34, 16, 4, 1, 2, 1 };
static const char *const names[] = { "load", "fp_load", "merge_early", "store_early", "fp_store_early", "fp_store_load", "waw_load", "fp_index", "fp_index_load", "mtc1_early", "jr_early", "mult", "dmult", "div", "ddiv", "mult_free", "dmult_free", "hilo_gap", "fadd", "fmul_s", "fmul_d", "fmadd_s", "fmadd_d", "fmul_d_again", "fmov", "fcmp", "fcvt_fix", "fcvt_d", "fcvt_s", "fcvt_s_again", "fcvt_fmt", "fdiv_s", "fdiv_d", "fsqrt_s", "fsqrt_d", "frsqrt_s", "frsqrt_d", "fdiv_free", "fp_odd", "waw", "mtc1", "mfc1", "branch", "likely", "l1_kb", "l1_line", "l2_kb", "l2_line", "l2_hit", "mem", "bus", "dword", "early", "apart", "store_miss", "refill", "evict", "evict_l2", "code_l2", "code_mem", "tlb_pairs", "tlb_miss", "pte", "dtlb", "dtlb_miss", "itlb", "itlb_miss" };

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

#define NAME "r5k"
#define LATENCY(what) 0                                   /* worked out here, in step() */
#include "mips.h"
static void system_call(void) { fprintf(stderr, "r5k: %s: a system call at %08x; only loops can be calculated\n", running, pc); exit(3); }

/* ---- caches, memory, TLB ------------------------------------------------- */

typedef struct { u32 tag; int valid, dirty; s64 used; } line;
static line L1[2][1024], IC[2][1024], L2[1 << 17];
static struct { u32 pair; int valid; } tlb[64];
typedef struct { u32 page; s64 used; } small; static small dtlb[16], itlb[16];
static s64 use, bus_free = -1000000;                     /* from this cycle on the next miss can begin */
static struct { u32 line, first; s64 at, served; } coming = { 0xFFFFFFFF, 0, 0, 0 };     /* the line that came last: its number, the doubleword that was asked for, and when the pipeline went on */
static double c_l1, c_l2, c_tlb, c_code, c_small;
static u32 colours, shift;                                /* -c and -a */

static u32 random_state = 1;
static u32 random_number(void) { return random_state = random_state * 1103515245u + 12345u, random_state >> 8; }

/* The L2 is addressed with physical addresses, and it has one way: two pages that the system
   put on the same place of it push each other's lines out.  Which pages do is different in every
   run of a program.  Here every page gets the next free place when it is used first, so that no two
   collide as long as the program uses less than the L2 holds: that is the best of several runs,
   which is what the measurements keep.  -c SEED puts every page at a random place instead.  */
static u32 frame[1 << 19], frames;
static u32 physical(u32 a)
{
  u32 h = (a >> 12) * 2654435761u + colours * 40503u;
  if (!colours) { u32 *const f = &frame[a >> 12 & 0x7FFFF]; if (!*f) *f = ++frames; return *f << 12 | (a & 4095); }
  h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
  return (h & 0xFFFFF) << 12 | (a & 4095);
}

/* Cycles until the page of address a is translated: nothing if one of the few entries in front
   of the TLB has it, some when the TLB has to be asked, many when the system has to fill it.  */
static s64 cache(line (*l1)[1024], u32 a, int write, int code, s64 c);
#define TABLE 0x7E000000u                                 /* where the system's table of pages is taken to lie */
static s64 translate(u32 a, int code, s64 c)
{
  const int n = (int) (code ? P.itlb : P.dtlb), pairs = (int) P.tlb_pairs; int i, o = 0; s64 cost;
  small *const t = code ? itlb : dtlb;
  for (i = 0; i < n; i++) if (t[i].used && t[i].page == a >> 12) { t[i].used = ++use; return 0; }
  for (i = 1; i < n; i++) if (t[i].used < t[o].used) o = i;
  t[o].page = a >> 12; t[o].used = ++use; c_small++;
  cost = (s64) (code ? P.itlb_miss : P.dtlb_miss);
  for (i = 0; i < pairs; i++) if (tlb[i].valid && tlb[i].pair == a >> 13) return cost;
  o = (int) (random_number() % (u32) pairs);
  for (i = 0; i < pairs; i++) if (!tlb[i].valid) o = i;
  tlb[o].pair = a >> 13; tlb[o].valid = 1; c_tlb++;
  cost += (s64) P.tlb_miss;
  if (P.pte > 0) { const double misses = c_l1, far = c_l2; cost += cache(L1, TABLE + (a >> 13) * (u32) P.pte, 0, 0, c + cost); c_l1 = misses; c_l2 = far; }
  return cost;
}

/* The pipeline goes on in step with the bus.  */
static s64 in_step(s64 c, s64 wait) { const s64 b = (s64) P.bus; return b > 1 && (c + wait) % b ? wait + b - (c + wait) % b : wait; }

/* Cycles the pipeline waits for the line of address a, in cycle c.  */
static s64 cache(line (*l1)[1024], u32 a, int write, int code, s64 c)
{
  const u32 n1 = a / (u32) P.l1_line, sets = (u32) (P.l1_kb * 512 / P.l1_line), s1 = n1 % sets;
  const u32 n2 = physical(a) / (u32) P.l2_line, s2 = n2 % (u32) (P.l2_kb * 1024 / P.l2_line);
  line *x = l1[0][s1].valid && l1[0][s1].tag == n1 ? &l1[0][s1] : l1[1][s1].valid && l1[1][s1].tag == n1 ? &l1[1][s1] : NULL, *y = &L2[s2];
  s64 wait, begin; int dirty;
  if (x) {                                                /* there, but is its doubleword?  The line may still be coming */
    x->used = ++use; x->dirty |= write;
    if (!code && n1 == coming.line && P.dword > 0) {
      /* They come in the order of the R4000: the one asked for, then those whose number differs in bit 0, bit 1, both.  */
      const s64 step = (s64) P.dword, there = coming.at + 1 + step * (s64) ((a / 8 ^ coming.first) & (u32) (P.l1_line / 8 - 1)), on_bus = there - step;
      const s64 complete = coming.at + 1 + step * (s64) (P.l1_line / 8 - 1);
      s64 t = c;
      if (P.early > 0 && c + (s64) P.early <= on_bus && on_bus > coming.at + 1) t = on_bus;     /* it has waited long enough to take it from the bus */
      else if (c < there) t = there;
      if (P.apart > 0 && coming.served && coming.served < complete && t < coming.served + step) {
        t = coming.served + step; t += (t - coming.at - 1) % step ? step - (t - coming.at - 1) % step : 0;    /* the load before it took a step of the bus */
      }
      if (t <= complete) coming.served = t;
      return t - c;
    }
    return 0;
  }
  x = !l1[0][s1].valid ? &l1[0][s1] : !l1[1][s1].valid ? &l1[1][s1] : l1[0][s1].used <= l1[1][s1].used ? &l1[0][s1] : &l1[1][s1];
  if (code) c_code++; else c_l1++;
  begin = c < bus_free ? bus_free : c;                    /* the bus is still busy with the line before */
  wait = begin - c; dirty = x->valid && x->dirty;
  if (dirty) { line *o = &L2[physical(x->tag * (u32) P.l1_line) / (u32) P.l2_line % (u32) (P.l2_kb * 1024 / P.l2_line)]; if (o->valid && o->tag == physical(x->tag * (u32) P.l1_line) / (u32) P.l2_line) o->dirty = 1; }
  if (y->valid && y->tag == n2) wait += (s64) (code ? P.code_l2 : P.l2_hit);
  else {
    if (!code) c_l2++;
    wait += (s64) (code ? P.code_mem : P.mem);
    if (y->valid && y->dirty) wait += (s64) P.evict_l2;
    y->tag = n2; y->valid = 1; y->dirty = 0;
  }
  if (write) wait += (s64) P.store_miss;
  wait = in_step(c, wait);
  x->tag = n1; x->valid = 1; x->dirty = write; x->used = ++use;
  bus_free = c + wait + (s64) (dirty ? P.evict : P.refill);
  if (!code) { coming.line = n1; coming.first = a / 8; coming.at = c + wait; coming.served = 0; }
  return wait;
}

/* ---- the pipeline --------------------------------------------------------- */

static struct { double cycles, instructions, pairs, branches; } T;
static s64 now;                                           /* the cycle in which the last instruction was issued */
static int taken[2];                                      /* that cycle has an instruction of the floating-point ALU; one of the others */
static char loaded[REGS];                                 /* the register was written by a load or from an integer register */
static s64 ready[REGS];                                   /* from which cycle on an instruction that reads the register can be issued */
static s64 fetched; static u32 fetched_pair, fetched_line, fetched_page;   /* when the two instructions at an address can be issued at the earliest */
static s64 target_at, jump_at; static int slot;           /* a jump was issued: its target can be issued from this cycle on; 0: none */
static s64 open_at;                                       /* nothing new is issued in the cycles after `now` and before this one */
static s64 mult_free, alu_free, div_free;                 /* the units that are not ready for a new instruction in every cycle */
static s64 hilo_read = -1000;                             /* when HI or LO was read last */
static int trace;
static const char *why;

/* Does the instruction belong to the floating-point ALU?  Moves between the two kinds of
   registers, loads, stores and branches do not.  */
static int fp_alu(u32 w) { const u32 op = w >> 26; return (op == 17 && (w >> 21 & 31) >= 16) || (op == 19 && (w & 63) >= 32); }

#define WAIT(t, what) { const s64 t_ = (t); if (t_ > c) { c = t_; why = what; } }

static void step(const insn *x)
{
  const u32 w = x->w, op = w >> 26, fn = w & 63, at = x->pc + 4 * shift; const int fp = fp_alu(w), fmt = (int) (w >> 21 & 31), dbl = fmt == 17 || (op == 19 && (fn & 1));
  s64 c, result = 1, wait, code = 0; int i, lo_hi = 0, both = 0; double unit = 0; s64 *free_at = NULL;
  why = "";
  /* fetching: two instructions a cycle, from a multiple of 8 */
  if (slot && !--slot) target_at = jump_at;               /* the instruction behind a jump is done: this is the target */
  if (at >> 3 != fetched_pair || target_at) { fetched = target_at ? target_at : fetched + 1; target_at = 0; fetched_pair = at >> 3; }
  c = taken[fp] || taken[!fp] > 1 ? now + 1 : now;
  WAIT(fetched, "fetch")
  if (at >> 12 != fetched_page) { fetched_page = at >> 12; code = translate(x->pc, 1, c); }
  if (at / (u32) P.l1_line != fetched_line) { fetched_line = at / (u32) P.l1_line; code += cache(IC, at, 0, 1, c + code); }
  if (code) { c += code; why = "code"; }                  /* the line or the page of the code was not there */
  /* the operands */
  for (i = 0; i < 3; i++) if (x->src[i]) {
    s64 r = ready[x->src[i]];
    if (x->kind == STORE && i == (op == 19 ? 2 : 1)) r -= (s64) (x->src[i] >= F ? P.fp_store_early + (loaded[x->src[i]] ? P.fp_store_load : 0) : P.store_early);
    if (x->kind == LOAD && x->merge && i == 1) r -= (s64) P.merge_early;
    if (x->kind == TOFP) r -= (s64) P.mtc1_early;
    if (x->kind == FROMFP && loaded[x->src[i]]) r -= (s64) P.fp_store_load;
    if (x->kind == JUMPREG) r += (s64) P.jr_early;
    if (x->src[i] == FCC && x->kind == BRANCH) r += (s64) P.fcmp - 1;
    WAIT(r, x->src[i] == HI || x->src[i] == LO ? "HI/LO" : x->src[i] >= F ? "fp operand" : "operand")
  }
  /* what it is, and which unit it needs */
  switch (x->kind) {
  case LOAD: result = (s64) (x->dst >= F ? P.fp_load : P.load); break;
  case MULT: lo_hi = 1; free_at = &mult_free;
    result = (s64) (fn == 24 || fn == 25 ? P.mult : fn == 28 || fn == 29 ? P.dmult : fn == 26 || fn == 27 ? P.div : P.ddiv);
    unit = fn == 24 || fn == 25 ? P.mult_free : fn == 28 || fn == 29 ? P.dmult_free : (double) result; break;
  case TOFP: result = (s64) P.mtc1; break;
  case FROMFP: result = (s64) P.mfc1; break;
  default: break;
  }
  if (fp) {
    if (op == 19) { result = (s64) (dbl ? P.fmadd_d : P.fmadd_s); free_at = &alu_free; unit = dbl ? P.fmul_d_again : 1; }
    else if (fn >= 48) { result = 1; free_at = &alu_free; unit = 1; }
    else switch (fn) {
    case 0: case 1: result = (s64) P.fadd; free_at = &alu_free; unit = 1; break;
    case 2: result = (s64) (dbl ? P.fmul_d : P.fmul_s); free_at = &alu_free; unit = dbl ? P.fmul_d_again : 1; break;
    case 3: case 21: result = (s64) (dbl ? P.fdiv_d : P.fdiv_s) + (x->odd ? (s64) P.fp_odd : 0); free_at = &div_free; unit = (double) result - P.fdiv_free; break;
    case 4: result = (s64) (dbl ? P.fsqrt_d : P.fsqrt_s) + (x->odd ? (s64) P.fp_odd : 0); free_at = &div_free; unit = (double) result - P.fdiv_free; break;
    case 22: result = (s64) (dbl ? P.frsqrt_d : P.frsqrt_s) + (x->odd ? (s64) P.fp_odd : 0); free_at = &div_free; unit = (double) result - P.fdiv_free; break;
    case 5: case 6: case 7: result = (s64) P.fmov; free_at = &alu_free; unit = 1; break;
    case 17: case 18: case 19: result = (s64) P.fmov; free_at = &alu_free; unit = 1; both = 1; break;      /* a move on a condition: nothing beside it */
    case 32: result = (s64) (fmt >= 20 ? P.fcvt_s : P.fcvt_fmt); free_at = &alu_free; unit = fmt >= 20 ? P.fcvt_s_again : 1; break;
    case 33: result = (s64) (fmt >= 20 ? P.fcvt_d : P.fcvt_fmt); free_at = &alu_free; unit = 1; break;
    default: result = (s64) P.fcvt_fix; free_at = &alu_free; unit = 1; break;
    }
  }
  if (free_at) WAIT(*free_at, free_at == &mult_free ? "multiplier" : free_at == &div_free ? "divider" : "fp alu")
  if (P.waw > 0 && x->dst >= F && x->dst < FCC) WAIT(ready[x->dst] - (loaded[x->dst] ? (s64) P.waw_load : 0), "the register it writes")
  if (both && (taken[0] || taken[1])) WAIT(now + 1, "alone")
  if (x->kind == MULT) WAIT(hilo_read + (s64) P.hilo_gap, "HI or LO was just read")
  if (c > now && c < open_at) { c = open_at; why = "an indexed load or store"; }
  if (c > now) { taken[0] = taken[1] = 0; now = c; } else if (taken[!fp]) T.pairs++;
  taken[fp]++; if (both) taken[!fp]++;
  if (free_at) *free_at = c + (s64) unit;
  /* memory: while a line or a page is fetched, everything waits */
  wait = 0;
  if (x->kind == LOAD || x->kind == STORE) {
    wait = translate(x->addr, 0, c); wait += cache(L1, x->addr + (u32) x->first, x->kind == STORE, 0, c + wait);
    if (x->bytes > 1 && (x->addr + (u32) x->first) / (u32) P.l1_line != (x->addr + (u32) (x->first + x->bytes - 1)) / (u32) P.l1_line)
      wait += cache(L1, x->addr + (u32) (x->first + x->bytes - 1), x->kind == STORE, 0, c + wait);
    if (wait) { now = c + wait; taken[0] = taken[1] = 2; why = "memory"; }
    if (op == 19 && fn < 32) {                            /* base + index: an instruction of the ALU can still go with it, then a cycle is lost */
      open_at = now + 1 + (s64) P.fp_index;
      if (x->kind == LOAD) result += (s64) P.fp_index_load;
    }
  }
  if (x->dst) { ready[x->dst] = c + wait + result; loaded[x->dst] = x->kind == LOAD || x->kind == TOFP; }
  if (lo_hi) ready[HI] = ready[LO] = c + result;
  if (x->src[0] == HI || x->src[0] == LO) hilo_read = c;
  if (x->kind == BRANCH || x->kind == JUMP || x->kind == JUMPREG) {
    T.branches++;
    if (x->taken) { jump_at = c + (s64) P.branch; slot = 2; }
    else if (x->likely) { now += (s64) P.likely; taken[0] = taken[1] = 2; }       /* the delay slot was fetched and is thrown away */
  }
  T.instructions++;
  if (trace > 0) { trace--; printf("  %08x %08x  cycle %6lld%s  %s\n", x->pc, w, (long long) c, wait ? " +" : "", why); }
}

/* Calls a function.  With `timed` 0 it is only executed.  */
static void run(u32 function, u32 argument, int timed)
{
  insn x; const s64 begin = now;
  memset(R, 0, sizeof R); R[29] = 0x7FF00000; R[31] = STOP; R[4] = argument; R[25] = function; pc = function; npc = pc + 4;
  if (!timed) { while (pc != STOP) execute(&x); return; }
  target_at = now + 1;
  while (pc != STOP) { execute(&x); step(&x); }
  T.cycles += (double) (now - begin);
}

int main(int argc, char **argv)
{
  static const char *const tables[3] = { "micro_kernels", "combo_kernels", "lib_kernels" };
  const char *only = NULL, *file = NULL; int i, t, want = 0, any = 0, part = 0, parts = 1, number = 0, quick = 0, titles = 0, switches = 0;
  static char list[1 << 20]; double call[3], before;
  for (i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "-p") && i + 1 < argc) read_parameters(argv[++i]);
    else if (!strcmp(argv[i], "-s") && i + 1 < argc) { char *e = strchr(argv[++i], '='); if (!e) return 2; *e = 0; set(argv[i], atof(e + 1)); }
    else if (!strcmp(argv[i], "-t") && i + 1 < argc) want = atoi(argv[++i]);
    else if (!strcmp(argv[i], "-c") && i + 1 < argc) colours = (u32) atoi(argv[++i]);
    else if (!strcmp(argv[i], "-a") && i + 1 < argc) shift = (u32) atoi(argv[++i]) & 15;
    else if (!strcmp(argv[i], "-q")) quick = 1;
    else if (!strcmp(argv[i], "-N")) titles = 1;
    else if (!strcmp(argv[i], "-w")) switches = 1;
    else if (!strcmp(argv[i], "-l") && i + 1 < argc) {  /* a file with the names of the loops, one in a line */
      FILE *f = fopen(argv[++i], "r"); size_t n; if (!f) { perror(argv[i]); return 2; }
      list[0] = '\n'; n = fread(list + 1, 1, sizeof list - 3, f); fclose(f); list[n + 1] = '\n'; list[n + 2] = 0;
    }
    else if (!strcmp(argv[i], "-j") && i + 1 < argc) { if (sscanf(argv[++i], "%d/%d", &part, &parts) != 2 || parts < 1) return 2; }
    else if (!file) file = argv[i];
    else only = argv[i];
  }
  if (!file) { fprintf(stderr, "usage: r5k [-p PARAMETERS] [-s key=value]... [-t N] [-j PART/PARTS] [-c SEED] [-a WORDS] [-l FILE] [-q] [-w] [-N] BINARY [part of a loop's name]\n"); return 2; }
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
  call[0] = T.cycles; call[1] = T.instructions; call[2] = T.branches;
  /* the same columns as r10k, so that everything that reads them works; an R5000 predicts nothing and has one way in its L2 */
  if (!quick) printf("# columns: units cycles graduated issued branches mispredicted l1d_misses l2d_misses tlb_misses clock l1i_misses l2_way_wrong to_clean%s\n",
                     switches ? " without_l1 without_l2" : "");
  for (t = 0; t < 3; t++) {
    u32 k = symbol(tables[t]);
    if (k) for (; get(k, 4); k += 32) {
      const char *name = (char *) AT(get(k, 4)); const u32 f = (u32) get(k + 16, 4), n = (u32) get(k + 20, 4);
      if (only && !strstr(name, only)) continue;
      if (list[0]) { char key[256]; snprintf(key, sizeof key, "\n%s\n", name); if (!strstr(list, key)) continue; }
      if (number++ % parts != part) { any = 1; continue; }
      any = 1; running = name;
      memset(frame, 0, sizeof frame); frames = 0; memset(L2, 0, sizeof L2); memset(L1, 0, sizeof L1); memset(IC, 0, sizeof IC);     /* what a loop gets must not depend on the loops before it */
      run((u32) get(k + 8, 4), (u32) get(k + 12, 4), 0);  /* the data */
      if (quick) { run(f, n, 0); continue; }              /* -q: can the loop run at all? */
      if (get(k + 4, 4) <= 8192) for (i = 0; i < 30; i++) run(f, n, 0);            /* the data change from call to call */
      trace = 0;
      for (i = 0, before = -1; i < 4; i++) {              /* caches and TLB warm: until two runs take the same time */
        memset(&T, 0, sizeof T); run(f, n, 1);
        if (fabs(T.cycles - before) <= .0005 * before) break;
        before = T.cycles;
      }
      memset(&T, 0, sizeof T); c_l1 = c_l2 = c_tlb = c_code = c_small = 0; trace = want;
      run(f, n, 1);
      printf("%-34s | %d %.1f %.1f %.1f %.1f 0.0 %.1f %.1f %.1f %.1f %.1f 0.0 0.0", name, (int) get(k + 4, 4), T.cycles - call[0], T.instructions - call[1], T.instructions - call[1],
             T.branches - call[2], c_l1, c_l2, c_tlb, T.cycles - call[0], c_code);
      if (switches) {
        const double warm = T.cycles;
        for (i = 0; i < 2; i++) {
          memset(L1, 0, sizeof L1); memset(IC, 0, sizeof IC);
          if (i) { memset(L2, 0, sizeof L2); memset(tlb, 0, sizeof tlb); memset(dtlb, 0, sizeof dtlb); memset(itlb, 0, sizeof itlb); fetched_page = fetched_line = 0xFFFFFFFF; }
          memset(&T, 0, sizeof T); trace = 0; run(f, n, 1); printf(" %.1f", T.cycles - warm);
        }
      }
      puts("");
      if (want) printf("  %.0f of %.0f instructions were issued beside another one\n", T.pairs, T.instructions);
    }
  }
  if (!any) { fprintf(stderr, "no such loop\n"); return 1; }
  if (quick) printf("%d loops: every instruction is known, every address is a multiple of its size\n", number);
  return 0;
}
