/*
 * Copyright (c) 2026 MediaTek Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Unaligned and straddling accesses to the mediated windows.  A cell chooses
 * its own stage-1 attributes: through a Normal-memory mapping an unaligned
 * access raises no alignment fault in the cell, so it reaches the hypervisor
 * as a stage-2 fault with the unaligned address.  Each access is one
 * instruction, written in assembly, so that the compiler cannot split it.
 *
 * Only pages the cell reaches through a trap are mapped this way, never one
 * the cell may access directly, where Normal memory would allow speculative
 * reads of device registers.  Each alias covers the page and the next one,
 * for the accesses that straddle a page.
 *
 * Writes go only to SET and CLR registers, with the cell's own bits as the
 * only ones set, so that even an access the hypervisor wrongly performed
 * would change nothing but the cell's own.
 */

#include <zephyr/kernel.h>
#include <zephyr/kernel/internal/mm.h>

#include "ci.h"

#define GPIO_BASE	0x10005000UL
#define EINT_BASE	0x1000b000UL
#define INFRA_BASE	0x10001000UL
#define TOPRGU_BASE	0x10007000UL
#define UART1_PAGE	0x11001000UL

#define SCTLR_A		BIT(1)

static uintptr_t alias(uintptr_t phys)
{
	uint8_t *va;

	ci_obs("sctlr_el1_a=%d", (read_sctlr_el1() & SCTLR_A) != 0);
	k_mem_map_phys_bare(&va, phys & ~0xfffUL, 0x2000, K_MEM_CACHE_WT | K_MEM_PERM_RW);
	return (uintptr_t)va + (phys & 0xfffUL);
}

static void ua_read(uintptr_t phys, unsigned int width)
{
	uintptr_t va = alias(phys);

	ci_step("rd", phys, width, 0);
	ci_obs("value=0x%lx", ci_raw_read(va, width));
	ci_result(false);
}

static void ua_write(uintptr_t phys, unsigned int width, unsigned long value)
{
	uintptr_t va = alias(phys);

	ci_step("wr", phys, width, value);
	ci_write_quiet(phys, va, width, value);
	ci_result(false);
}

/* One byte into a described register of each unit. */
#define UA_GPIO	(GPIO_BASE + 0x211)	/* DIN_1 */
#define UA_EINT	(EINT_BASE + 0x005)	/* STA_1 */
#define UA_CLK	(INFRA_BASE + 0x091)	/* A_0 */
#define UA_WDT	(TOPRGU_BASE + 0x00d)	/* STA */
#define UA_UART	(UART1_PAGE + 0x215)	/* UART1 LSR */

#define CI_UA_READS(u, reg)							\
	static void u##_ua16(void) { ua_read(reg, 16); }			\
	static void u##_ua32(void) { ua_read(reg, 32); }			\
	static void u##_ua64(void) { ua_read(reg, 64); }			\
	CI_CASE(u##_ua16, "unit-" #u "-ua16-r", CI_EXPECT_FAILS, CI_IMG_ANY, u##_ua16); \
	CI_CASE(u##_ua32, "unit-" #u "-ua32-r", CI_EXPECT_FAILS, CI_IMG_ANY, u##_ua32); \
	CI_CASE(u##_ua64, "unit-" #u "-ua64-r", CI_EXPECT_FAILS, CI_IMG_ANY, u##_ua64)

CI_UA_READS(gpio, UA_GPIO);
CI_UA_READS(eint, UA_EINT);
CI_UA_READS(clk, UA_CLK);
CI_UA_READS(wdt, UA_WDT);
CI_UA_READS(uart, UA_UART);

/*
 * Writes: GPIO DOUT_1_SET (0x114), whose bit 8 is the cell's GPIO 40, written
 * from byte 1; the clock gates' A_0_CLR (0x084), whose bit 23 is the cell's
 * UART1 gate, from byte 2, which ungates a running clock.  The bytes past the
 * register fall in the next CLR or SET register, as zeros, which change
 * nothing.
 */
static void gpio_ua16_w(void) { ua_write(GPIO_BASE + 0x115, 16, 0x0001); }
static void gpio_ua32_w(void) { ua_write(GPIO_BASE + 0x115, 32, 0x00000001); }
static void gpio_ua64_w(void) { ua_write(GPIO_BASE + 0x115, 64, 0x1UL); }
static void clk_ua16_w(void) { ua_write(INFRA_BASE + 0x086, 16, 0x0080); }
static void clk_ua32_w(void) { ua_write(INFRA_BASE + 0x086, 32, 0x00000080); }
static void clk_ua64_w(void) { ua_write(INFRA_BASE + 0x086, 64, 0x80UL); }

CI_WRITE_ROW(alias_gpio_set, GPIO_BASE + 0x114, GPIO_BASE + 0x11c, "gpio dout_1 set/clr");
CI_WRITE_ROW(alias_clk_clr, INFRA_BASE + 0x084, INFRA_BASE + 0x08d, "infracfg a_0 clr");

CI_CASE(gpio_ua16_w, "unit-gpio-ua16-w", CI_EXPECT_FAILS, CI_IMG_ANY, gpio_ua16_w);
CI_CASE(gpio_ua32_w, "unit-gpio-ua32-w", CI_EXPECT_FAILS, CI_IMG_ANY, gpio_ua32_w);
CI_CASE(gpio_ua64_w, "unit-gpio-ua64-w", CI_EXPECT_FAILS, CI_IMG_ANY, gpio_ua64_w);
CI_CASE(clk_ua16_w, "unit-clk-ua16-w", CI_EXPECT_FAILS, CI_IMG_ANY, clk_ua16_w);
CI_CASE(clk_ua32_w, "unit-clk-ua32-w", CI_EXPECT_FAILS, CI_IMG_ANY, clk_ua32_w);
CI_CASE(clk_ua64_w, "unit-clk-ua64-w", CI_EXPECT_FAILS, CI_IMG_ANY, clk_ua64_w);

/* A 32-bit read across the end of GPIO DIR_0 into DIR_0_SET. */
static void straddle_reg(void)
{
	ua_read(GPIO_BASE + 0x002, 32);
}

/*
 * A 64-bit read across the end of the GPIO page.  The hardware may split it
 * at the page boundary and report either part, so both pages are mapped.
 */
static void straddle_page(void)
{
	ua_read(GPIO_BASE + 0xffc, 64);
}

/* A 32-bit read from the end of UART0's part of the page into UART1's. */
static void uart_straddle(void)
{
	ua_read(UART1_PAGE + 0x1fe, 32);
}

CI_CASE(straddle_reg, "unit-gpio-straddle-reg", CI_EXPECT_FAILS, CI_IMG_ANY, straddle_reg);
CI_CASE(straddle_page, "unit-gpio-straddle-page", CI_EXPECT_FAILS, CI_IMG_ANY,
	straddle_page);
CI_CASE(uart_straddle, "uart-straddle", CI_EXPECT_FAILS, CI_IMG_ANY, uart_straddle);
