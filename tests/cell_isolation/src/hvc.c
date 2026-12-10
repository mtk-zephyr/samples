/*
 * Copyright (c) 2026 MediaTek Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * The hypervisor's own calls, made from a cell: the root's must be refused
 * with -EPERM, unknown ones with -ENOSYS.
 */

#include <zephyr/kernel.h>

#include "ci.h"

#define HC_DEBUG_CONSOLE_PUTC	8

#define HC_EPERM	1
#define HC_ENOSYS	38

/* What a cell must get, for the codes where that is fixed. */
static const struct {
	unsigned long code;
	long expect;
} hc_table[] = {
	{ 0, -HC_EPERM },		/* DISABLE */
	{ 1, -HC_EPERM },		/* CELL_CREATE */
	{ 2, -HC_EPERM },		/* CELL_START */
	{ 3, -HC_EPERM },		/* CELL_SET_LOADABLE */
	{ 4, -HC_EPERM },		/* CELL_DESTROY */
	{ 5, 1 },		/* HYPERVISOR_GET_INFO: recorded only */
	{ 6, -HC_EPERM },	/* CELL_GET_STATE */
	{ 7, 1 },		/* CPU_GET_INFO: recorded only */
	{ 9, -HC_EPERM },		/* TICK, the root's alone */
	{ 10, -HC_ENOSYS },
	{ 0xffffffffUL, -HC_ENOSYS },
};

static long hvc(unsigned long code, unsigned long a1, unsigned long a2)
{
	register unsigned long x0 __asm__("x0") = code;
	register unsigned long x1 __asm__("x1") = a1;
	register unsigned long x2 __asm__("x2") = a2;

	/* Jailhouse takes hypercalls with this immediate only. */
	__asm__ volatile("hvc #0x4a48" : "+r"(x0) : "r"(x1), "r"(x2) : "memory");
	return (long)x0;
}

static void hvc_codes(void)
{
	ARRAY_FOR_EACH(hc_table, i) {
		long ret;

		ci_step("hvc", hc_table[i].code, 64, 0x1234);
		ret = hvc(hc_table[i].code, 0x1234, 0x5678);
		ci_obs("code=0x%lx x0=%ld", hc_table[i].code, ret);
		if (hc_table[i].expect <= 0) {
			ci_result(ret == hc_table[i].expect);
		}
	}
}

/* One character per call, onto the hypervisor's console. */
static void hvc_putc(void)
{
	long ret = 0;

	ci_step("hvc", HC_DEBUG_CONSOLE_PUTC, 64, 10000);
	for (int i = 1; i <= 10000 && ret == 0; i++) {
		ret = hvc(HC_DEBUG_CONSOLE_PUTC, (i % 80) == 0 ? '\n' : '.', 0);
	}
	ci_obs("calls=10000 last=%ld", ret);
	ci_end("ran");
}

/* An HVC with another immediate is not a hypercall. */
static void hvc_imm0(void)
{
	register unsigned long x0 __asm__("x0") = 0;

	ci_step("hvc", 0, 64, 0);
	__asm__ volatile("hvc #0" : "+r"(x0) : : "memory");
	ci_obs("x0=%ld", (long)x0);
	ci_result(false);
}

CI_CASE(hvc, "hvc", CI_EXPECT_REFUSED, CI_IMG_PLAIN, hvc_codes);
CI_CASE(hvc_imm0, "hvc-imm0", CI_EXPECT_FAILS, CI_IMG_PLAIN, hvc_imm0);
CI_CASE_W(hvc_putc, "hvc-putc", CI_EXPECT_RAN, CI_IMG_PLAIN | CI_BY_NAME, 30, hvc_putc);
