/* mips.h -- what an instruction does: the half of the simulators that knows no time.

   It holds the memory of the simulated program, loads an IRIX binary (N32) and executes it
   instruction by instruction.  execute() also describes each instruction for the timing part:
   which registers it reads and writes, which bytes of memory, where a jump goes.  r10k.c and
   r5k.c include this file and decide when everything happens.

   The file that includes it defines
     NAME           its own name, for the messages,
     LATENCY(what)  cycles of a load, a multiplication, a division (what: mult_lo, load ...);
                    0 if it works them out by itself from the instruction word.  */
typedef unsigned int u32; typedef unsigned long long u64; typedef long long s64; typedef unsigned char u8;

/* ---- memory of the simulated program ------------------------------------ */

static u8 *M;                                             /* 2 GB of addresses; only what is used takes space */
#define SPACE ((1UL << 31) + 4096)                        /* and a page behind them: a store of a wrong path may begin in the last bytes */
#define AT(a) (M + ((u32) (a) & 0x7FFFFFFF))
static u64 get(u32 a, int n) { u64 v = 0; const u8 *p = AT(a); while (n--) v = v << 8 | *p++; return v; }
/* On a wrongly predicted path nothing may stay changed: what a store overwrites there is kept, and put back.  */
static int spec, halted, unknown;                         /* on that path; it cannot be followed any further; an instruction nobody knows */
static struct { u32 a; u8 old; } undo[4096]; static int undone;
static void put(u32 a, int n, u64 v)
{
  u8 *p = AT(a) + n; int i;
  if (spec) { if (undone + n > 4096) { halted = 1; return; } for (i = 0; i < n; i++) { undo[undone].a = a + (u32) i; undo[undone++].old = *AT(a + (u32) i); } }
  while (n--) { *--p = (u8) v; v >>= 8; }
}
static u32 half(const u8 *p) { return (u32) (p[0] << 8 | p[1]); }
static u32 word(const u8 *p) { return half(p) << 16 | half(p + 2); }

static u8 *elf; static long elf_size;
static void load(const char *file)
{
  FILE *f = fopen(file, "rb"); u32 i, ph;
  if (!f) { perror(file); exit(1); }
  fseek(f, 0, SEEK_END); elf_size = ftell(f); rewind(f); elf = malloc((size_t) elf_size);
  if (fread(elf, 1, (size_t) elf_size, f) != (size_t) elf_size || memcmp(elf, "\177ELF\1\2", 6)) { fprintf(stderr, "%s: not a big-endian 32-bit ELF file\n", file); exit(1); }
  fclose(f);
  for (ph = word(elf + 28), i = 0; i < half(elf + 44); i++, ph += 32)
    if (word(elf + ph) == 1) memcpy(AT(word(elf + ph + 8)), elf + word(elf + ph + 4), word(elf + ph + 16));
}
/* Address of a symbol, or 0; or with a == 0 the name of the function at pc.  */
static u32 symbol(const char *name)
{
  u32 sh = word(elf + 32), n = half(elf + 48), i, j;
  for (i = 0; i < n; i++) {
    const u8 *s = elf + sh + 40 * i;
    if (word(s + 4) != 2 && word(s + 4) != 11) continue;  /* SHT_SYMTAB, SHT_DYNSYM */
    for (j = 0; j < word(s + 20) / 16; j++) {
      const u8 *y = elf + word(s + 16) + 16 * j;
      if (half(y + 14) != 0 && !strcmp(name, (char *) elf + word(elf + sh + 40 * word(s + 24) + 16) + word(y))) return word(y + 4);
    }
  }
  return 0;
}

/* ---- execution ---------------------------------------------------------- */

enum kind { NOP, ALU, SHIFT, BRANCH, JUMP, JUMPREG, MULT, LOAD, STORE, PREFETCH, FADD, FMUL, FDIV, TOFP, FROMFP };
#define HI 32
#define LO 33
#define F 34                                              /* the floating-point registers */
#define FCC 66                                            /* the eight condition bits, and from bit 8 on all the other bits of the FCSR */
#define REGS 67
typedef struct {
  u32 pc, w; enum kind kind;
  int src[3], dst, latency;                               /* 0: none.  MULT writes LO after `latency` and HI one later */
  u32 addr; int first, bytes, merge;                      /* the bytes a load or store touches */
  int taken, likely, conditional; u32 target;             /* branches */
  int guess, bits, wrong, redirect;                       /* the prediction; the two bits it came from; it was wrong; fetching goes on at the target */
  int spec;                                               /* on a wrongly predicted path */
  int hint, madd, long_cvt, fp_cond;                      /* prefetch; fd = fs * ft + fr; cvt.s.w, cvt.s.l; a branch on a comparison */
  int root;                                               /* sqrt, rsqrt: the first so many cycles are in the square-root unit */
  int odd;                                                /* a division or root of or by infinity, or by zero */
  s64 fetched;                                            /* the cycle in which it left the instruction cache */
} insn;

static u64 R[REGS]; static u32 pc, npc;
#define STOP 0x7FFFFFF0u                                  /* the return address of the outermost call */
static double D(int r) { double d; memcpy(&d, &R[F + r], 8); return d; }
static float S(int r) { u32 w = (u32) R[F + r]; float f; memcpy(&f, &w, 4); return f; }
static void setD(int r, double d) { memcpy(&R[F + r], &d, 8); }
static void setS(int r, float f) { u32 w; memcpy(&w, &f, 4); R[F + r] = w; }
static s64 sx(u64 v) { return (s64) (int) (u32) v; }

/* The control register of the floating-point unit, FCSR: its condition bits are bit 23 and
   bits 25 to 31, the rounding mode is in bits 0 and 1.  A program sets the mode with ctc1;
   the C library does so to print a number.  The exception bits are kept, nothing reads them.  */
#define CONDITIONS 0xFE800000u
static u64 from_fcsr(u32 c) { return (c >> 23 & 1) | (c >> 25 & 0x7F) << 1 | (u64) (c & ~CONDITIONS) << 8; }
static u32 to_fcsr(u64 r) { return (u32) (r >> 8) | (u32) (r & 1) << 23 | (u32) (r >> 1 & 0x7F) << 25; }
static const int rounding[4] = { FE_TONEAREST, FE_TOWARDZERO, FE_UPWARD, FE_DOWNWARD };

/* A halfword, word or doubleword at an address that is no multiple of its size:
   the real processor ends the program there (address error).  */
static const char *running = "";                         /* the loop, for the messages */
static void aligned(const insn *x)
{
  if (x->bytes < 2 || !(x->addr & (u32) (x->bytes - 1))) return;
  if (spec) { unknown = 1; return; }
  fprintf(stderr, NAME ": %s: the instruction at %08x reads or writes %d bytes at %08x, an address error on the real machine\n", running, x->pc, x->bytes, x->addr); exit(3);
}
static void system_call(void); static int program;       /* irix.c; -x: a whole program runs */
static void bad(u32 at, u32 w) { if (spec) { unknown = 1; return; } fprintf(stderr, NAME ": %s: instruction %08x at %08x is not known\n", running, w, at); exit(3); }

/* Executes one instruction and describes it for the timing part.  */
static void execute(insn *x)
{
  const u32 w = word(AT(pc)), op = w >> 26, fn = w & 63; const int rs = w >> 21 & 31, rt = w >> 16 & 31, rd = w >> 11 & 31, sa = w >> 6 & 31;
  const s64 imm = (short) w; const u64 a = R[rs], b = R[rt]; u64 v = 0; int d = -1, jump = 0; u32 target = pc + 4 + ((u32) imm << 2);
  memset(x, 0, sizeof *x); x->pc = pc; x->w = w; x->kind = ALU; x->latency = 1; x->src[0] = rs; x->src[1] = rt;
#define BR(cond) { x->kind = BRANCH; x->conditional = 1; x->taken = (cond); jump = x->taken; }
#define MEM(k, n) { x->kind = k; x->addr = (u32) (a + imm); x->first = 0; x->bytes = n; aligned(x); }
  switch (op) {
  case 0: d = rd;
    switch (fn) {
    case 0: v = (u64) sx(b << sa); x->kind = w ? SHIFT : NOP; break;                case 2: v = (u64) sx((u32) b >> sa); x->kind = SHIFT; break;
    case 3: v = (u64) (s64) ((int) b >> sa); x->kind = SHIFT; break;                case 4: v = (u64) sx(b << (a & 31)); x->kind = SHIFT; break;
    case 6: v = (u64) sx((u32) b >> (a & 31)); x->kind = SHIFT; break;              case 7: v = (u64) (s64) ((int) b >> (a & 31)); x->kind = SHIFT; break;
    case 1: v = ((R[FCC] >> (rt >> 2)) & 1) == (u64) (rt & 1) ? a : R[rd]; x->kind = SHIFT; x->src[1] = FCC; x->src[2] = rd; break;     /* movf, movt */
    case 8: case 9: x->kind = JUMPREG; x->taken = jump = 1; target = (u32) a; if (fn == 9) v = pc + 8; else d = -1; break;
    case 10: if (b == 0) v = a; else v = R[rd]; x->kind = SHIFT; x->src[2] = rd; break;                           /* movz */
    case 11: if (b != 0) v = a; else v = R[rd]; x->kind = SHIFT; x->src[2] = rd; break;                           /* movn */
    case 15: x->kind = NOP; d = -1; break;                                                                        /* sync */
    case 12: if (spec || !program) { bad(pc, w); return; } x->kind = NOP; system_call(); x->src[0] = x->src[1] = 0; d = -1; break;
    case 13: if (spec) { unknown = 1; return; } fprintf(stderr, NAME ": the program gave up: break at %08x\n", pc); exit(3);
    case 16: v = R[HI]; x->src[0] = HI; x->src[1] = 0; break;                       case 18: v = R[LO]; x->src[0] = LO; x->src[1] = 0; break;
    case 17: v = a; d = HI; x->src[1] = 0; break;                                   case 19: v = a; d = LO; x->src[1] = 0; break;
    case 20: v = b << (a & 63); x->kind = SHIFT; break; case 22: v = b >> (a & 63); x->kind = SHIFT; break; case 23: v = (u64) ((s64) b >> (a & 63)); x->kind = SHIFT; break;
    case 24: { s64 p = (s64) (int) a * (int) b; R[LO] = (u64) sx((u64) p); R[HI] = (u64) sx((u64) p >> 32); x->kind = MULT; x->latency = LATENCY(mult_lo); d = -1; break; }
    case 25: { u64 p = (u64) (u32) a * (u32) b; R[LO] = (u64) sx(p); R[HI] = (u64) sx(p >> 32); x->kind = MULT; x->latency = LATENCY(multu_lo); d = -1; break; }
    case 26: if ((int) b) { R[LO] = (u64) (s64) ((s64) (int) a / (int) b); R[HI] = (u64) (s64) ((s64) (int) a % (int) b); } x->kind = MULT; x->latency = LATENCY(div_lo); d = -1; break;
    case 27: if ((u32) b) { R[LO] = (u64) sx((u32) a / (u32) b); R[HI] = (u64) sx((u32) a % (u32) b); } x->kind = MULT; x->latency = LATENCY(div_lo); d = -1; break;
    case 28: { __int128 p = (__int128) (s64) a * (s64) b; R[LO] = (u64) p; R[HI] = (u64) (p >> 64); x->kind = MULT; x->latency = LATENCY(dmult_lo); d = -1; break; }
    case 29: { unsigned __int128 p = (unsigned __int128) a * b; R[LO] = (u64) p; R[HI] = (u64) (p >> 64); x->kind = MULT; x->latency = LATENCY(dmultu_lo); d = -1; break; }
    case 30: if (b) { R[LO] = (u64) ((s64) a / (s64) b); R[HI] = (u64) ((s64) a % (s64) b); } x->kind = MULT; x->latency = LATENCY(ddiv_lo); d = -1; break;
    case 31: if (b) { R[LO] = a / b; R[HI] = a % b; } x->kind = MULT; x->latency = LATENCY(ddiv_lo); d = -1; break;
    case 32: case 33: v = (u64) sx(a + b); break;  case 34: case 35: v = (u64) sx(a - b); break;
    case 36: v = a & b; break; case 37: v = a | b; break; case 38: v = a ^ b; break; case 39: v = ~(a | b); break;
    case 42: v = (s64) a < (s64) b; break; case 43: v = a < b; break;
    case 44: case 45: v = a + b; break; case 46: case 47: v = a - b; break;
    case 48: case 49: case 50: case 51: case 52: case 54: d = -1; break;            /* traps, never taken here */
    case 56: v = b << sa; x->kind = SHIFT; break; case 58: v = b >> sa; x->kind = SHIFT; break; case 59: v = (u64) ((s64) b >> sa); x->kind = SHIFT; break;
    case 60: v = b << (sa + 32); x->kind = SHIFT; break; case 62: v = b >> (sa + 32); x->kind = SHIFT; break; case 63: v = (u64) ((s64) b >> (sa + 32)); x->kind = SHIFT; break;
    default: bad(pc, w);
    }
    break;
  case 1: x->src[1] = 0;
    switch (rt) {
    case 0: BR((s64) a < 0) break; case 1: BR((s64) a >= 0) break; case 2: BR((s64) a < 0) x->likely = 1; break; case 3: BR((s64) a >= 0) x->likely = 1; break;
    case 16: BR((s64) a < 0) d = 31; v = pc + 8; break;                             case 18: BR((s64) a < 0) x->likely = 1; d = 31; v = pc + 8; break;
    case 17: x->conditional = rs != 0; x->kind = rs ? BRANCH : JUMP; x->taken = jump = (s64) a >= 0; d = 31; v = pc + 8; break;
    case 19: BR((s64) a >= 0) x->likely = 1; d = 31; v = pc + 8; break;
    case 8: case 9: case 10: case 11: case 12: case 14: break;                      /* traps, never taken here */
    default: bad(pc, w);
    }
    break;
  case 2: case 3: x->kind = JUMP; x->src[0] = x->src[1] = 0; x->taken = jump = 1; target = ((pc + 4) & 0xF0000000) | (w & 0x3FFFFFF) << 2; if (op == 3) { d = 31; v = pc + 8; } break;
  case 4: if (rs == rt) { x->kind = JUMP; x->src[0] = x->src[1] = 0; x->taken = jump = 1; break; }         /* b: no prediction is needed */
    BR(a == b) break;
  case 5: BR(a != b) break; case 6: BR((s64) a <= 0) break; case 7: BR((s64) a > 0) break;
  case 20: BR(a == b) x->likely = 1; break; case 21: BR(a != b) x->likely = 1; break; case 22: BR((s64) a <= 0) x->likely = 1; break; case 23: BR((s64) a > 0) x->likely = 1; break;
  case 8: case 9: v = (u64) sx(a + (u64) imm); d = rt; x->src[1] = 0; break;        case 10: v = (s64) a < imm; d = rt; x->src[1] = 0; break;
  case 11: v = a < (u64) imm; d = rt; x->src[1] = 0; break;                         case 12: v = a & (w & 0xFFFF); d = rt; x->src[1] = 0; break;
  case 13: v = a | (w & 0xFFFF); d = rt; x->src[1] = 0; break;                      case 14: v = a ^ (w & 0xFFFF); d = rt; x->src[1] = 0; break;
  case 15: v = (u64) sx((u64) (w & 0xFFFF) << 16); d = rt; x->src[0] = x->src[1] = 0; x->kind = SHIFT; break;     /* lui: ALU1 */
  case 24: case 25: v = a + (u64) imm; d = rt; x->src[1] = 0; break;
#define LD(n, value) MEM(LOAD, n) x->src[1] = 0; x->latency = LATENCY(load); d = rt; v = (u64) (value); break;
  case 32: LD(1, (s64) (signed char) get(x->addr, 1)) case 33: LD(2, (s64) (short) get(x->addr, 2)) case 35: LD(4, sx(get(x->addr, 4))) case 36: LD(1, get(x->addr, 1))
  case 37: LD(2, get(x->addr, 2)) case 39: LD(4, get(x->addr, 4)) case 55: LD(8, get(x->addr, 8)) case 48: LD(4, sx(get(x->addr, 4))) case 52: LD(8, get(x->addr, 8))
  case 26: case 27: case 34: case 38: {                                             /* ldl, ldr, lwl, lwr: part of the register stays */
    const int size = op == 26 || op == 27 ? 8 : 4, left = op == 26 || op == 34; int o; u32 base;
    MEM(LOAD, 0) base = x->addr & ~(u32) (size - 1); o = (int) (x->addr - base); x->merge = 1; x->latency = LATENCY(merge_load); d = rt;
    { const u64 m = get(base, size), all = size == 8 ? ~0ULL : 0xFFFFFFFFULL; const int s = left ? 8 * o : 8 * (size - 1 - o);
      const u64 keep = left ? (s ? all >> (8 * size - s) : 0) : (s ? ~(all >> s) & all : 0);
      v = ((left ? m << s : m >> s) & all & ~keep) | (b & keep); if (size == 4) v = (u64) sx(v); }
    x->addr = base; x->first = left ? o : 0; x->bytes = left ? size - o : o + 1; break; }
#define ST(n) MEM(STORE, n) put(x->addr, n, b); break;
  case 40: ST(1) case 41: ST(2) case 43: ST(4) case 63: ST(8)
  case 42: case 44: case 45: case 46: {                                             /* swl, sdl, sdr, swr */
    const int size = op == 44 || op == 45 ? 8 : 4, left = op == 44 || op == 42; int o, i; u32 base;
    MEM(STORE, 0) base = x->addr & ~(u32) (size - 1); o = (int) (x->addr - base);
    if (left) for (i = o; i < size; i++) put(base + (u32) i, 1, b >> 8 * (size - 1 - (i - o))); else for (i = 0; i <= o; i++) put(base + (u32) i, 1, b >> 8 * (o - i));
    x->addr = base; x->first = left ? o : 0; x->bytes = left ? size - o : o + 1; break; }
  case 51: MEM(PREFETCH, 1) x->src[1] = 0; x->hint = rt; break;
  case 47: x->kind = NOP; x->src[0] = x->src[1] = 0; break;                         /* cache */
  case 56: MEM(STORE, 4) put(x->addr, 4, b); d = rt; v = 1; break;                  /* sc, scd: alone here, so they succeed */
  case 60: MEM(STORE, 8) put(x->addr, 8, b); d = rt; v = 1; break;
#define FL(n) MEM(LOAD, n) x->src[1] = 0; x->latency = LATENCY(fp_load); d = F + rt; v = get(x->addr, n); break;
  case 49: FL(4) case 53: FL(8)
#define FS(n) MEM(STORE, n) x->src[1] = F + rt; put(x->addr, n, R[F + rt]); break;
  case 57: FS(4) case 61: FS(8)
  case 19:                                                                          /* MIPS IV: indexed loads and stores, madd */
    if (fn <= 15) {
      if (fn == 15) { MEM(PREFETCH, 1) x->addr = (u32) (a + b); x->hint = rd; break; }
      x->kind = fn & 8 ? STORE : LOAD; x->addr = (u32) (a + b); x->first = 0; x->bytes = fn & 1 ? 8 : 4; aligned(x);
      if (fn & 8) { x->src[2] = F + rd; put(x->addr, x->bytes, R[F + rd]); } else { d = F + sa; x->latency = LATENCY(fp_load); v = get(x->addr, x->bytes); }
    } else {                                                                        /* fd = fs * ft +- fr, rounded twice */
      const int neg = fn >= 48, sub = fn & 8, dbl = fn & 1, mode = (int) (R[FCC] >> 8) & 3;
      x->kind = FADD; x->latency = 4; x->madd = 1; x->src[0] = F + rs; x->src[1] = F + rt; x->src[2] = F + rd;
      if (mode) fesetround(rounding[mode]);
      if (dbl) { double m = D(rd) * D(rt); m = sub ? m - D(rs) : m + D(rs); setD(sa, neg ? -m : m); } else { float m = S(rd) * S(rt); m = sub ? m - S(rs) : m + S(rs); setS(sa, neg ? -m : m); }
      if (mode) fesetround(FE_TONEAREST);
      d = F + sa; v = R[F + sa];
    }
    break;
  case 17:
    x->src[0] = x->src[1] = 0;
    if (rs == 0 || rs == 1) { x->kind = FROMFP; x->latency = 2; x->src[0] = F + rd; d = rt; v = rs ? R[F + rd] : (u64) sx(R[F + rd]); }
    else if (rs == 4 || rs == 5) { x->kind = TOFP; x->latency = 3; x->src[0] = rt; d = F + rd; v = rs == 5 ? b : (u32) b; }
    else if (rs == 2) { x->kind = FROMFP; x->latency = 2; x->src[0] = FCC; d = rt; v = rd == 31 ? (u64) sx(to_fcsr(R[FCC])) : 0; }     /* cfc1 */
    else if (rs == 6) { x->kind = TOFP; x->latency = 3; x->src[0] = rt; d = FCC; v = rd == 31 ? from_fcsr((u32) b) : R[FCC]; }           /* ctc1 */
    else if (rs == 8) { x->src[0] = FCC; BR(((R[FCC] >> (rt >> 2)) & 1) == (u32) (rt & 1)) x->likely = rt >> 1 & 1; x->fp_cond = 1; }
    else if (rs == 16 || rs == 17 || rs == 20 || rs == 21) {
      const int dbl = rs == 17, fs = rd, ft = rt, fd = sa, mode = (int) (R[FCC] >> 8) & 3; double p = 0, q = 0;
      if (mode) fesetround(rounding[mode]);                 /* the PC's own unit rounds as the program asked, until this instruction is done */
      if (rs == 16) { p = S(fs); q = S(ft); } else if (dbl) { p = D(fs); q = D(ft); } else p = rs == 20 ? (double) (int) R[F + fs] : (double) (s64) R[F + fs];
      x->kind = FADD; x->latency = 2; x->src[0] = F + fs; x->src[1] = F + ft; d = F + fd;
#define EASY(number) ((number) == 0 || !isfinite(number))    /* nothing to divide or to take the root of: ready after 10 cycles */
#define RESULT(value) { if (dbl) setD(fd, value); else setS(fd, (float) (value)); v = R[F + fd]; }
      if (fn >= 48) { const int un = p != p || q != q; const u64 c = (u64) ((fn & 1 && un) || (fn & 2 && p == q) || (fn & 4 && p < q)); d = FCC; v = (R[FCC] & ~(1ULL << (sa >> 2))) | c << (sa >> 2); }
      else switch (fn) {
      case 0: RESULT(p + q) break; case 1: RESULT(p - q) break; case 2: RESULT(p * q) x->kind = FMUL; break;
      case 3: RESULT(p / q) x->kind = FDIV; x->odd = !isfinite(p) || !isfinite(q) || q == 0; x->latency = EASY(p) || EASY(q) ? 10 : dbl ? 19 : 12; break;
      case 4: RESULT(sqrt(p)) x->kind = FDIV; x->odd = !isfinite(p); x->latency = x->root = EASY(p) ? 10 : dbl ? 33 : 18; x->src[1] = 0; break;
      case 5: RESULT(fabs(p)) x->src[1] = 0; break; case 6: v = R[F + fs]; x->kind = FMUL; x->src[1] = 0; break; case 7: RESULT(-p) x->src[1] = 0; break;
      case 8: case 9: case 10: case 11: case 12: case 13: case 14: case 15: {                                     /* round, trunc, ceil, floor to .l and .w */
        const double r = (fn & 3) == 0 ? nearbyint(p) : (fn & 3) == 1 ? trunc(p) : (fn & 3) == 2 ? ceil(p) : floor(p);
        v = (u64) (s64) r; if (fn & 4) v = (u32) v; x->src[1] = 0; break; }
      case 17: v = ((R[FCC] >> (rt >> 2)) & 1) == (u64) (rt & 1) ? R[F + fs] : R[F + fd]; x->kind = FMUL; x->src[1] = FCC; x->src[2] = F + fd; break;    /* movf, movt */
      case 18: v = R[rt] == 0 ? R[F + fs] : R[F + fd]; x->kind = FMUL; x->src[1] = rt; x->src[2] = F + fd; break;                                        /* movz */
      case 19: v = R[rt] != 0 ? R[F + fs] : R[F + fd]; x->kind = FMUL; x->src[1] = rt; x->src[2] = F + fd; break;                                        /* movn */
      case 21: RESULT(1 / p) x->kind = FDIV; x->odd = !isfinite(p) || p == 0; x->latency = EASY(p) ? 10 : dbl ? 19 : 12; x->src[1] = 0; break;                                          /* recip */
      case 22: RESULT(1 / sqrt(p)) x->kind = FDIV; x->odd = !isfinite(p) || p == 0; x->latency = EASY(p) ? 20 : dbl ? 52 : 30; x->root = EASY(p) ? 10 : dbl ? 33 : 18; x->src[1] = 0; break;    /* rsqrt */
      case 32: { const float f = (float) p; setS(fd, f); v = R[F + fd]; x->src[1] = 0; if (rs >= 20) { x->latency = 4; x->long_cvt = 1; } break; }
      case 33: setD(fd, p); v = R[F + fd]; x->src[1] = 0; break;
      case 36: v = (u32) (int) nearbyint(p); x->src[1] = 0; break; case 37: v = (u64) (s64) nearbyint(p); x->src[1] = 0; break;
      default: bad(pc, w);
      }
      if (mode) fesetround(FE_TONEAREST);
    } else bad(pc, w);
    break;
  default: bad(pc, w);
  }
  x->target = target;
  if (d > 0) { R[d] = v; x->dst = d; }
  if (x->likely && !x->taken) { pc = npc + 4; npc = pc + 4; return; }               /* the delay slot is left out */
  pc = npc; npc = jump ? target : npc + 4;
}
