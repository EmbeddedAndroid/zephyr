/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

BUILD_ASSERT(CONFIG_MMU_PAGE_SIZE == 4096, "xpage.S lays out 4 KiB pages");

uint32_t xpage_probe(uint32_t x);
extern const char xpage_page_b[];

/*
 * An instruction packet that crosses into a page with no TLB entry yet
 * must fault on the second page and resume, not loop on the first one.
 */
ZTEST(hexagon_mmu_xpage, test_cross_page_packet)
{
	uintptr_t b = (uintptr_t)xpage_page_b;

	zassert_equal(b & (CONFIG_MMU_PAGE_SIZE - 1), 4, "layout: %p", (void *)b);
	zassert_equal(xpage_probe(5), (uint32_t)-5);
}

ZTEST_SUITE(hexagon_mmu_xpage, NULL, NULL, NULL, NULL, NULL);
