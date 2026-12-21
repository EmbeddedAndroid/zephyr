/*
 * SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT qcom_smp2p

#include <zephyr/drivers/mbox.h>
#include <qcom_smem.h>
#include <qcom_smp2p.h>
#include <zephyr/spinlock.h>
#include <string.h>
#include <zephyr/sys/barrier.h>

#define SMP2P_MAGIC     0x504d5324U /* "$SMP" */
#define SMP2P_MAX_ENTRY 16U

struct smp2p_config {
	const struct device *smem;
	struct mbox_dt_spec tx;
	uint16_t local;
	uint16_t peer;
	uint16_t items[2];
};

struct smp2p_data {
	struct k_spinlock lock;
	volatile struct smp2p_item *item[2];
	size_t item_bytes[2];
};

struct smp2p_item {
	uint32_t magic;
	uint32_t version_features;
	uint16_t local_pid;
	uint16_t remote_pid;
	uint16_t total_entries;
	uint16_t valid_entries;
	uint32_t flags;
	struct {
		char name[16];
		uint32_t value;
	} entries[];
};

static int find_entry(const struct device *dev, bool outbound, const char *name,
		      volatile uint32_t **word)
{
	const struct smp2p_config *cfg = dev->config;
	struct smp2p_data *priv = dev->data;
	volatile struct smp2p_item *item;
	size_t bytes;
	uint16_t count;
	uint16_t total;
	uint8_t version;

	if (!name || !*name || strlen(name) >= sizeof(item->entries[0].name)) {
		return -EINVAL;
	}
	K_SPINLOCK(&priv->lock) {
		item = priv->item[outbound];
		bytes = priv->item_bytes[outbound];
	}
	if (item == NULL) {
		volatile void *data;
		int ret = qcom_smem_get(cfg->smem, cfg->local, cfg->peer, cfg->items[outbound],
					&data, &bytes);

		if (ret < 0) {
			return ret;
		}
		item = data;
		/* SMEM allocations remain at the same address for the life of the link. */
		K_SPINLOCK(&priv->lock) {
			priv->item[outbound] = item;
			priv->item_bytes[outbound] = bytes;
		}
	}
	if (bytes < sizeof(*item)) {
		return -EINVAL;
	}
	version = item->version_features & 0xff;
	if (item->magic != SMP2P_MAGIC || (version != 1 && version != 2) ||
	    item->local_pid != (outbound ? cfg->local : cfg->peer) ||
	    item->remote_pid != (outbound ? cfg->peer : cfg->local)) {
		return -EINVAL;
	}
	count = item->valid_entries;
	total = item->total_entries;
	if (count > total || total > SMP2P_MAX_ENTRY ||
	    total * sizeof(item->entries[0]) > bytes - sizeof(*item)) {
		return -EINVAL;
	}
	barrier_dmem_fence_full();
	for (size_t i = 0; i < count; i++) {
		/* The entry name lives in device memory. Avoid unaligned string loads. */
		for (size_t j = 0; j < sizeof(item->entries[i].name); j++) {
			if (item->entries[i].name[j] != name[j]) {
				break;
			}
			if (!name[j]) {
				*word = &item->entries[i].value;
				return 0;
			}
		}
	}
	return -ENOENT;
}

int qcom_smp2p_read(const struct device *dev, const char *name, uint32_t *value)
{
	volatile uint32_t *word;
	int ret;

	if (value == NULL) {
		return -EINVAL;
	}
	ret = find_entry(dev, false, name, &word);
	if (ret == 0) {
		*value = *word;
	}
	return ret;
}

int qcom_smp2p_update(const struct device *dev, const char *name, uint32_t mask, uint32_t value)
{
	const struct smp2p_config *cfg = dev->config;
	struct smp2p_data *priv = dev->data;
	volatile uint32_t *word;
	int ret = find_entry(dev, true, name, &word);

	if (ret != 0) {
		return ret;
	}
	K_SPINLOCK(&priv->lock) {
		*word = (*word & ~mask) | (value & mask);
		barrier_dsync_fence_full();
	}
	return mbox_send_dt(&cfg->tx, NULL);
}

static int smp2p_init(const struct device *dev)
{
	const struct smp2p_config *cfg = dev->config;

	return device_is_ready(cfg->smem) && device_is_ready(cfg->tx.dev) ? 0 : -ENODEV;
}

#define SMP2P_DEFINE(n)                                                                            \
	BUILD_ASSERT(DT_INST_PROP_LEN(n, qcom_smem) == 2);                                         \
	BUILD_ASSERT(DT_INST_PROP(n, qcom_local_pid) <= UINT16_MAX);                               \
	BUILD_ASSERT(DT_INST_PROP(n, qcom_remote_pid) <= UINT16_MAX);                              \
	BUILD_ASSERT(DT_INST_PROP(n, qcom_local_pid) != DT_INST_PROP(n, qcom_remote_pid));         \
	BUILD_ASSERT(DT_INST_PROP_BY_IDX(n, qcom_smem, 0) <= UINT16_MAX &&                         \
		     DT_INST_PROP_BY_IDX(n, qcom_smem, 1) <= UINT16_MAX);                          \
	static struct smp2p_data smp2p_data_##n;                                                   \
	static const struct smp2p_config smp2p_config_##n = {                                      \
		.smem = DEVICE_DT_GET(DT_INST_PHANDLE(n, qcom_smem_provider)),                     \
		.tx = MBOX_DT_SPEC_INST_GET(n, tx),                                                \
		.local = DT_INST_PROP(n, qcom_local_pid),                                          \
		.peer = DT_INST_PROP(n, qcom_remote_pid),                                          \
		.items = DT_INST_PROP(n, qcom_smem),                                               \
	};                                                                                         \
	DEVICE_DT_INST_DEFINE(n, smp2p_init, NULL, &smp2p_data_##n, &smp2p_config_##n,             \
			      POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEVICE, NULL);

DT_INST_FOREACH_STATUS_OKAY(SMP2P_DEFINE)
