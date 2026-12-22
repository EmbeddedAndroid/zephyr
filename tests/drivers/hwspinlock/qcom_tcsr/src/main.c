/*
 * SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/drivers/hwspinlock.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/ztest.h>

ZTEST(qcom_tcsr, test_lock)
{
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(tcsr));
	mem_addr_t reg = DT_REG_ADDR(DT_NODELABEL(tcsr)) + KB(4);
	k_spinlock_key_t key;

	zassert_true(device_is_ready(dev));
	zassert_equal(hw_spinlock_get_max_id(dev), 1);
	zassert_equal(hw_spin_trylock(dev, 2, &key), -EINVAL);
	zassert_ok(hw_spin_trylock(dev, 1, &key));
	zassert_equal(sys_read32(reg), 7);
	hw_spin_unlock(dev, 1, key);
	zassert_equal(sys_read32(reg), 0);
	key = hw_spin_lock(dev, 1);
	zassert_equal(sys_read32(reg), 7);
	sys_write32(1, reg);
	hw_spin_unlock(dev, 1, key);
	zassert_equal(sys_read32(reg), 1);
	sys_write32(0, reg);
}

ZTEST_SUITE(qcom_tcsr, NULL, NULL, NULL, NULL, NULL);
