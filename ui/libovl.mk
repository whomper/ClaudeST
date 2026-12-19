# libovl.mk - an app's rules for its Library overlay (libovl.h), included by its
# Makefile (from EMail's EMAILLIB.OVL, decided 19 Dec 2026). The app sets
#
#   LIBOVL_NAME  the overlay's file: emaillib.ovl   LIBOVL_TAG  mkovl.py's tag: EMLB
#   LIBOVL_PRG   the program's name: EMAIL.PRG      LIBOVL_LIST its C list's name: lib_imports
#   LIBOVL_INC   include directories of a libc without libgcc's divides (assert.h)
#
# after CC, CFLAGS, HDRS and OBJDIR, and gets $(OBJDIR)/libimp.c (linked into the
# program: the imports, in the order mkovl.py wrote them), binary/$(LIBOVL_NAME) and
# binary/firebee/$(LIBOVL_NAME). The sources are common's: libplace.c, ftp.c, repo.c,
# coro.S, libovl_head.c, ovl_arith.c (the 68000's multiply and divide; no libgcc: its
# __divsi3 calls bsr.l, a 68020 instruction) and libovl.ld.
LDIR    := $(OBJDIR)/libovl
LOBJ    := head libplace ftp repo arith coro_s
LPLDFLAGS := -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,-T,common/ui/libovl.ld -Wl,--gc-sections \
	   -Wl,--unresolved-symbols=ignore-all -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments
$(LDIR) $(LDIR)-cf:
	mkdir -p $@
$(LDIR)/head.o: common/ui/libovl_head.c common/ui/libovl.h $(HDRS) | $(LDIR)
	$(CC) $(CFLAGS) $(LIBOVL_INC) -c -o $@ $<
$(LDIR)/arith.o: common/ui/ovl_arith.c | $(LDIR)
	$(CC) $(CFLAGS) -c -o $@ $<
$(LDIR)/coro_s.o: common/atari/coro.S | $(LDIR)
	$(CC) -m68000 -c -o $@ $<
$(LDIR)/libplace.o: common/ui/libplace.c $(HDRS) | $(LDIR)
	$(CC) $(CFLAGS) $(LIBOVL_INC) -c -o $@ $<
$(LDIR)/%.o: common/src/%.c $(HDRS) | $(LDIR)
	$(CC) $(CFLAGS) $(LIBOVL_INC) -c -o $@ $<
$(LDIR)/libovl.elf: $(addprefix $(LDIR)/,$(addsuffix .o,$(LOBJ))) common/ui/libovl.ld
	$(CC) -m68000 $(LPLDFLAGS) -o $@ $(addprefix $(LDIR)/,$(addsuffix .o,$(LOBJ)))
# the FireBee's: -mcpu=5475 (the ColdFire has its own multiply and divide)
LCCF    := $(subst -m68000,-mcpu=5475,$(CFLAGS)) $(LIBOVL_INC)
LCOBJ   := head libplace ftp repo coro_s
$(LDIR)-cf/head.o: common/ui/libovl_head.c common/ui/libovl.h $(HDRS) | $(LDIR)-cf
	$(CC) $(LCCF) -c -o $@ $<
$(LDIR)-cf/libplace.o: common/ui/libplace.c $(HDRS) | $(LDIR)-cf
	$(CC) $(LCCF) -c -o $@ $<
$(LDIR)-cf/coro_s.o: common/atari/coro.S | $(LDIR)-cf
	$(CC) -mcpu=5475 -c -o $@ $<
$(LDIR)-cf/%.o: common/src/%.c $(HDRS) | $(LDIR)-cf
	$(CC) $(LCCF) -c -o $@ $<
$(LDIR)-cf/libovl.elf: $(addprefix $(LDIR)-cf/,$(addsuffix .o,$(LCOBJ))) common/ui/libovl.ld
	$(CC) -mcpu=5475 $(LPLDFLAGS) -o $@ $(addprefix $(LDIR)-cf/,$(addsuffix .o,$(LCOBJ)))
$(OBJDIR)/libimp.c binary/$(LIBOVL_NAME) binary/firebee/$(LIBOVL_NAME): $(LDIR)/libovl.elf $(LDIR)-cf/libovl.elf common/tools/mkovl.py | binary binary/firebee
	python3 common/tools/mkovl.py --tag $(LIBOVL_TAG) --list $(LIBOVL_LIST) --program $(LIBOVL_PRG) \
		$(LDIR)/libovl.elf binary/$(LIBOVL_NAME) $(LDIR)-cf/libovl.elf binary/firebee/$(LIBOVL_NAME) $(OBJDIR)/libimp.c
$(OBJDIR)/libimp.o: $(OBJDIR)/libimp.c | $(OBJDIR)
	$(CC) $(CFLAGS) -c -o $@ $<
