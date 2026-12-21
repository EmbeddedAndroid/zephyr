/*
 * SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: Apache-2.0
 */

#include <qcom_smem.h>
#include <zephyr/ztest.h>

static const struct device *const smem = DEVICE_DT_GET(DT_NODELABEL(smem));
static uint32_t *const pool = (uint32_t *)DT_REG_ADDR(DT_NODELABEL(pool));

static void init_partition(void)
{
	uint32_t *toc = pool + KB(4) / sizeof(*pool);

	memset(pool, 0, KB(8));
	toc[0] = 0x434f5424;
	toc[1] = 1;
	toc[2] = 1;
	toc[9] = KB(4);
	toc[11] = 2;
	pool[0] = 0x54525024;
	pool[1] = 2;
	pool[2] = KB(4);
	pool[3] = 32;
	pool[4] = KB(4);
}

ZTEST(qcom_ipc, test_partition)
{
	size_t bytes;
	volatile void *data;

	zassert_true(device_is_ready(smem));
	init_partition();
	zassert_equal(qcom_smem_alloc(smem, 0, 2, 7, 8, &data), -EINVAL);
	zassert_equal(qcom_smem_get(smem, 0, 1, 10, &data, &bytes), -ENODEV);
	zassert_equal(qcom_smem_get(smem, 0, 2, 10, &data, &bytes), -ENOENT);
	zassert_equal(qcom_smem_alloc(smem, 0, 2, 10, SIZE_MAX, &data), -ENOMEM);
	zassert_equal(qcom_smem_alloc(smem, 0, 2, 10, KB(4), &data), -ENOMEM);
	zassert_ok(qcom_smem_alloc(smem, 2, 0, 10, 13, &data));
	zassert_equal_ptr(data, &pool[12]);
	zassert_equal(qcom_smem_alloc(smem, 0, 2, 10, 9, &data), -EEXIST);
	zassert_ok(qcom_smem_get(smem, 0, 2, 10, &data, &bytes));
	zassert_equal(bytes, 13);
	zassert_equal(qcom_smem_get(smem, 0, 2, 10, &data, NULL), -EINVAL);
	zassert_equal(pool[3], 64);
	pool[10] = 17;
	zassert_equal(qcom_smem_get(smem, 0, 2, 10, &data, &bytes), -EINVAL);
	pool[3] = KB(4) + 4;
	zassert_equal(qcom_smem_get(smem, 0, 2, 10, &data, &bytes), -ENODEV);
	zassert_true(device_is_ready(smem));
	init_partition();
	pool[1024 + 8] = UINT32_MAX;
	zassert_equal(qcom_smem_get(smem, 0, 2, 10, &data, &bytes), -ENODEV);
}

ZTEST_SUITE(qcom_ipc, NULL, NULL, NULL, NULL, NULL);
