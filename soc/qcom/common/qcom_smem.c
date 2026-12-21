/*
 * SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT qcom_smem

#include <limits.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/hwspinlock.h>
#include <qcom_smem.h>
#include <zephyr/sys/barrier.h>

struct smem_config {
	DEVICE_MMIO_ROM;
	size_t toc;
	struct hwspinlock_dt_spec lock;
};

struct smem_data {
	DEVICE_MMIO_RAM;
};

#define SMEM_LOCK_TIMEOUT_US 10000U
#define SMEM_TOC_MAGIC       0x434f5424U /* "$TOC" */
#define SMEM_PART_MAGIC      0x54525024U /* "$PRT" */
#define SMEM_CANARY          0xa5a5U

struct ptable_entry {
	uint32_t offset;
	uint32_t size;
	uint32_t flags;
	uint16_t host0;
	uint16_t host1;
	uint32_t cacheline;
	uint32_t reserved[7];
};

struct ptable {
	uint32_t magic;
	uint32_t version;
	uint32_t num_entries;
	uint32_t reserved[5];
	struct ptable_entry entry[];
};

struct part_header {
	uint32_t magic;
	uint16_t host0;
	uint16_t host1;
	uint32_t size;
	uint32_t offset_free_uncached;
	uint32_t offset_free_cached;
	uint32_t reserved[3];
};

struct private_entry {
	uint16_t canary;
	uint16_t item;
	uint32_t size;
	uint16_t padding_data;
	uint16_t padding_hdr;
	uint32_t reserved;
};

struct partition {
	volatile struct part_header *header;
	uint32_t used;
	uint32_t limit;
};

static bool find_partition(const struct device *dev, uint16_t local, uint16_t peer,
			   struct partition *part)
{
	const struct smem_config *cfg = dev->config;
	uintptr_t base = DEVICE_MMIO_GET(dev);
	const volatile struct ptable *pt = (const volatile struct ptable *)(base + cfg->toc);
	uint32_t num_entries = pt->num_entries;

	if (pt->magic != SMEM_TOC_MAGIC || pt->version != 1 || num_entries > 32) {
		return false;
	}
	for (uint32_t i = 0; i < num_entries; i++) {
		const volatile struct ptable_entry *e = &pt->entry[i];
		volatile struct part_header *ph;
		uint32_t offset = e->offset;
		uint32_t size = e->size;
		uint16_t host0 = e->host0;
		uint16_t host1 = e->host1;
		uint32_t free_uncached;
		uint32_t free_cached;

		if (!((host0 == local && host1 == peer) || (host0 == peer && host1 == local))) {
			continue;
		}
		if (!IS_ALIGNED(offset, 4) || offset > cfg->toc || size > cfg->toc - offset ||
		    size < sizeof(*ph)) {
			return false;
		}
		ph = (volatile struct part_header *)(base + offset);
		free_uncached = ph->offset_free_uncached;
		free_cached = ph->offset_free_cached;
		if (ph->magic == SMEM_PART_MAGIC && ph->size == size && ph->host0 == host0 &&
		    ph->host1 == host1 && free_cached <= size && IS_ALIGNED(free_uncached, 4) &&
		    free_uncached >= sizeof(*ph) && free_uncached <= free_cached) {
			part->header = ph;
			part->used = free_uncached;
			part->limit = free_cached;
			return true;
		}
	}
	return false;
}

static int find_item(const struct partition *part, uint16_t id, volatile void **data, size_t *bytes)
{
	uintptr_t p = (uintptr_t)part->header + sizeof(*part->header);
	uintptr_t end = (uintptr_t)part->header + part->used;

	while (p < end) {
		const volatile struct private_entry *pe = (const volatile void *)p;
		uint16_t padding_hdr;
		uint16_t padding_data;
		uint32_t size;

		if (end - p < sizeof(*pe) || pe->canary != SMEM_CANARY) {
			return -EINVAL;
		}
		p += sizeof(*pe);
		padding_hdr = pe->padding_hdr;
		if (padding_hdr > end - p) {
			return -EINVAL;
		}
		p += padding_hdr;
		size = pe->size;
		padding_data = pe->padding_data;
		if (!IS_ALIGNED(p, 4) || !IS_ALIGNED(size, 4) || size > end - p ||
		    padding_data >= size) {
			return -EINVAL;
		}
		if (pe->item == id) {
			*data = (volatile void *)p;
			*bytes = size - padding_data;
			return 0;
		}
		p += size;
	}
	return -ENOENT;
}

static int allocate(const struct partition *part, uint16_t id, size_t size, volatile void **data)
{
	volatile struct private_entry *pe;
	size_t available = part->limit - part->used;
	size_t aligned = ROUND_UP(size, 8);

	if (aligned < size || aligned > available || available - aligned < sizeof(*pe)) {
		return -ENOMEM;
	}
	pe = (volatile void *)((uintptr_t)part->header + part->used);
	pe->item = id;
	pe->size = aligned;
	pe->padding_data = aligned - size;
	pe->padding_hdr = 0;
	pe->reserved = 0;
	pe->canary = SMEM_CANARY;
	*data = pe + 1;
	barrier_dsync_fence_full();
	part->header->offset_free_uncached = part->used + sizeof(*pe) + aligned;
	return 0;
}

static int access_item(const struct device *dev, uint16_t local, uint16_t peer, uint16_t id,
		       volatile void **data, size_t *bytes, bool create)
{
	const struct smem_config *cfg = dev->config;
	struct partition part;
	k_spinlock_key_t key;
	size_t actual;
	bool done;
	int ret;

	if (local == peer || data == NULL || bytes == NULL) {
		return -EINVAL;
	}
	done = WAIT_FOR((ret = hw_spin_trylock(cfg->lock.dev, cfg->lock.id, &key)) != -EBUSY,
			SMEM_LOCK_TIMEOUT_US, arch_spin_relax());
	if (!done) {
		return -ETIMEDOUT;
	}
	if (ret != 0) {
		return ret;
	}
	if (!find_partition(dev, local, peer, &part)) {
		hw_spin_unlock(cfg->lock.dev, cfg->lock.id, key);
		return -ENODEV;
	}
	ret = find_item(&part, id, data, &actual);
	if (create) {
		if (ret == -ENOENT) {
			ret = allocate(&part, id, *bytes, data);
		} else if (ret == 0) {
			ret = -EEXIST;
		}
	} else if (ret == 0) {
		*bytes = actual;
	}
	hw_spin_unlock(cfg->lock.dev, cfg->lock.id, key);
	return ret;
}

int qcom_smem_get(const struct device *dev, uint16_t local, uint16_t peer, uint16_t id,
		  volatile void **data, size_t *bytes)
{
	return access_item(dev, local, peer, id, data, bytes, false);
}

int qcom_smem_alloc(const struct device *dev, uint16_t local, uint16_t peer, uint16_t id,
		    size_t size, volatile void **data)
{
	if (size == 0 || id < 8 || id >= 512) {
		return -EINVAL;
	}
	return access_item(dev, local, peer, id, data, &size, true);
}

static int smem_init(const struct device *dev)
{
	const struct smem_config *cfg = dev->config;

	DEVICE_MMIO_MAP(dev, K_MEM_CACHE_NONE);
	return device_is_ready(cfg->lock.dev) ? 0 : -ENODEV;
}

#define REGION(n) DT_INST_PHANDLE(n, memory_region)
#define SMEM_DEFINE(n)                                                                             \
	BUILD_ASSERT(DT_REG_SIZE(REGION(n)) >= KB(4) && DT_REG_SIZE(REGION(n)) <= INT_MAX);        \
	BUILD_ASSERT(IS_ALIGNED(DT_REG_ADDR(REGION(n)), 4));                                       \
	BUILD_ASSERT(IS_ALIGNED(DT_REG_SIZE(REGION(n)), 4));                                       \
	static struct smem_data smem_data_##n;                                                     \
	static const struct smem_config smem_config_##n = {                                        \
		DEVICE_MMIO_ROM_INIT(REGION(n)),                                                   \
		.toc = DT_REG_SIZE(REGION(n)) - KB(4),                                             \
		.lock = HWSPINLOCK_DT_SPEC_INST_GET(n),                                            \
	};                                                                                         \
	DEVICE_DT_INST_DEFINE(n, smem_init, NULL, &smem_data_##n, &smem_config_##n, POST_KERNEL,   \
			      CONFIG_KERNEL_INIT_PRIORITY_DEVICE, NULL);

DT_INST_FOREACH_STATUS_OKAY(SMEM_DEFINE)
