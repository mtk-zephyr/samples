/*
 * Copyright (c) 2026 MediaTek Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * MT8188 playback sample: DL8 → eTDM_OUT2, 16 channel, 48 kHz, 32-bit,
 * DSP-B.
 *
 * DL8 reaches the interconnect through the DL8_DL11 mux
 * (AFE_DAC_CON2 bit 0 = dl8), driving I046..I061 → O048..O063 = eTDM_OUT2.
 * The driver selects the mux internally at configure() time.
 *
 * eTDM_OUT2 runs as a standalone master here, generating its own BCK/WS on
 * the I2SO2 clock pins (114 MCK / 115 BCK / 116 WS / 117 D0).
 *
 * Concurrency:
 *   - DL8 + DL11 at ≤16 channels CAN run together: DL11 uses only its direct
 *     I022..I037 range (→ eTDM_OUT1) and leaves this mux to DL8.
 *   - DL8 + DL11 at 32 channels CANNOT: DL11 32ch needs this mux for its
 *     upper 16 channels, plus both eTDM ports.
 *
 * Each channel is filled with a distinct DC level so the channel mapping can
 * be identified on a scope / logic analyser.
 */

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/linker/devicetree_regions.h>
#include <zephyr/sys/printk.h>

#include <zephyr/drivers/audio/mt8188_afe.h>

#define SAMPLE_RATE 48000
#define CHANNELS    16
#define WORD_BYTES  4 /* 32-bit */
#define BUF_MS      100

#define BUF_FRAMES  (SAMPLE_RATE * BUF_MS / 1000)
#define BUF_SAMPLES (BUF_FRAMES * CHANNELS)
#define BUF_BYTES   (BUF_SAMPLES * WORD_BYTES)

/* DMA buffer lives in the dedicated dma_region (see the mtk-afe snippet), outside
 * zephyr,sram, so it is kept apart from the Zephyr image, stack and heap.
 */
static int32_t
	dma_buf[BUF_SAMPLES] Z_GENERIC_SECTION(LINKER_DT_NODE_REGION_NAME(DT_NODELABEL(dma_region)))
		__aligned(64);

int main(void)
{
	const struct device *dev;
	struct mt8188_afe_cfg cfg = {
		.rate = SAMPLE_RATE,
		.channels = CHANNELS,
		.word_size = 32,
		.fmt = MT8188_ETDM_FMT_DSPB,
		.data_mode = MT8188_ETDM_DATA_ONE_PIN,
		.mclk_freq = 256 * SAMPLE_RATE, /* 12.288 MHz, codec MCLK */
		.mclk_dir = MT8188_MCLK_DIR_OUT,
		.period_frames = SAMPLE_RATE / 100, /* 10 ms period */
	};
	int ret;

	dev = DEVICE_DT_GET(DT_NODELABEL(afe));
	if (!device_is_ready(dev)) {
		printk("AFE device not ready\n");
		return -ENODEV;
	}

	/* Per-channel DC level: channel n gets n << 24. */
	for (int f = 0; f < BUF_FRAMES; f++) {
		for (int ch = 0; ch < CHANNELS; ch++) {
			dma_buf[f * CHANNELS + ch] = (int32_t)((uint32_t)ch << 24);
		}
	}

	ret = mt8188_afe_configure(dev, MT8188_DL8, &cfg);
	if (ret != 0) {
		printk("configure failed: %d\n", ret);
		return ret;
	}

	/* Route DL8 → eTDM_OUT2 (driver selects DL8_DL11 mux = dl8) */
	ret = mt8188_afe_route(dev, MT8188_ROUTE_SRC_DL8, MT8188_ROUTE_DST_ETDM_OUT2);
	if (ret != 0) {
		printk("route failed: %d\n", ret);
		return ret;
	}

	/* Single CPU-address -> hardware-address conversion point: a non-flat
	 * mapping would only need changing here.
	 *
	 * The driver maps dma_region one to one, so the linker address already
	 * is the address the AFE needs. k_mem_phys_addr() is deliberately not
	 * used: its range assert only covers the kernel VM window, which this
	 * region sits outside.
	 */
	const uint32_t dma_buf_pa = (uint32_t)(uintptr_t)dma_buf;

	ret = mt8188_afe_set_buf(dev, MT8188_DL8, dma_buf_pa, BUF_BYTES);
	if (ret != 0) {
		printk("set_buf failed: %d\n", ret);
		return ret;
	}

	ret = mt8188_afe_start(dev, MT8188_DL8);
	if (ret != 0) {
		printk("start failed: %d\n", ret);
		return ret;
	}

	printk("MT8188 DL8 playback started: 48kHz 16ch 32-bit DSP-B\n");
	printk("  ch0-15 -> eTDM_OUT2 (O048-O063), via DL8_DL11 mux\n");

	while (1) {
		k_msleep(1000);

		/* get_cur returns a physical address */
		uint32_t ptr = mt8188_afe_get_cur(dev, MT8188_DL8);
		uint32_t offset = (ptr > dma_buf_pa) ? (ptr - dma_buf_pa) : 0;

		printk("playing... DMA offset 0x%05x / 0x%05x\n", offset, (uint32_t)BUF_BYTES);
	}

	return 0;
}
