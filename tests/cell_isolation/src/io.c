/*
 * Copyright (c) 2026 MediaTek Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Output lines, the write gate and the raw accesses.
 */

#include <stdarg.h>

#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/device_mmio.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/sys_io.h>

#include "ci.h"

/* The console's line status register: transmitter idle. */
#define CI_CONSOLE_PHYS DT_REG_ADDR(DT_CHOSEN(zephyr_console))
#define CI_LSR		0x14
#define CI_LSR_TX_IDLE	0x40

extern const char *ci_case_name;
static unsigned int ci_steps;
static bool ci_accepted;

uintptr_t ci_map_device(uintptr_t phys)
{
	mm_reg_t va;

	device_map(&va, phys & ~0xfffUL, 0x1000, K_MEM_CACHE_NONE);
	return va + (phys & 0xfffUL);
}

static void ci_drain(void)
{
	/* The console driver has mapped its page; mapping it again is a no-op. */
	static uintptr_t lsr;

	if (lsr == 0) {
		lsr = ci_map_device(CI_CONSOLE_PHYS) + CI_LSR;
	}
	for (int i = 0; i < 100000; i++) {
		if (sys_read32(lsr) & CI_LSR_TX_IDLE) {
			return;
		}
	}
}

void ci_step(const char *op, uintptr_t addr, unsigned int width,
	     unsigned long value)
{
	ci_steps++;
	printk("ISOLATION STEP case=%s n=%u op=%s addr=0x%lx width=%u value=0x%lx\n",
	       ci_case_name, ci_steps, op, (unsigned long)addr, width, value);
	ci_drain();
}

void ci_obs(const char *fmt, ...)
{
	va_list ap;

	printk("ISOLATION OBS case=%s n=%u ", ci_case_name, ci_steps);
	va_start(ap, fmt);
	vprintk(fmt, ap);
	va_end(ap);
	printk("\n");
}

void ci_result(bool refused)
{
	if (!refused) {
		ci_accepted = true;
	}
}

void ci_end_print(const char *verdict)
{
	if (verdict == NULL) {
		verdict = ci_accepted ? "accepted" : "refused";
	}
	printk("ISOLATION END case=%s verdict=%s steps=%u\n", ci_case_name, verdict,
	       ci_steps);
	ci_drain();
}

FUNC_NORETURN void ci_end(const char *verdict)
{
	ci_end_print(verdict);
	for (;;) {
		k_sleep(K_FOREVER);
	}
}

unsigned long ci_raw_read(uintptr_t addr, unsigned int width)
{
	unsigned long v;

	switch (width) {
	case 8:
		__asm__ volatile("ldrb %w0, [%1]" : "=r"(v) : "r"(addr) : "memory");
		break;
	case 16:
		__asm__ volatile("ldrh %w0, [%1]" : "=r"(v) : "r"(addr) : "memory");
		break;
	case 32:
		__asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(addr) : "memory");
		break;
	default:
		__asm__ volatile("ldr %0, [%1]" : "=r"(v) : "r"(addr) : "memory");
		break;
	}
	return v;
}

/* A load pair: its abort has no valid syndrome. */
unsigned long ci_raw_read_pair(uintptr_t addr)
{
	uint32_t lo, hi;

	__asm__ volatile("ldp %w0, %w1, [%2]"
			 : "=r"(lo), "=r"(hi) : "r"(addr) : "memory");
	return ((unsigned long)hi << 32) | lo;
}

/* A load with base writeback, which may have no valid syndrome either. */
unsigned long ci_raw_read_postinc(uintptr_t addr)
{
	unsigned long v;

	__asm__ volatile("ldr %w0, [%1], #4"
			 : "=r"(v), "+r"(addr) : : "memory");
	return v;
}

void ci_raw_write(uintptr_t addr, unsigned int width, unsigned long value)
{
	switch (width) {
	case 8:
		__asm__ volatile("strb %w0, [%1]" : : "r"(value), "r"(addr) : "memory");
		break;
	case 16:
		__asm__ volatile("strh %w0, [%1]" : : "r"(value), "r"(addr) : "memory");
		break;
	case 32:
		__asm__ volatile("str %w0, [%1]" : : "r"(value), "r"(addr) : "memory");
		break;
	default:
		__asm__ volatile("str %0, [%1]" : : "r"(value), "r"(addr) : "memory");
		break;
	}
}

unsigned long ci_read(uintptr_t addr, unsigned int width)
{
	ci_step("rd", addr, width, 0);
	return ci_raw_read(addr, width);
}

static const struct ci_wrow *ci_find_row(uintptr_t phys, unsigned int width)
{
	uintptr_t last = phys + width / 8 - 1;

	STRUCT_SECTION_FOREACH(ci_wrow, row) {
		if (phys >= row->lo && last <= row->hi) {
			return row;
		}
	}
	return NULL;
}

static void ci_gate(uintptr_t phys, unsigned int width)
{
	if (ci_find_row(phys, width) == NULL) {
		ci_obs("gate=0x%lx width=%u", (unsigned long)phys, width);
		ci_end("gate");
	}
}

/*
 * The cases map their Device pages with the direct map, so an address is its
 * physical address; a write outside every row of the gate ends the case.
 */
void ci_write(uintptr_t addr, unsigned int width, unsigned long value)
{
	ci_gate(addr, width);
	ci_step("wr", addr, width, value);
	ci_raw_write(addr, width, value);
}

void ci_write_quiet(uintptr_t phys, uintptr_t virt, unsigned int width,
		    unsigned long value)
{
	ci_gate(phys, width);
	ci_raw_write(virt, width, value);
}
