/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * stdatomic.h - C11's atomics for VDEC.OVL as plain reads and writes,
 * before the compiler's own (include/ is searched first): VDEC runs on one
 * thread, between the program's calls (HAVE_THREADS 0), so nothing else
 * reads the counts between a read and its write. The compiler's would be
 * CAS (the 68040's build) on FFmpeg's counts, whose ints sit 2 bytes from a
 * long's place in a struct (m68k's alignment): a 68060 traps a CAS there
 * (the unimplemented integer instruction, vector 61; the 68040 and QEMU
 * do it), and the ColdFire has none (libgcc's __sync calls). Only what
 * FFmpeg's files in ffsrc.mk use, and their kin.
 */
#ifndef VDEC_STDATOMIC_H
#define VDEC_STDATOMIC_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
	memory_order_relaxed,
	memory_order_consume,
	memory_order_acquire,
	memory_order_release,
	memory_order_acq_rel,
	memory_order_seq_cst
} memory_order;

typedef _Bool atomic_bool;
typedef int atomic_int;
typedef unsigned int atomic_uint;
typedef long atomic_long;
typedef unsigned long atomic_ulong;
typedef long long atomic_llong;
typedef unsigned long long atomic_ullong;
typedef intptr_t atomic_intptr_t;
typedef uintptr_t atomic_uintptr_t;
typedef size_t atomic_size_t;
typedef ptrdiff_t atomic_ptrdiff_t;
typedef intmax_t atomic_intmax_t;
typedef uintmax_t atomic_uintmax_t;

#define ATOMIC_VAR_INIT(v) (v)
#define atomic_init(p, v) ((void)(*(p) = (v)))
#define atomic_thread_fence(o) ((void)(o))
#define atomic_signal_fence(o) ((void)(o))
#define atomic_is_lock_free(p) ((void)(p), 1)

#define atomic_store(p, v) ((void)(*(p) = (v)))
#define atomic_load(p) (*(p))
#define atomic_exchange(p, v) __extension__({ __typeof__(*(p)) *a_p = (p), a_o = *a_p; *a_p = (v); a_o; })
#define VDEC_ATOMIC_OP(p, v, op) __extension__({ __typeof__(*(p)) *a_p = (p), a_o = *a_p; *a_p = a_o op (v); a_o; })
#define atomic_fetch_add(p, v) VDEC_ATOMIC_OP(p, v, +)
#define atomic_fetch_sub(p, v) VDEC_ATOMIC_OP(p, v, -)
#define atomic_fetch_or(p, v) VDEC_ATOMIC_OP(p, v, |)
#define atomic_fetch_xor(p, v) VDEC_ATOMIC_OP(p, v, ^)
#define atomic_fetch_and(p, v) VDEC_ATOMIC_OP(p, v, &)
#define atomic_compare_exchange_strong(p, e, d) __extension__({ \
	__typeof__(*(p)) *a_p = (p); __typeof__(*(e)) *a_e = (e); \
	int a_r = *a_p == *a_e; \
	if (a_r) *a_p = (d); else *a_e = *a_p; \
	a_r; })
#define atomic_compare_exchange_weak(p, e, d) atomic_compare_exchange_strong(p, e, d)

#define atomic_store_explicit(p, v, o) atomic_store(p, v)
#define atomic_load_explicit(p, o) atomic_load(p)
#define atomic_exchange_explicit(p, v, o) atomic_exchange(p, v)
#define atomic_fetch_add_explicit(p, v, o) atomic_fetch_add(p, v)
#define atomic_fetch_sub_explicit(p, v, o) atomic_fetch_sub(p, v)
#define atomic_fetch_or_explicit(p, v, o) atomic_fetch_or(p, v)
#define atomic_fetch_xor_explicit(p, v, o) atomic_fetch_xor(p, v)
#define atomic_fetch_and_explicit(p, v, o) atomic_fetch_and(p, v)
#define atomic_compare_exchange_strong_explicit(p, e, d, s, f) atomic_compare_exchange_strong(p, e, d)
#define atomic_compare_exchange_weak_explicit(p, e, d, s, f) atomic_compare_exchange_strong(p, e, d)

typedef struct {
	_Bool set;
} atomic_flag;
#define ATOMIC_FLAG_INIT { 0 }
#define atomic_flag_test_and_set(f) __extension__({ atomic_flag *a_f = (f); _Bool a_o = a_f->set; a_f->set = 1; a_o; })
#define atomic_flag_clear(f) ((void)((f)->set = 0))
#define atomic_flag_test_and_set_explicit(f, o) atomic_flag_test_and_set(f)
#define atomic_flag_clear_explicit(f, o) atomic_flag_clear(f)

#endif
