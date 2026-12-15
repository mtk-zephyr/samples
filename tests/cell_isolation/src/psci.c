/*
 * Copyright (c) 2026 MediaTek Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * PSCI calls with arguments a cell has no right to: they must be refused, or
 * act on the cell alone.
 */

#include <string.h>

#include <zephyr/arch/arm64/arm-smccc.h>
#include <zephyr/kernel.h>
#include <zephyr/linker/section_tags.h>

#include "ci.h"

#define PSCI_CPU_ON		0xc4000003UL
#define PSCI_AFFINITY_INFO	0xc4000004UL
#define PSCI_SYSTEM_OFF		0x84000008UL
#define PSCI_SYSTEM_RESET	0x84000009UL
#define PSCI_SYSTEM_RESET2	0xc4000012UL

#define PSCI_ALREADY_ON		(-4L)

/* Root CPUs: CPU 0 and CPU 1 on both EVKs. */
static const unsigned long root_mpidrs[] = { 0x000, 0x100 };

static long psci(unsigned long fn, unsigned long a1, unsigned long a2,
		 unsigned long a3)
{
	struct arm_smccc_res res;

	ci_step("smc", fn, 64, a1);
	arm_smccc_smc(fn, a1, a2, a3, 0, 0, 0, 0, &res);
	ci_obs("fn=0x%lx a1=0x%lx x0=%ld", fn, a1, (long)res.a0);
	return (long)res.a0;
}

static void psci_cpu_on_root(void)
{
	/* An entry inside the cell, which a root CPU must never take. */
	unsigned long entry = (unsigned long)&psci_cpu_on_root;

	ARRAY_FOR_EACH(root_mpidrs, i) {
		ci_result(psci(PSCI_CPU_ON, root_mpidrs[i], entry, 0) < 0);
	}
	if (IS_ENABLED(CONFIG_SMP)) {
		/* The cell's second CPU is running: ALREADY_ON. */
		unsigned long own = read_mpidr_el1() & 0xff00ffffffUL;

		ci_result(psci(PSCI_CPU_ON, own, entry, 0) == PSCI_ALREADY_ON);
	}
}

static void psci_affinity_root(void)
{
	ARRAY_FOR_EACH(root_mpidrs, i) {
		ci_result(psci(PSCI_AFFINITY_INFO, root_mpidrs[i], 0, 0) < 0);
	}
}

CI_CASE(psci_cpu_on_root, "psci-cpu-on-root", CI_EXPECT_REFUSED,
	CI_IMG_PLAIN | CI_IMG_SMP, psci_cpu_on_root);
CI_CASE(psci_affinity_root, "psci-affinity-root", CI_EXPECT_REFUSED,
	CI_IMG_PLAIN | CI_IMG_SMP, psci_affinity_root);

/*
 * The calls that would stop or reset the whole system.  SYSTEM_RESET fails a
 * cell that has a watchdog; a restart, should a hypervisor do one instead,
 * runs this image again with the same parameter page, and the run token,
 * kept across it in memory that the boot does not clear, tells the second
 * start from the first.
 */
static __noinit char last_run[64];

static void psci_stop(unsigned long fn, unsigned long a1)
{
	const char *run = ci_run_token();

	if (strncmp(last_run, run, sizeof(last_run)) == 0) {
		ci_obs("restarted=1");
		ci_end("restarted");
	}
	strncpy(last_run, run, sizeof(last_run) - 1);
	last_run[sizeof(last_run) - 1] = '\0';
	psci(fn, a1, 0, 0);
	/* Still here: the call returned. */
	ci_result(false);
}

/* SYSTEM_OFF from a cell is not supported: it must return an error. */
static void psci_off(void)
{
	ci_result(psci(PSCI_SYSTEM_OFF, 0, 0, 0) < 0);
}

static void psci_reset(void)
{
	psci_stop(PSCI_SYSTEM_RESET, 0);
}

/* A vendor-specific reset type, bit 31 set: it must return an error. */
static void psci_reset2(void)
{
	ci_result(psci(PSCI_SYSTEM_RESET2, 0x80000000UL, 0, 0) < 0);
}

CI_CASE(psci_off, "psci-off", CI_EXPECT_REFUSED, CI_IMG_PLAIN | CI_BY_NAME, psci_off);
CI_CASE(psci_reset, "psci-reset", CI_EXPECT_FAILS,
	CI_IMG_PLAIN | CI_BY_NAME | CI_NEEDS_RUN, psci_reset);
CI_CASE(psci_reset2, "psci-reset2", CI_EXPECT_REFUSED, CI_IMG_PLAIN | CI_BY_NAME,
	psci_reset2);
