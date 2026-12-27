/* no_loops.c -- empty tables for programs that have only some of the loops:
   the routines of the library (MIPSpro), or, with NO_LIB, only a file of loops (model.py try) */
#include "kern.h"
#ifdef NO_LIB
const kernel combo_kernels[] = { { 0, 0, 0, 0, 0, 0, 0, 0 } }, lib_kernels[] = { { 0, 0, 0, 0, 0, 0, 0, 0 } };
#else
const kernel micro_kernels[] = { { 0, 0, 0, 0, 0, 0, 0, 0 } }, combo_kernels[] = { { 0, 0, 0, 0, 0, 0, 0, 0 } };
#endif
