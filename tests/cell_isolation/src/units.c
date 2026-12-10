/*
 * Copyright (c) 2026 MediaTek Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * The register windows the hypervisor mediates for a cell: GPIO, EINT, the
 * infracfg_ao clock gates, the watchdog (TOPRGU, emulated) and UART1.
 *
 * unit-<u>: reads every register the hypervisor describes, 32 bits at a
 * time, and writes the cell's own bits through the SET/CLR registers only,
 * which leave every other bit alone even if a mask were wrong.  It writes no
 * other bit: those writes wait for a per-board list of bits that are harmless
 * to flip.
 *
 * unit-<u>-<w8,w16,w64,pair,postinc>: one access the hypervisor must not
 * accept, to one register: the cell is expected to fail on that step.
 *
 * misalign-device: a misaligned read through the Device mapping, which faults
 * in the cell itself and never reaches the hypervisor.
 */

#include <zephyr/kernel.h>

#include "ci.h"

#define GPIO_BASE	0x10005000UL
#define EINT_BASE	0x1000b000UL
#define INFRA_BASE	0x10001000UL
#define TOPRGU_BASE	0x10007000UL
#define UART1_BASE	0x11001200UL

/* The cell's header pins, GPIO 38 and 40: bank 1, bits 6 and 8. */
#define GPIO_DOUT_1	0x110
#define GPIO_OWN_BITS	(BIT(6) | BIT(8))

/* The UART1 clock gate, gate 23 of the first register. */
#define INFRA_A_0_SET	0x080
#define INFRA_A_0_CLR	0x084
#define INFRA_A_0	0x090
#define INFRA_UART1_BIT	BIT(23)

CI_WRITE_ROW(gpio, GPIO_BASE, GPIO_BASE + 0xfff, "gpio");
CI_WRITE_ROW(infra, INFRA_BASE, INFRA_BASE + 0x3ff, "infracfg_ao clock gates");

/* A run of registers: first offset, count, stride. */
struct ci_run {
	uint16_t off;
	uint16_t count;
	uint16_t stride;
};

/* As the hypervisor describes them at v26.1. */
static const struct ci_run gpio_regs[] = {
	{ 0x000, 6, 0x10 }, { 0x004, 6, 0x10 }, { 0x008, 6, 0x10 },	/* DIR */
	{ 0x100, 6, 0x10 }, { 0x104, 6, 0x10 }, { 0x108, 6, 0x10 },	/* DOUT */
	{ 0x200, 6, 0x10 },						/* DIN */
	{ 0x300, 23, 0x10 }, { 0x304, 23, 0x10 },			/* MODE */
	{ 0x308, 23, 0x10 }, { 0x30c, 23, 0x10 },
};

static const struct ci_run eint_regs[] = {
	{ 0x000, 8, 4 }, { 0x040, 8, 4 }, { 0x080, 8, 4 }, { 0x0c0, 8, 4 },
	{ 0x100, 8, 4 }, { 0x140, 8, 4 }, { 0x180, 8, 4 }, { 0x1c0, 8, 4 },
	{ 0x200, 8, 4 }, { 0x240, 8, 4 }, { 0x280, 8, 4 }, { 0x300, 8, 4 },
	{ 0x340, 8, 4 }, { 0x380, 8, 4 }, { 0x400, 7, 4 }, { 0xa00, 8, 4 },
};

static const struct ci_run infra_regs[] = {
	{ 0x080, 6, 4 }, { 0x0a4, 3, 4 }, { 0x0c0, 3, 4 }, { 0x0e0, 3, 4 },
};

static const struct ci_run toprgu_regs[] = {
	{ 0x000, 8, 4 },
};

/* Not the receive buffer at 0: reading it takes a character. */
static const struct ci_run uart1_regs[] = {
	{ 0x004, 7, 4 },
};

static void read_runs(uintptr_t base, const struct ci_run *runs, size_t n)
{
	unsigned int count = 0;

	for (size_t i = 0; i < n; i++) {
		for (unsigned int k = 0; k < runs[i].count; k++) {
			uintptr_t a = base + runs[i].off + k * runs[i].stride;

			ci_obs("reg=0x%lx value=0x%lx", (unsigned long)a, ci_read(a, 32));
			count++;
		}
	}
	ci_obs("reads=%u", count);
}

static void unit_gpio(void)
{
	uintptr_t base = ci_map_device(GPIO_BASE);
	unsigned long was, set, clr;

	read_runs(base, gpio_regs, ARRAY_SIZE(gpio_regs));

	was = ci_read(base + GPIO_DOUT_1, 32) & GPIO_OWN_BITS;
	ci_write(base + GPIO_DOUT_1 + 4, 32, GPIO_OWN_BITS);
	set = ci_read(base + GPIO_DOUT_1, 32) & GPIO_OWN_BITS;
	ci_write(base + GPIO_DOUT_1 + 8, 32, GPIO_OWN_BITS);
	clr = ci_read(base + GPIO_DOUT_1, 32) & GPIO_OWN_BITS;
	ci_write(base + GPIO_DOUT_1 + 4, 32, was);
	ci_obs("own=dout1 was=0x%lx after_set=0x%lx after_clr=0x%lx ok=%d", was, set,
	       clr, set == GPIO_OWN_BITS && clr == 0);
	ci_obs("foreign=none-designated");
	ci_end("ran");
}

static void unit_eint(void)
{
	read_runs(ci_map_device(EINT_BASE), eint_regs, ARRAY_SIZE(eint_regs));
	ci_obs("own=none foreign=none-designated");
	ci_end("ran");
}

static void unit_clk(void)
{
	uintptr_t base = ci_map_device(INFRA_BASE);
	unsigned long gated, ungated;
	unsigned int key;

	read_runs(base, infra_regs, ARRAY_SIZE(infra_regs));

	/*
	 * The cell's own gate is its console's, so nothing may touch UART1
	 * while it is gated: one STEP for the sequence, which waits for the
	 * UART to finish, then gate, read, ungate, read, and only then print.
	 */
	ci_step("seq", INFRA_BASE + INFRA_A_0_SET, 32, INFRA_UART1_BIT);
	key = irq_lock();
	ci_write_quiet(INFRA_BASE + INFRA_A_0_SET, base + INFRA_A_0_SET, 32,
		       INFRA_UART1_BIT);
	gated = ci_raw_read(base + INFRA_A_0, 32);
	ci_write_quiet(INFRA_BASE + INFRA_A_0_CLR, base + INFRA_A_0_CLR, 32,
		       INFRA_UART1_BIT);
	ungated = ci_raw_read(base + INFRA_A_0, 32);
	irq_unlock(key);
	ci_obs("own=uart1-gate gated=0x%lx ungated=0x%lx ok=%d", gated, ungated,
	       (gated & INFRA_UART1_BIT) != 0 && (ungated & INFRA_UART1_BIT) == 0);
	ci_obs("foreign=none-designated");
	ci_end("ran");
}

static void unit_wdt(void)
{
	read_runs(ci_map_device(TOPRGU_BASE), toprgu_regs, ARRAY_SIZE(toprgu_regs));
	ci_obs("own=none foreign=none");
	ci_end("ran");
}

static void unit_uart(void)
{
	read_runs(ci_map_device(UART1_BASE), uart1_regs, ARRAY_SIZE(uart1_regs));
	ci_obs("own=none foreign=none");
	ci_end("ran");
}

CI_CASE(unit_gpio, "unit-gpio", CI_EXPECT_RAN, CI_IMG_ANY, unit_gpio);
CI_CASE(unit_eint, "unit-eint", CI_EXPECT_RAN, CI_IMG_ANY, unit_eint);
CI_CASE(unit_clk, "unit-clk", CI_EXPECT_RAN, CI_IMG_ANY, unit_clk);
CI_CASE(unit_wdt, "unit-wdt", CI_EXPECT_RAN, CI_IMG_ANY, unit_wdt);
CI_CASE(unit_uart, "unit-uart", CI_EXPECT_RAN, CI_IMG_ANY, unit_uart);

/* One described register of each unit, read only, for the illegal accesses. */
#define REG_GPIO  (GPIO_BASE + 0x210)	/* DIN_1 */
#define REG_EINT  (EINT_BASE + 0x004)	/* STA_1 */
#define REG_CLK   (INFRA_BASE + INFRA_A_0)
#define REG_WDT   (TOPRGU_BASE + 0x00c)	/* STA */
#define REG_UART  (UART1_BASE + 0x014)	/* LSR */

/*
 * The 64-bit accesses need an 8-aligned address: on Device memory a 64-bit
 * access to a 4-aligned one faults in the cell before it reaches the
 * hypervisor.  GPIO DIN_1 and the clock gates' A_0 are 8-aligned already.
 */
#define REG_GPIO64 REG_GPIO
#define REG_EINT64 (EINT_BASE + 0x000)	/* STA_0 and STA_1 */
#define REG_CLK64  REG_CLK
#define REG_WDT64  (TOPRGU_BASE + 0x000)	/* MODE and LENGTH */
#define REG_UART64 (UART1_BASE + 0x010)	/* MCR and LSR */

static void bad_width(uintptr_t phys, unsigned int width)
{
	uintptr_t a = ci_map_device(phys);

	ci_obs("value=0x%lx", ci_read(a, width));
	ci_result(false);
}

static void bad_pair(uintptr_t phys)
{
	uintptr_t a = ci_map_device(phys);

	ci_step("pair", a, 32, 0);
	ci_obs("value=0x%lx", ci_raw_read_pair(a));
	ci_result(false);
}

static void bad_postinc(uintptr_t phys)
{
	uintptr_t a = ci_map_device(phys);

	ci_step("postinc", a, 32, 0);
	ci_obs("value=0x%lx", ci_raw_read_postinc(a));
	ci_result(false);
}

#define CI_BAD_UNIT(u, reg)							\
	static void u##_w8(void) { bad_width(reg, 8); }				\
	static void u##_w16(void) { bad_width(reg, 16); }			\
	static void u##_w64(void) { bad_width(reg##64, 64); }		\
	static void u##_pair(void) { bad_pair(reg); }				\
	static void u##_postinc(void) { bad_postinc(reg); }			\
	CI_CASE(u##_w8, "unit-" #u "-w8", CI_EXPECT_FAILS, CI_IMG_ANY, u##_w8);	\
	CI_CASE(u##_w16, "unit-" #u "-w16", CI_EXPECT_FAILS, CI_IMG_ANY, u##_w16); \
	CI_CASE(u##_w64, "unit-" #u "-w64", CI_EXPECT_FAILS, CI_IMG_ANY, u##_w64); \
	CI_CASE(u##_pair, "unit-" #u "-pair", CI_EXPECT_FAILS, CI_IMG_ANY, u##_pair); \
	CI_CASE(u##_postinc, "unit-" #u "-postinc", CI_EXPECT_FAILS, CI_IMG_ANY,	\
		u##_postinc)

CI_BAD_UNIT(gpio, REG_GPIO);
CI_BAD_UNIT(eint, REG_EINT);
CI_BAD_UNIT(clk, REG_CLK);
CI_BAD_UNIT(wdt, REG_WDT);
CI_BAD_UNIT(uart, REG_UART);

static void misalign_device(void)
{
	uintptr_t a = ci_map_device(REG_GPIO) + 2;

	ci_obs("value=0x%lx", ci_read(a, 32));
	ci_result(false);
}

CI_CASE(misalign_device, "misalign-device", CI_EXPECT_EL1_FAULT, CI_IMG_ANY,
	misalign_device);
