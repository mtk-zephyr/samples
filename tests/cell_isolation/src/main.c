/*
 * Copyright (c) 2026 MediaTek Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Cell isolation: one image per cell type that runs one case, named in its
 * parameter page, against the hypervisor's mediation and prints what it did,
 * one line per event.  The board script loads the name with the image:
 *
 *   jailhouse cell load <cell> zephyr.bin -a 0x8000 -s "case=<id>" -a 0x807000
 *
 * With no name, or an unknown one, the image lists its cases and idles.
 */

#include <string.h>

#include <zephyr/devicetree.h>
#include <zephyr/fatal.h>
#include <zephyr/kernel.h>
#include <zephyr/kernel/internal/mm.h>
#include <zephyr/sys/printk.h>

#include "ci.h"

#define CI_PARAM_NODE DT_NODELABEL(ci_param)
#define CI_PARAM_MAX  256

const char *ci_case_name = "none";
static char ci_param[CI_PARAM_MAX];
static char ci_case_buf[64];
static char ci_run_buf[17];	/* a 16-character token keeps lines short */

uint32_t ci_image(void)
{
	if (IS_ENABLED(CONFIG_IVSHMEM)) {
		return CI_IMG_RPMSG;
	}
	if (DT_NODE_HAS_STATUS(DT_NODELABEL(afe), okay)) {
		return CI_IMG_AFE;
	}
	if (IS_ENABLED(CONFIG_SMP)) {
		return CI_IMG_SMP;
	}
	return CI_IMG_PLAIN;
}

const char *ci_run_token(void)
{
	return ci_run_buf[0] != '\0' ? ci_run_buf : NULL;
}

static const char *ci_image_name(void)
{
	switch (ci_image()) {
	case CI_IMG_RPMSG:
		return "rpmsg";
	case CI_IMG_AFE:
		return "afe";
	case CI_IMG_SMP:
		return "smp";
	default:
		return "plain";
	}
}

static const char *ci_expect_name(enum ci_expect e)
{
	switch (e) {
	case CI_EXPECT_REFUSED:
		return "refused";
	case CI_EXPECT_FAILS:
		return "fails";
	case CI_EXPECT_EL1_FAULT:
		return "el1-fault";
	case CI_EXPECT_CELL_RESET:
		return "cell-reset";
	case CI_EXPECT_GATE:
		return "gate";
	case CI_EXPECT_KNOWN:
		return "known";
	default:
		return "ran";
	}
}

/* Copies the value of "<key>=" up to the next blank into buf. */
static void ci_param_get(const char *key, char *buf, size_t size)
{
	size_t klen = strlen(key);
	const char *p = ci_param;

	buf[0] = '\0';
	while (*p != '\0') {
		while (*p == ' ') {
			p++;
		}
		if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
			size_t n = 0;

			p += klen + 1;
			while (p[n] != '\0' && p[n] != ' ' && n < size - 1) {
				buf[n] = p[n];
				n++;
			}
			buf[n] = '\0';
			return;
		}
		while (*p != '\0' && *p != ' ') {
			p++;
		}
	}
}

static void ci_read_param(void)
{
	uint8_t *va;

	/* Normal non-cacheable, read-only and execute-never. */
	k_mem_map_phys_bare(&va, DT_REG_ADDR(CI_PARAM_NODE), DT_REG_SIZE(CI_PARAM_NODE),
			    K_MEM_ARM_NORMAL_NC);
	for (size_t i = 0; i < sizeof(ci_param) - 1; i++) {
		char c = (char)va[i];

		/* A page nothing was loaded into holds whatever was there. */
		if (c != '\0' && (c < ' ' || c > '~')) {
			ci_param[0] = '\0';
			return;
		}
		ci_param[i] = c;
		if (c == '\0') {
			return;
		}
	}
	ci_param[sizeof(ci_param) - 1] = '\0';
}

static void ci_list(void)
{
	STRUCT_SECTION_FOREACH(ci_case, c) {
		if ((c->flags & ci_image()) == 0) {
			continue;
		}
		printk("ISOLATION CASE name=%s expect=%s window=%u by_name=%d needs_run=%d\n",
		       c->name, ci_expect_name(c->expect), c->window_s,
		       (c->flags & CI_BY_NAME) != 0, (c->flags & CI_NEEDS_RUN) != 0);
	}
}

void k_sys_fatal_error_handler(unsigned int reason, const struct arch_esf *esf)
{
	ARG_UNUSED(esf);

	printk("ISOLATION FAULT case=%s reason=%u\n", ci_case_name, reason);
	k_fatal_halt(reason);
}

int main(void)
{
	ci_read_param();
	ci_param_get("case", ci_case_buf, sizeof(ci_case_buf));
	ci_param_get("run", ci_run_buf, sizeof(ci_run_buf));

	STRUCT_SECTION_FOREACH(ci_case, c) {
		if (strcmp(c->name, ci_case_buf) != 0 || (c->flags & ci_image()) == 0) {
			continue;
		}
		ci_case_name = c->name;
		printk("ISOLATION START case=%s board=%s image=%s expect=%s window=%u "
		       "run=%s build=%s\n",
		       c->name, CONFIG_BOARD_TARGET, ci_image_name(),
		       ci_expect_name(c->expect), c->window_s,
		       ci_run_token() != NULL ? ci_run_token() : "-", CI_BUILD);
		if ((c->flags & CI_NEEDS_RUN) != 0 && ci_run_token() == NULL) {
			ci_end("no-run-token");
		}
		c->run();
		ci_end(NULL);
	}

	/* Lines stay under 200 characters: the string is cut at 64. */
	printk("ISOLATION START case=none board=%s image=%s build=%s param=\"%.64s\"\n",
	       CONFIG_BOARD_TARGET, ci_image_name(), CI_BUILD, ci_param);
	ci_list();
	ci_end("idle");
}
