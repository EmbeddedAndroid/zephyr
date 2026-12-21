/*
 * SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: Apache-2.0
 */

#include <qcom_smem.h>
#include <qcom_smp2p.h>
#include <zephyr/sys/sys_io.h>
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

ZTEST(qcom_ipc, test_peer)
{
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(smp2p));
	volatile void *data;
	volatile uint32_t *item;
	uint32_t value;

	zassert_true(device_is_ready(dev));
	zassert_true(device_is_ready(smem));
	init_partition();
	zassert_equal(qcom_smp2p_read(dev, "abc", &value), -ENOENT);
	zassert_ok(qcom_smem_alloc(smem, 2, 0, 10, 40, &data));
	item = data;
	item[0] = 0x504d5324;
	item[1] = 1;
	item[2] = 2 << 16;
	item[3] = BIT(16) | 1;
	item[5] = 0x636261;
	item[9] = 7;
	zassert_equal(qcom_smp2p_read(dev, "ab", &value), -ENOENT);
	zassert_ok(qcom_smp2p_read(dev, "abc", &value));
	zassert_equal(value, 7);
	zassert_equal(qcom_smp2p_read(dev, "abc", NULL), -EINVAL);
	pool[1024] = 0;
	zassert_ok(qcom_smp2p_read(dev, "abc", &value));
	pool[1024] = 0x434f5424;
	item[3]++;
	zassert_equal(qcom_smp2p_read(dev, "abc", &value), -EINVAL);
	item[3]--;
	item[1]++;
	zassert_ok(qcom_smp2p_read(dev, "abc", &value));
	item[1]++;
	zassert_equal(qcom_smp2p_read(dev, "abc", &value), -EINVAL);
	item[1] = 1;
	item[2] = 2;
	zassert_equal(qcom_smp2p_read(dev, "abc", &value), -EINVAL);
	zassert_ok(qcom_smem_alloc(smem, 2, 0, 11, 40, &data));
	memcpy((void *)data, (const void *)item, 40);
	item = data;
	sys_write32(0, DT_REG_ADDR(DT_NODELABEL(lpass)));
	zassert_ok(qcom_smp2p_update(dev, "abc", BIT(1), 0));
	zassert_equal(item[9], 5);
	zassert_equal(sys_read32(DT_REG_ADDR(DT_NODELABEL(lpass))), BIT(6));
}

ZTEST_SUITE(qcom_ipc, NULL, NULL, NULL, NULL, NULL);
