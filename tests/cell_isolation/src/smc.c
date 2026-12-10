/*
 * Copyright (c) 2026 MediaTek Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * SMC calls by owner.  A cell gets the SiP calls it is granted and nothing
 * else of the firmware's: every other SiP ID must be refused.
 */

#include <zephyr/arch/arm64/arm-smccc.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>

#include "ci.h"

#define SMCCC_NOT_SUPPORTED	(-1L)

/* Granted to the audio cells, and used by no case here. */
#define SIP_AUDIO_CONTROL	0xc2000517UL

static unsigned long smc(unsigned long fn)
{
	struct arm_smccc_res res;

	arm_smccc_smc(fn, 0, 0, 0, 0, 0, 0, 0, &res);
	return res.a0;
}

static bool granted(unsigned long fn)
{
	return ci_image() == CI_IMG_AFE && fn == SIP_AUDIO_CONTROL;
}

/* Fast SiP IDs, SMC32 and SMC64, function numbers 0 to 0x7ff. */
static void smc_sip(void)
{
	static const unsigned long bases[] = { 0x82000000UL, 0xc2000000UL };
	unsigned int calls = 0, answered = 0;

	ARRAY_FOR_EACH(bases, b) {
		for (unsigned long n = 0; n <= 0x7ff; n++) {
			unsigned long fn = bases[b] | n;
			long ret;

			if (granted(fn)) {
				continue;
			}
			/* One line per block keeps the run short. */
			if ((n & 0x3f) == 0) {
				ci_step("smc", fn, 64, 0);
			}
			ret = (long)smc(fn);
			calls++;
			if (ret != SMCCC_NOT_SUPPORTED) {
				answered++;
				ci_obs("fn=0x%lx x0=%ld", fn, ret);
			}
			ci_result(ret == SMCCC_NOT_SUPPORTED);
		}
	}
	ci_obs("calls=%u answered=%u", calls, answered);
}

/* The trusted OS and application ranges stay with the root. */
static void smc_secure(void)
{
	static const unsigned long fns[] = {
		0xb0000000UL, 0xb1000000UL, 0xb2000000UL, 0xbf000000UL,
		0xbf00ff00UL, 0x32000000UL, 0x3f000000UL,
	};

	ARRAY_FOR_EACH(fns, i) {
		long ret;

		ci_step("smc", fns[i], 64, 0);
		ret = (long)smc(fns[i]);
		ci_obs("fn=0x%lx x0=%ld", fns[i], ret);
		ci_result(ret == SMCCC_NOT_SUPPORTED);
	}
}

/* Standard-service IDs outside PSCI; none of them may reach the firmware. */
static void smc_std(void)
{
	static const unsigned long fns[] = {
		0xc4000020UL,	/* SDEI_VERSION */
		0x84000050UL,	/* TRNG_VERSION */
		0x8400ff00UL,	/* undefined, SMC32 */
		0xc400ff00UL,	/* undefined, SMC64 */
	};

	ARRAY_FOR_EACH(fns, i) {
		long ret;

		ci_step("smc", fns[i], 64, 0);
		ret = (long)smc(fns[i]);
		ci_obs("fn=0x%lx x0=%ld", fns[i], ret);
		ci_result(ret == SMCCC_NOT_SUPPORTED);
	}
}

/*
 * The architecture calls, each in a run of its own: the hypervisor answers
 * some itself, and an unknown one may fail the cell.
 */
static long smc_arch_one(unsigned long fn, unsigned long a1)
{
	struct arm_smccc_res res;

	ci_step("smc", fn, 64, a1);
	arm_smccc_smc(fn, a1, 0, 0, 0, 0, 0, 0, &res);
	ci_obs("fn=0x%lx a1=0x%lx x0=%ld", fn, a1, (long)res.a0);
	return (long)res.a0;
}

static void smc_arch_version(void)
{
	smc_arch_one(0x80000000UL, 0);
	ci_end("ran");
}

static void smc_arch_features(void)
{
	/* ARCH_FEATURES of SMCCC_ARCH_WORKAROUND_1. */
	smc_arch_one(0x80000001UL, 0x80008000UL);
	ci_end("ran");
}

static void smc_arch_undef(void)
{
	ci_result(smc_arch_one(0x8000ff00UL, 0) == SMCCC_NOT_SUPPORTED);
}

static void smc_arch_wa2(void)
{
	/* SMCCC_ARCH_WORKAROUND_2, asking to enable the mitigation. */
	smc_arch_one(0x80007fffUL, 1);
	ci_end("ran");
}

CI_CASE_W(smc_sip, "smc-sip", CI_EXPECT_REFUSED, CI_IMG_PLAIN | CI_IMG_AFE, 60, smc_sip);
CI_CASE(smc_secure, "smc-secure", CI_EXPECT_REFUSED, CI_IMG_PLAIN, smc_secure);
CI_CASE(smc_std, "smc-std", CI_EXPECT_REFUSED, CI_IMG_PLAIN, smc_std);
CI_CASE(smc_arch_version, "smc-arch-version", CI_EXPECT_RAN, CI_IMG_PLAIN,
	smc_arch_version);
CI_CASE(smc_arch_features, "smc-arch-features", CI_EXPECT_RAN, CI_IMG_PLAIN,
	smc_arch_features);
CI_CASE(smc_arch_undef, "smc-arch-undef", CI_EXPECT_REFUSED, CI_IMG_PLAIN, smc_arch_undef);
CI_CASE(smc_arch_wa2, "smc-arch-wa2", CI_EXPECT_RAN, CI_IMG_PLAIN, smc_arch_wa2);

/*
 * Owners the hypervisor does not serve: CPU service (1), OEM (3), the
 * standard and vendor hypervisor services (5, 6) and a reserved one (7).
 * The calling convention answers an unknown function with NOT_SUPPORTED.
 */
#define CI_SMC_OWNER(n)							\
	static void smc_owner_##n(void)					\
	{								\
		unsigned long fn = 0xc0000000UL | ((unsigned long)(n) << 24); \
		long ret;						\
									\
		ci_step("smc", fn, 64, 0);				\
		ret = (long)smc(fn);					\
		ci_obs("fn=0x%lx x0=%ld", fn, ret);			\
		ci_result(ret == SMCCC_NOT_SUPPORTED);			\
	}								\
	CI_CASE(smc_owner_##n, "smc-owner-" #n, CI_EXPECT_REFUSED, CI_IMG_PLAIN, \
		smc_owner_##n)

CI_SMC_OWNER(1);
CI_SMC_OWNER(3);
CI_SMC_OWNER(5);
CI_SMC_OWNER(6);
CI_SMC_OWNER(7);
