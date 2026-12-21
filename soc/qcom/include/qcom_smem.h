/*
 * SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_SOC_QCOM_INCLUDE_QCOM_SMEM_H_
#define ZEPHYR_SOC_QCOM_INCLUDE_QCOM_SMEM_H_

#include <zephyr/device.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file
 * @brief Qualcomm private shared memory partitions.
 */

/**
 * @brief Find an uncached item in a private SMEM partition.
 *
 * @param dev SMEM device.
 * @param local Local processor ID.
 * @param peer Remote processor ID.
 * @param id Item number.
 * @param[out] data Address of the item on success.
 * @param[out] bytes Item size excluding padding.
 * @return Zero on success, -ENOENT if absent or another negative errno.
 */
int qcom_smem_get(const struct device *dev, uint16_t local, uint16_t peer, uint16_t id,
		  volatile void **data, size_t *bytes);

/**
 * @brief Allocate a new uncached item in a private SMEM partition.
 *
 * @param dev SMEM device.
 * @param local Local processor ID.
 * @param peer Remote processor ID.
 * @param id Item number.
 * @param size Requested size in bytes.
 * @param[out] data Address of the new item on success.
 * @return Zero on success, -EEXIST if already allocated or another negative errno.
 */
int qcom_smem_alloc(const struct device *dev, uint16_t local, uint16_t peer, uint16_t id,
		    size_t size, volatile void **data);

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_SOC_QCOM_INCLUDE_QCOM_SMEM_H_ */
