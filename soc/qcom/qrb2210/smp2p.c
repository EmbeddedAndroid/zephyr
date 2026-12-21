/*
 * SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/cache.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <qcom_smem.h>
#include <qcom_smp2p.h>
#include "ramlog.h"
#include <hexagon_vm.h>

BUILD_ASSERT(IS_ENABLED(CONFIG_QCOM_SMP2P), "ADSP boot requires SMEM and SMP2P");

#define SMEM_CHANNEL   510U
#define SMEM_BASE      REGION(smem_region)
#define SMEM_SIZE      REGION_SIZE(smem_region)
#define SMP2P_READY    BIT(1)
#define SMP2P_STOP_ACK BIT(3)
#define SMP2P_STOP     BIT(0)

static const struct device *const link_dev = DEVICE_DT_GET(DT_NODELABEL(smp2p));

static int notify_linux(uint32_t value)
{
	return qcom_smp2p_update(link_dev, "slave-kernel", SMP2P_READY | SMP2P_STOP_ACK, value);
}

#if defined(CONFIG_MULTITHREADING) && defined(CONFIG_SYS_CLOCK_EXISTS)
static void check_stop(struct k_work *work)
{
	uint32_t state;

	if (qcom_smp2p_read(link_dev, "master-kernel", &state) == 0 && (state & SMP2P_STOP) &&
	    notify_linux(SMP2P_READY | SMP2P_STOP_ACK) == 0) {
		return;
	}
	k_work_reschedule(k_work_delayable_from_work(work), K_MSEC(20));
}

static K_WORK_DELAYABLE_DEFINE(stop_poll, check_stop);
#endif

#define REGION(label)      DT_REG_ADDR(DT_NODELABEL(label))
#define REGION_SIZE(label) DT_REG_SIZE(DT_NODELABEL(label))
#define RW                 (__HVM_LINEAR_R | __HVM_LINEAR_W)
#define RAM_PAGES          (REGION_SIZE(sram0) / MB(4))
#define SMEM_PAGES         (SMEM_SIZE / MB(1))

BUILD_ASSERT(IS_ALIGNED(REGION(sram0), MB(4)) && IS_ALIGNED(REGION_SIZE(sram0), MB(4)));
BUILD_ASSERT(IS_ALIGNED(SMEM_BASE, MB(1)) && IS_ALIGNED(SMEM_SIZE, MB(1)));

BUILD_ASSERT(IS_ALIGNED(REGION(tcsr), KB(64)) && REGION_SIZE(tcsr) == KB(128));
BUILD_ASSERT(IS_ALIGNED(REGION(qdsp6ss), MB(1)) && REGION_SIZE(qdsp6ss) == MB(1));
BUILD_ASSERT(IS_ALIGNED(REGION(ssc), MB(1)) && REGION_SIZE(ssc) == MB(1));
BUILD_ASSERT(IS_ALIGNED(REGION(adsp_shared), KB(4)) && REGION_SIZE(adsp_shared) == KB(4));
BUILD_ASSERT(REGION(lpass_ipc) - REGION(qdsp6ss) <= REGION_SIZE(qdsp6ss) - sizeof(uint32_t));

static int map_regions(void)
{
	static struct hexagon_linear_entry map[RAM_PAGES + SMEM_PAGES + 6] __aligned(8);
	struct hexagon_linear_entry *entry = map;

	/* The boot VM caps translations at 4 MiB. A larger entry would alias RAM. */
	for (size_t i = 0; i < RAM_PAGES; i++) {
		uintptr_t addr = REGION(sram0) + i * MB(4);

		hexagon_linear_entry_set(entry++, addr, addr, __HVM_LINEAR_SIZE_4MB,
					 RW | __HVM_LINEAR_X, __HEXAGON_C_WB_L2, 0);
	}

	/* Strong device attributes survive the second (offset) translation. */
	for (size_t i = 0; i < SMEM_PAGES; i++) {
		uintptr_t addr = SMEM_BASE + i * MB(1);

		hexagon_linear_entry_set(entry++, addr, addr, __HVM_LINEAR_SIZE_1MB, RW,
					 __HEXAGON_C_DEV, 0);
	}
	for (size_t i = 0; i < REGION_SIZE(tcsr) / KB(64); i++) {
		uintptr_t addr = REGION(tcsr) + i * KB(64);

		hexagon_linear_entry_set(entry++, addr, addr, __HVM_LINEAR_SIZE_64KB, RW,
					 __HEXAGON_C_DEV, 0);
	}
	hexagon_linear_entry_set(entry++, REGION(qdsp6ss), REGION(qdsp6ss), __HVM_LINEAR_SIZE_1MB,
				 RW, __HEXAGON_C_DEV, 0);
	hexagon_linear_entry_set(entry++, REGION(ssc), REGION(ssc), __HVM_LINEAR_SIZE_1MB, RW,
				 __HEXAGON_C_DEV, 0);
	hexagon_linear_entry_set(entry++, REGION(adsp_shared), REGION(adsp_shared),
				 __HVM_LINEAR_SIZE_4KB, RW, __HEXAGON_C_DEV, 0);
	if (sys_cache_data_flush_range(map, sizeof(map)) || hexagon_vm_cache_l2kill()) {
		return -EIO;
	}
	return hexagon_vm_newmap(map, VM_TRANS_TYPE_LINEAR, VM_TLB_INVALIDATE_TRUE);
}

static int qrb2210_map_init(void)
{
	/* SYS_INIT ignores return values. Never continue with cacheable MMIO. */
	if (map_regions() != 0) {
		k_panic();
	}
	return 0;
}

SYS_INIT(qrb2210_map_init, PRE_KERNEL_1, 0);

static int smp2p_ready(void)
{
	const struct device *smem = DEVICE_DT_GET(DT_NODELABEL(smem));
	const uint16_t local = DT_PROP(DT_NODELABEL(smp2p), qcom_local_pid);
	const uint16_t peer = DT_PROP(DT_NODELABEL(smp2p), qcom_remote_pid);
	volatile struct qrb2210_channel *channel;
	volatile void *data;
	size_t size;
	int ret;

	if (!device_is_ready(smem) || !device_is_ready(link_dev)) {
		return -ENODEV;
	}
	ret = qcom_smem_alloc(smem, local, peer, SMEM_CHANNEL, sizeof(*channel), &data);
	if (ret == -EEXIST) {
		ret = qcom_smem_get(smem, local, peer, SMEM_CHANNEL, &data, &size);
		if (ret == 0) {
			channel = data;
			if (size != sizeof(*channel) || channel->magic != QRB2210_LOG_MAGIC) {
				return -EBUSY;
			}
		}
	}
	if (ret != 0) {
		return ret;
	}
	qrb2210_log_init(data);

	/* Let Linux sample a low state before the ready edge after a warm restart. */
	ret = notify_linux(0);
	if (ret != 0) {
		return ret;
	}
	k_msleep(20);
	ret = notify_linux(SMP2P_READY);
	if (ret != 0) {
		return ret;
	}
#if defined(CONFIG_MULTITHREADING) && defined(CONFIG_SYS_CLOCK_EXISTS)
	k_work_schedule(&stop_poll, K_MSEC(20));
#endif
	return 0;
}

SYS_INIT(smp2p_ready, APPLICATION, 0);
