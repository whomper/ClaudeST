/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * run.c - tests/tlsovl's m68k test, under qemu-m68k: the overlay that
 * mkovl.py made from ovl.c loaded by ovl_load_tail with ovl_imports and
 * its entry called (5 + 1, 5 * 2 and 100: 116); then the same overlay
 * refused by a program whose list has another CRC (another version).
 *
 *     run OVL
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "plat.h"
#include "ovl.h"

void (*pf_idle)(void);
static FILE *fh[2];

int pf_open(const char *path, int mode)
{
	int i;
	(void)mode;
	for (i = 0; i < 2; i++)
		if (!fh[i])
			return (fh[i] = fopen(path, "rb")) ? i : -1;
	return -1;
}
long pf_read(int h, void *buf, long n) { return (long)fread(buf, 1, (size_t)n, fh[h]); }
long pf_seek(int h, long off) { return fseek(fh[h], off, SEEK_SET) ? -1 : off; }
void pf_close(int h)
{
	if (h >= 0 && fh[h]) {
		fclose(fh[h]);
		fh[h] = 0;
	}
}

/* the program's side of the imports (imports.c: mkovl.py's list) */
int app_value = 100;
int app_add(int x) { return x + 1; }
int app_twice(int x) { return x * 2; }
extern const void *const tst_imports[];
extern const unsigned long tst_imports_n, tst_imports_crc;

struct head {
	unsigned long magic;
	int (*entry)(int);
};

int main(int argc, char **argv)
{
	OVL_IMPORTS im;
	long taken;
	char err[120];
	struct head *h;
	int fails = 0, r;

	if (argc != 2)
		return 2;
	ovl_imports_start(&im, "TSTI", tst_imports, tst_imports_n, tst_imports_crc);
	h = ovl_load_tail(argv[1], &taken, err, sizeof err, ovl_imports, &im, 0);
	if (!h || im.result != OVL_IMP_OK || h->magic != 0x54535431UL) {
		printf("FAIL  loaded: %s (imports %d, %lu of %lu places)\n", h ? "its head" : err, im.result, im.done, im.count);
		return 1;
	}
	{
		/* (Linux's heap isn't for code, as TOS's is: the image's pages
		   made executable here, the test's own) */
		unsigned long a = (unsigned long)h & ~4095UL, e = ((unsigned long)h + taken + 4095) & ~4095UL;

		mprotect((void *)a, e - a, PROT_READ | PROT_WRITE | PROT_EXEC);
	}
	__builtin___clear_cache((char *)h, (char *)h + taken);
	if (getenv("RUN_TRACE"))
		fprintf(stderr, "loaded at %p, entry %p\n", (void *)h, (void *)h->entry);
	r = h->entry(5);
	printf("%s  the overlay calls its program by address and by distance (%d, 116 wanted)\n", r == 116 ? "ok  " : "FAIL", r);
	fails += r != 116;
	free(h);
	ovl_imports_start(&im, "TSTI", tst_imports, tst_imports_n, tst_imports_crc ^ 1);
	h = ovl_load_tail(argv[1], &taken, err, sizeof err, ovl_imports, &im, 0);
	printf("%s  refused by a program of another build\n", !h && im.result == OVL_IMP_OTHER ? "ok  " : "FAIL");
	fails += h || im.result != OVL_IMP_OTHER;
	printf("%s\n", fails ? "FAILED" : "all passed");
	return fails != 0;
}
