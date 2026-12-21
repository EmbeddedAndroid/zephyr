/*
 * SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT qcom_tcsr_mutex

#include <zephyr/kernel.h>
#include <zephyr/drivers/hwspinlock.h>
#include <zephyr/sys/barrier.h>
#include <zephyr/sys/sys_io.h>

struct tcsr_config {
	struct hwspinlock_driver_config common;
	DEVICE_MMIO_NAMED_ROM(base);
	uint32_t owner;
};

struct tcsr_data {
	DEVICE_MMIO_NAMED_RAM(base);
};

#define DEV_CFG(dev)  ((const struct tcsr_config *)(dev)->config)
#define DEV_DATA(dev) ((struct tcsr_data *)(dev)->data)

static mem_addr_t tcsr_reg(const struct device *dev, uint32_t id)
{
	return DEVICE_MMIO_NAMED_GET(dev, base) + id * KB(4);
}

static int tcsr_trylock(const struct device *dev, uint32_t id)
{
	mem_addr_t reg = tcsr_reg(dev, id);
	uint32_t owner = DEV_CFG(dev)->owner;

	sys_write32(owner, reg);
	barrier_dsync_fence_full();
	if (sys_read32(reg) != owner) {
		return -EBUSY;
	}
	barrier_dmem_fence_full();
	return 0;
}

static void tcsr_lock(const struct device *dev, uint32_t id)
{
	while (tcsr_trylock(dev, id) != 0) {
		arch_spin_relax();
	}
}

static void tcsr_unlock(const struct device *dev, uint32_t id)
{
	mem_addr_t reg = tcsr_reg(dev, id);

	if (sys_read32(reg) != DEV_CFG(dev)->owner) {
		return;
	}
	barrier_dsync_fence_full();
	sys_write32(0, reg);
	barrier_dsync_fence_full();
}

static int tcsr_init(const struct device *dev)
{
	DEVICE_MMIO_NAMED_MAP(dev, base, K_MEM_CACHE_NONE);
	return 0;
}

static DEVICE_API(hwspinlock, tcsr_api) = {
	.trylock = tcsr_trylock,
	.lock = tcsr_lock,
	.unlock = tcsr_unlock,
};

#define TCSR_DEFINE(n)                                                                             \
	BUILD_ASSERT(DT_INST_PROP(n, qcom_owner_id) > 0 &&                                         \
		     DT_INST_PROP(n, qcom_owner_id) <= 0xff);                                      \
	BUILD_ASSERT(DT_INST_PROP(n, num_locks) > 0 &&                                             \
		     DT_INST_PROP(n, num_locks) <= DT_INST_REG_SIZE(n) / KB(4));                   \
	HWSPINLOCK_SPINLOCK_ARRAY_DT_INST_DEFINE(n);                                               \
	static struct tcsr_data tcsr_data_##n;                                                     \
	static const struct tcsr_config tcsr_config_##n = {                                        \
		.common = HWSPINLOCK_COMMON_CONFIG_FROM_DT_INST(n),                                \
		DEVICE_MMIO_NAMED_ROM_INIT(base, DT_DRV_INST(n)),                                  \
		.owner = DT_INST_PROP(n, qcom_owner_id),                                           \
	};                                                                                         \
	DEVICE_DT_INST_DEFINE(n, tcsr_init, NULL, &tcsr_data_##n, &tcsr_config_##n, PRE_KERNEL_1,  \
			      CONFIG_HWSPINLOCK_INIT_PRIORITY, &tcsr_api);

DT_INST_FOREACH_STATUS_OKAY(TCSR_DEFINE)
