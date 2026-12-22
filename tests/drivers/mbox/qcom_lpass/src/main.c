/*
 * SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/drivers/mbox.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/ztest.h>

ZTEST(qcom_lpass, test_doorbell)
{
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(lpass));
	struct mbox_msg msg = {0};

	zassert_true(device_is_ready(dev));
	zassert_equal(mbox_mtu_get(dev), 0);
	zassert_equal(mbox_max_channels_get(dev), 32);
	zassert_equal(mbox_register_callback(dev, 0, NULL, NULL), -ENOSYS);
	zassert_equal(mbox_set_enabled(dev, 0, true), -ENOSYS);
	zassert_equal(mbox_send(dev, 32, NULL), -EINVAL);
	zassert_equal(mbox_send(dev, 5, &msg), -EMSGSIZE);
	zassert_ok(mbox_send(dev, 5, NULL));
	zassert_equal(sys_read32(DT_REG_ADDR(DT_NODELABEL(lpass))), BIT(5));
}

ZTEST_SUITE(qcom_lpass, NULL, NULL, NULL, NULL, NULL);
