# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# TLS.OVL's loader (src/ovl.c) on the build machine: the real
# tlsovl/build/tls.ovl relocated, and fixup tables made by hand, good and
# damaged. make test (builds TLS.OVL first)
B      := build
CFLAGS := -O1 -g -Wall -Wextra -Istub -I../../src -fsanitize=address,undefined

$(B)/test_ovl: test_ovl.c ../../src/ovl.c ../../src/ovl.h stub/plat.h | $(B)
	cc $(CFLAGS) -o $@ test_ovl.c ../../src/ovl.c
# the same with the program's own allocator (ovl_load_tail_pf's pf_ovl_alloc)
$(B)/test_ovl_pf: test_ovl.c ../../src/ovl.c ../../src/ovl.h stub/plat.h | $(B)
	cc $(CFLAGS) -DTEST_PF -o $@ test_ovl.c ../../src/ovl.c
# the m68k test (imp68k/): an overlay mkovl.py makes from imp68k/ovl.c (a
# 68020's, linked as tlsovl/ovl.ld links TLS.OVL, its imports left
# undefined), loaded and called by imp68k/run.c under qemu-m68k
M68KCC ?= m68k-linux-gnu-gcc
$(B)/imp.elf: imp68k/ovl.c ../../tlsovl/ovl.ld | $(B)
	$(M68KCC) -m68020 -O1 -ffreestanding -fno-pic -fno-pie -nostdlib -static -no-pie -Wl,--emit-relocs \
	  -Wl,-T,../../tlsovl/ovl.ld -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments \
	  -Wl,--unresolved-symbols=ignore-all -Wl,-e,0 -o $@ imp68k/ovl.c
$(B)/imp.ovl $(B)/imports.c &: $(B)/imp.elf ../../tools/mkovl.py
	python3 ../../tools/mkovl.py --tag TSTI --list tst_imports --program RUN $(B)/imp.elf $(B)/imp.ovl $(B)/imports.c
$(B)/run68k: imp68k/run.c $(B)/imports.c ../../src/ovl.c ../../src/ovl.h stub/plat.h
	$(M68KCC) -m68020 -O1 -static -Istub -I../../src -o $@ imp68k/run.c $(B)/imports.c ../../src/ovl.c
$(B):
	mkdir -p $@
test: $(B)/test_ovl $(B)/test_ovl_pf
	$(MAKE) -C ../../tlsovl
	./$(B)/test_ovl ../../tlsovl/build/tls.ovl
	./$(B)/test_ovl_pf ../../tlsovl/build/tls.ovl
	@if command -v qemu-m68k >/dev/null && command -v $(M68KCC) >/dev/null; then \
	  $(MAKE) $(B)/run68k && qemu-m68k ./$(B)/run68k $(B)/imp.ovl; \
	else echo "imp68k: SKIPPED (no qemu-m68k or $(M68KCC))"; fi
clean:
	rm -rf $(B)
.PHONY: test clean
