/*
 * SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT qcom_lpass_ipc

#include <zephyr/kernel.h>
#include <zephyr/drivers/mbox.h>
#include <zephyr/sys/barrier.h>
#include <zephyr/sys/sys_io.h>

struct lpass_config {
	DEVICE_MMIO_ROM;
};

struct lpass_data {
	DEVICE_MMIO_RAM;
};

static uint32_t lpass_channels(const struct device *dev)
{
	ARG_UNUSED(dev);

	return 32;
}

static int lpass_send(const struct device *dev, mbox_channel_id_t channel,
		      const struct mbox_msg *msg)
{
	if (channel >= lpass_channels(dev)) {
		return -EINVAL;
	}
	if (msg != NULL) {
		return -EMSGSIZE;
	}

	barrier_dsync_fence_full();
	sys_write32(BIT(channel), DEVICE_MMIO_GET(dev));
	barrier_dsync_fence_full();
	return 0;
}

static int lpass_mtu(const struct device *dev)
{
	ARG_UNUSED(dev);

	return 0;
}

static int lpass_init(const struct device *dev)
{
	DEVICE_MMIO_MAP(dev, K_MEM_CACHE_NONE);
	return 0;
}

static DEVICE_API(mbox, lpass_api) = {
	.send = lpass_send,
	.mtu_get = lpass_mtu,
	.max_channels_get = lpass_channels,
};

#define LPASS_DEFINE(n)                                                                            \
	BUILD_ASSERT(DT_INST_REG_SIZE(n) >= sizeof(uint32_t));                                     \
	static struct lpass_data lpass_data_##n;                                                   \
	static const struct lpass_config lpass_config_##n = {                                      \
		DEVICE_MMIO_ROM_INIT(DT_DRV_INST(n)),                                              \
	};                                                                                         \
	DEVICE_DT_INST_DEFINE(n, lpass_init, NULL, &lpass_data_##n, &lpass_config_##n,             \
			      POST_KERNEL, CONFIG_MBOX_INIT_PRIORITY, &lpass_api);

DT_INST_FOREACH_STATUS_OKAY(LPASS_DEFINE)
