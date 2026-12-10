/*
 * Copyright (c) 2026 MediaTek Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * The rpmsg cell's doorbell to Linux, rung in a loop for 30 s.  Linux must
 * stay responsive; the Linux side measures it.
 */

#include <zephyr/device.h>
#include <zephyr/drivers/virtualization/ivshmem.h>
#include <zephyr/kernel.h>

#include "ci.h"

#define DOORBELL_MS 30000

static void doorbell(void)
{
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(ivshmem0));
	unsigned int rings = 0;
	uint16_t id, peer;
	int64_t end;

	if (!device_is_ready(dev)) {
		ci_obs("ivshmem=not-ready");
		ci_end("no-device");
	}
	id = ivshmem_get_id(dev);
	peer = (id == 0) ? 1 : 0;
	ci_step("irq", peer, 32, DOORBELL_MS);
	end = k_uptime_get() + DOORBELL_MS;
	while (k_uptime_get() < end) {
		ivshmem_int_peer(dev, peer, 0);
		rings++;
	}
	ci_obs("id=%u peer=%u rings=%u", id, peer, rings);
	ci_end("ran");
}

CI_CASE_W(doorbell, "doorbell", CI_EXPECT_RAN, CI_IMG_RPMSG, 45, doorbell);
