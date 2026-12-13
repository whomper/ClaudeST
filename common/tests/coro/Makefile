# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# atari/coro.h's job (atari/coro.S): make test on the build machine, with
# coro_host.c's stand-in on ucontext (UBSan; ASan doesn't follow a
# switched stack); make test68k the real coro.S, with test_coro.c built
# without a C library (-DCORO_BARE) and regs.S's check of the registers,
# under qemu-m68k as a 68000, a 68030 and a ColdFire V4e (the FireBee's,
# with its FPU: coro_switch's fp2-fp7 edition)
A      := ../../atari
CFLAGS := -O2 -g -Wall -Wextra -I$(A)
B      := build
X      := m68k-linux-gnu-gcc
BARE   := -Os -Wall -Wextra -ffreestanding -fno-builtin -nostdlib -static -fno-pic -fno-pie -no-pie \
          -Wl,--build-id=none -Wl,-z,noexecstack -DCORO_BARE -I$(A)
SRC68  := test_coro.c $(A)/coro.S regs.S

$(B)/test_coro: test_coro.c coro_host.c $(A)/coro.h | $(B)
	cc $(CFLAGS) -fsanitize=undefined -fno-sanitize-recover=undefined -o $@ test_coro.c coro_host.c
$(B)/coro_000: $(SRC68) $(A)/coro.h | $(B)
	$(X) -m68000 $(BARE) -o $@ $(SRC68)
$(B)/coro_030: $(SRC68) $(A)/coro.h | $(B)
	$(X) -m68030 $(BARE) -o $@ $(SRC68)
$(B)/coro_cf: $(SRC68) $(A)/coro.h | $(B)
	$(X) -mcpu=5475 $(BARE) -o $@ $(SRC68)
$(B):
	mkdir -p $@
test: $(B)/test_coro
	./$(B)/test_coro
test68k: $(B)/coro_000 $(B)/coro_030 $(B)/coro_cf
	qemu-m68k -cpu m68000 $(B)/coro_000
	qemu-m68k -cpu m68030 $(B)/coro_030
	qemu-m68k -cpu cfv4e $(B)/coro_cf
clean:
	rm -rf $(B)
.PHONY: test test68k clean
