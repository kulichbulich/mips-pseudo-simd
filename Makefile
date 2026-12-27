# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Milan Malich
# mips-pseudo-simd -- libraries and programs for the PC (tests) and for IRIX.
#
#   make            library, test and examples for this machine, in build/host
#   make check      run them here, and check the pictures in the document
#   make mips3      IRIX N32, MIPS III (R4000, R4400 and everything newer), in build/mips3
#   make mips4      IRIX N32, MIPS IV (R5000, R8000, R10000 and newer), in build/mips4
#   make irix       both
#   make guard      did a change of model/r10k.c or r5k.c make the timing models worse?
#   make pdf        doc/pseudo-simd.pdf from doc/pseudo-simd.md (needs pandoc and google-chrome)
#   make clean
#
# TOOL is the installed cross toolchain; `make irix TOOL=/opt/irix-gcc-16.2.0-n32`.

TOOL    ?= $(abspath ../SGI_Toolchain/tmp/install/irix-gcc-16.2.0-n32)
TRIPLET ?= mips-sgi-irix6n32

CC       ?= cc
CFLAGS   ?= -O2 -g -Wall -Wextra
IRIX_CC  ?= $(TOOL)/bin/$(TRIPLET)-gcc
IRIX_AR  ?= $(TOOL)/bin/$(TRIPLET)-ar
# With -march=mips3 these are the flags the operations were counted and timed with.
IRIX_CFLAGS ?= -mtune=r5000 -O2 -fno-schedule-insns -mno-shared -Wall -Wextra

EXAMPLES = registers forms own_loop pixels sprite decoder bits audio texture transform
PROGRAMS = test bench $(EXAMPLES)

host: $(addprefix build/host/,$(PROGRAMS))
mips3: $(addprefix build/mips3/,$(PROGRAMS)) build/mips3/run-all.sh
mips4: $(addprefix build/mips4/,$(PROGRAMS)) build/mips4/run-all.sh
irix: mips3 mips4

check: host
	build/host/test 200000
	@for e in $(EXAMPLES); do echo "== $$e"; build/host/$$e || exit 1; done
	python3 -B doc/pseudo-simd/traces.py --check

guard:
	python3 -B model/model.py guard

# $(1) directory under build, $(2) compiler with its flags, $(3) ar,
# $(4) the routine in assembler, which only the IRIX libraries have
# (-KPIC marks its object the way the compiler marks the others)
comma := ,
define rules
build/$(1)/libpseudosimd.a: src/pseudo_simd.c src/prefetch.c $(4) src/pseudo_simd.h src/version.h Makefile
	@mkdir -p build/$(1)
	$(2) -Isrc -c src/pseudo_simd.c -o build/$(1)/pseudo_simd.o
	$(2) -Isrc -c src/prefetch.c -o build/$(1)/prefetch.o
	$(if $(4),$(2) -Wa$(comma)-KPIC -c $(4) -o build/$(1)/will_write.o)
	rm -f $$@
	$(3) rcs $$@ build/$(1)/pseudo_simd.o build/$(1)/prefetch.o $(if $(4),build/$(1)/will_write.o)
build/$(1)/%: test/%.c build/$(1)/libpseudosimd.a
	$(2) -Isrc $$< build/$(1)/libpseudosimd.a -o $$@
build/$(1)/%: bench/%.c build/$(1)/libpseudosimd.a
	$(2) -Isrc $$< build/$(1)/libpseudosimd.a -o $$@
build/$(1)/%: examples/%.c build/$(1)/libpseudosimd.a
	$(2) -Isrc $$< build/$(1)/libpseudosimd.a -o $$@
endef
$(eval $(call rules,host,$(CC) $(CFLAGS),$(AR),))
$(eval $(call rules,mips3,$(IRIX_CC) -march=mips3 $(IRIX_CFLAGS),$(IRIX_AR),src/will_write.s))
$(eval $(call rules,mips4,$(IRIX_CC) -march=mips4 $(IRIX_CFLAGS),$(IRIX_AR),src/will_write.s))

pdf:
	sh doc/pseudo-simd/make-pdf.sh

# What to run on the SGI: copy build/mips3 or build/mips4 there and `sh run-all.sh`.
build/mips3/run-all.sh build/mips4/run-all.sh: Makefile
	@mkdir -p $(@D)
	@{ echo '#!/bin/sh'; echo 'cd `dirname $$0` || exit 1'; echo 'fail=0'; \
	   echo './test $${1:-200000} || fail=1'; \
	   echo 'for e in $(EXAMPLES); do echo "== $$e"; ./$$e || fail=1; done'; \
	   echo '[ $$fail = 0 ] && echo "ALL RIGHT" || echo "SOMETHING FAILED"'; echo 'exit $$fail'; } > $@
	@chmod +x $@

clean:
	rm -rf build

.PHONY: host mips3 mips4 irix check pdf clean guard
