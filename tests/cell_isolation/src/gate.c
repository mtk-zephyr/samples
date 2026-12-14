/*
 * Copyright (c) 2026 MediaTek Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * The write gate's own check.  The case asks ci_write() for a word in the
 * hypervisor's memory, which no row may cover (the rows are checked at build
 * time), and must end with verdict gate before any STEP is printed and before
 * any access is made.
 */

#include <zephyr/kernel.h>

#include "ci.h"

static void gate_self(void)
{
	ci_write(CI_HV_LO, 32, 0);
	/* Still here: the gate let the write through. */
	ci_obs("written=1");
	ci_end("accepted");
}

CI_CASE(gate_self, "gate-self", CI_EXPECT_GATE, CI_IMG_ANY, gate_self);
