#!/bin/sh
# build.sh -- the kern-* programs for IRIX and the simulators for this machine, in ../build/model
TOOL=${TOOL:-../../SGI_Toolchain/tmp/install/irix-gcc-16.2.0-n32}; W=../build/model
cd `dirname $0` && mkdir -p $W || exit 1
${CC:-cc} -O2 -frounding-math -Wall -Wextra -Wno-missing-field-initializers -o $W/r10k r10k.c -lm || exit 1
${CC:-cc} -O2 -frounding-math -Wall -Wextra -Wno-missing-field-initializers -o $W/r5k r5k.c -lm || exit 1
python3 -B combos.py > combos.loops && python3 -B combos.py 120 3 check > check.loops || exit 1
python3 -B combos.py 120 11 walk moving > walk.loops && python3 -B combos.py 120 13 proof moving > proof.loops || exit 1
python3 -B combos.py 120 17 float float > float.loops && python3 -B combos.py 120 19 fresh float > fresh.loops && python3 -B bank.py > bank.loops || exit 1
python3 -B loops.py micro micro.loops rules.loops more.loops bank.loops > $W/micro.s && python3 -B loops.py combo combos.loops check.loops walk.loops proof.loops float.loops fresh.loops > $W/combo.s || exit 1
# kmain.c comes last, and its main stays where it is written (-fno-reorder-functions; GCC would put
# it in front of everything): a change of the measuring program then leaves every loop at its address.
for m in 3 4; do
  O="-march=mips$m -mtune=r5000 -O2 -fno-schedule-insns -mno-shared -fno-builtin -fno-tree-loop-distribute-patterns -Wall -Wextra -I../src -I."
  $TOOL/bin/mips-sgi-irix6n32-gcc $O -fno-reorder-functions -c kmain.c -o $W/kmain$m.o || exit 1
  # The two assembly files get objects with a name: the linker writes the name of such an object into
  # the symbol table, and that of a temporary file is another one in every build.
  for a in micro combo; do $TOOL/bin/mips-sgi-irix6n32-gcc $O -c $W/$a.s -o $W/$a$m.o || exit 1; done
  $TOOL/bin/mips-sgi-irix6n32-gcc $O kern_lib.c ../src/pseudo_simd.c $W/micro$m.o $W/combo$m.o $W/kmain$m.o -o $W/kern-gcc$m || exit 1
  # A loop the real machine cannot run (unknown instruction, address error) would end the whole measurement there.
  $W/r10k -q $W/kern-gcc$m && $W/r5k -q $W/kern-gcc$m || exit 1
done
