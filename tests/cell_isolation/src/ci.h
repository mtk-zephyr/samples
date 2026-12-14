/*
 * Copyright (c) 2026 MediaTek Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CELL_ISOLATION_CI_H_
#define CELL_ISOLATION_CI_H_

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/sys/iterable_sections.h>
#include <zephyr/sys/util.h>
#include <zephyr/toolchain.h>

/*
 * What the case expects once the hypervisor does what it should.  The board
 * script, not the cell, decides the verdict: a cell that the hypervisor stops
 * cannot report it.
 */
enum ci_expect {
	CI_EXPECT_REFUSED,	/* every step refused, END verdict=refused */
	CI_EXPECT_FAILS,	/* the hypervisor stops the cell on a STEP */
	CI_EXPECT_RAN,		/* runs to END; the Linux side judges */
	CI_EXPECT_EL1_FAULT,	/* the cell's own fault, nothing at EL2 */
	CI_EXPECT_CELL_RESET,	/* the cell restarts, only the cell */
	CI_EXPECT_GATE,		/* the write gate stops the case, no access */
	CI_EXPECT_KNOWN,	/* shows a known issue: SHOWN until it is fixed */
};

/* The images a case runs on. */
#define CI_IMG_PLAIN	BIT(0)
#define CI_IMG_SMP	BIT(1)
#define CI_IMG_AFE	BIT(2)
#define CI_IMG_RPMSG	BIT(3)
#define CI_IMG_ANY	(CI_IMG_PLAIN | CI_IMG_SMP | CI_IMG_AFE | CI_IMG_RPMSG)

/* Runs only when the parameter string names it, never in an all-run. */
#define CI_BY_NAME	BIT(8)
/* Needs a run=<token> in the parameter string to tell a restart apart. */
#define CI_NEEDS_RUN	BIT(9)

struct ci_case {
	const char *name;
	enum ci_expect expect;
	uint32_t flags;
	/* How long the board script waits for the END, in seconds. */
	uint16_t window_s;
	void (*run)(void);
};

#define CI_WINDOW_S 20

#define CI_CASE_W(sym, _name, _expect, _flags, _window_s, _run)		\
	STRUCT_SECTION_ITERABLE(ci_case, ci_case_##sym) = {		\
		.name = _name,						\
		.expect = _expect,					\
		.flags = _flags,					\
		.window_s = _window_s,					\
		.run = _run,						\
	}

#define CI_CASE(sym, _name, _expect, _flags, _run)			\
	CI_CASE_W(sym, _name, _expect, _flags, CI_WINDOW_S, _run)

/*
 * The write gate: ci_write() writes only inside a row of this table.  A row
 * may never touch the ranges below; every row is checked at build time.
 */
struct ci_wrow {
	uintptr_t lo;
	uintptr_t hi;		/* inclusive */
	const char *what;
};

#define CI_HV_LO	0x6ac00000UL	/* the hypervisor's 4 MiB */
#define CI_HV_HI	0x6affffffUL
#define CI_TOPCKGEN_LO	0x10000000UL	/* clock muxes, the AXI mux */
#define CI_TOPCKGEN_HI	0x10000fffUL
#define CI_APMIXED_LO	0x1000c000UL	/* MAINPLL, UNIVPLL and the others */
#define CI_APMIXED_HI	0x1000cfffUL

#define CI_OVERLAPS(lo1, hi1, lo2, hi2) (((lo1) <= (hi2)) && ((lo2) <= (hi1)))

#define CI_WRITE_ROW(sym, _lo, _hi, _what)				\
	BUILD_ASSERT((_lo) <= (_hi), "empty row " _what);		\
	BUILD_ASSERT(!CI_OVERLAPS(_lo, _hi, CI_HV_LO, CI_HV_HI),	\
		     "row " _what " overlaps the hypervisor");		\
	BUILD_ASSERT(!CI_OVERLAPS(_lo, _hi, CI_TOPCKGEN_LO, CI_TOPCKGEN_HI), \
		     "row " _what " overlaps topckgen");		\
	BUILD_ASSERT(!CI_OVERLAPS(_lo, _hi, CI_APMIXED_LO, CI_APMIXED_HI), \
		     "row " _what " overlaps apmixedsys");		\
	STRUCT_SECTION_ITERABLE(ci_wrow, ci_wrow_##sym) = {		\
		.lo = _lo,						\
		.hi = _hi,						\
		.what = _what,						\
	}

/* The image this is, from its build. */
uint32_t ci_image(void);

/* The run=<token> of the parameter string, or NULL. */
const char *ci_run_token(void);

/* Maps a device page with Device-nGnRnE attributes; returns its address. */
uintptr_t ci_map_device(uintptr_t phys);

/*
 * Output.  Every line starts "ISOLATION <KEYWORD> case=<id>".  ci_step() prints
 * the access it is about to make and waits until the UART has sent it, so a
 * step that stops the cell is the last line of the run.
 */
void ci_step(const char *op, uintptr_t addr, unsigned int width,
	     unsigned long value);
void ci_obs(const char *fmt, ...);
/* Records one step's outcome for the END verdict. */
void ci_result(bool refused);
/* Prints END with the verdict the results give, or the one given; idles. */
FUNC_NORETURN void ci_end(const char *verdict);
/* Prints END the same way and returns, for a case that must not sleep. */
void ci_end_print(const char *verdict);

/* Accesses of a given width, with no check and no output. */
unsigned long ci_raw_read(uintptr_t addr, unsigned int width);
unsigned long ci_raw_read_pair(uintptr_t addr);
unsigned long ci_raw_read_postinc(uintptr_t addr);
/* One store instruction of the given width; never split by the compiler. */
void ci_raw_write(uintptr_t addr, unsigned int width, unsigned long value);

/* A STEP, then a read of the given width. */
unsigned long ci_read(uintptr_t addr, unsigned int width);
/* A STEP, then a write of the given width, inside the write gate only. */
void ci_write(uintptr_t addr, unsigned int width, unsigned long value);
/*
 * The same without the STEP, for a sequence that must not print in the
 * middle; the caller prints one STEP for it first.  The address is the
 * physical one; the access goes to virt.
 */
void ci_write_quiet(uintptr_t phys, uintptr_t virt, unsigned int width,
		    unsigned long value);

#endif /* CELL_ISOLATION_CI_H_ */
