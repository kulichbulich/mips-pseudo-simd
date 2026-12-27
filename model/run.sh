#!/bin/sh
# run.sh -- measures this SGI.  An O2 takes 44 minutes with an R10000 and 15 with an R5000; the
# machine should have nothing else to do.
#
#     sh run.sh
#
# It writes one file, result-*.txt.  On the PC, `python3 model.py add result-*.txt` puts it
# into the database.  The file holds the processor, its clock and caches, the memory size and
# the IRIX version from hinv and uname, but no host name and no address.
#
# Every program runs three times, each time as a new process: the system then puts its pages
# somewhere else, and what depends on that shows as a difference between the runs.  The loops
# that miss the L1 cache run five times more, in runs 4 to 8: the L2 cache is addressed with
# physical addresses, and only some of the runs get pages that do not push each other out.
# A processor without counters (see kmain.c) runs all loops eight times.
cd `dirname $0` || exit 1
MHZ=`hinv -c processor | sed -n 's/.*[^0-9]\([0-9][0-9]*\) MHZ.*/\1/p;s/^\([0-9][0-9]*\) MHZ.*/\1/p' | sed -n 1p`
CPU=`hinv -c processor | sed -n 's/^CPU: MIPS \(R[0-9A-Z]*\).*/\1/p' | sed -n 1p`
BOARD=`hinv -c processor | sed -n 's/.*\(IP[0-9][0-9]*\).*/\1/p' | sed -n 1p`
[ -n "$MHZ" ] || { echo "hinv does not tell the clock rate"; exit 1; }
[ -n "$CPU" ] || CPU=unknown
[ -n "$BOARD" ] || BOARD=unknown
OPTIONS=
case $CPU in
  R12000|R14000|R16000) OPTIONS=-r12k ;;                  # they number some events differently
  R4*) OPTIONS=-mips3 ;;                                  # no MIPS IV: without the loops that need it
esac
OUT=result-$CPU-$MHZ-$BOARD-`date +%Y%m%d-%H%M%S`.txt
{
  echo "# mips-timing 2"
  echo "# cpu: $CPU"; echo "# mhz: $MHZ"; echo "# board: $BOARD"
  echo "# irix: `uname -r` `uname -R | sed 's/.* //'`"
  hinv | egrep 'memory size|cache size|^CPU' | sed 's/^/# hinv: /'
  echo "# date: `date +%Y-%m-%d`"
} > $OUT
for run in 1 2 3 4 5 6 7 8; do
  l2=; [ $run -gt 3 ] && l2=-l2
  for k in kern-*; do
    case $CPU$k in R4*4) continue ;; esac                 # an R4x00 has no MIPS IV
    what=-lib; [ $k = kern-gcc3 ] && what=                # the short loops are the same in all programs
    echo "== $k $l2 $what, run $run of 8, `date +%H:%M:%S`"
    echo "# program: $k `cksum < $k | awk '{print $1}'`" >> $OUT
    echo "# run: $run" >> $OUT
    ./$k $MHZ $OPTIONS $l2 $what >> $OUT || { echo "$k failed"; exit 1; }
  done
done
echo "written: $OUT (`grep -c '|' $OUT` lines)"
