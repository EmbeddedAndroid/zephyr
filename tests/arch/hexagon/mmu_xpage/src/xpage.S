/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/toolchain.h>

GTEXT(xpage_probe)
.globl xpage_page_b

/*
 * uint32_t xpage_probe(uint32_t x): returns -x.
 *
 * The section owns two whole pages. The first packet is complete and ends
 * 12 bytes before the page boundary, the second packet straddles it, and
 * only its tail and the return live in the second page, so the second page
 * is cold when the straddling packet is first fetched. H2 fills ELR + 16
 * on a next-page miss, so the first packet starts more than 16 bytes
 * before the boundary for a miss reported against it to fill the wrong
 * page. The packets use no duplexable instructions so their size is fixed
 * at four words.
 */
	.section .text.hexagon_xpage, "ax", @progbits
	.p2align 12
	.skip 4096 - 28
xpage_probe:
	{
		r1 = xor(r1, r1)
		r3 = or(r3, r3)
		r5 = sub(r5, r5)
		r7 = and(r7, r7)
	}
	{
		r0 = sub(r1, r0)
		r10 = or(r10, r10)
		r12 = and(r12, r12)
		r14 = xor(r14, r14)
	}
xpage_page_b:
	{
		jumpr r31
	}
	.size xpage_probe, . - xpage_probe
	.p2align 12
