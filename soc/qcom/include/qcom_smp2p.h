/*
 * SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_SOC_QCOM_INCLUDE_QCOM_SMP2P_H_
#define ZEPHYR_SOC_QCOM_INCLUDE_QCOM_SMP2P_H_

#include <zephyr/device.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file
 * @brief Qualcomm SMP2P named state access.
 */

/**
 * @brief Poll a remote state word.
 * @param dev SMP2P device.
 * @param name Inbound entry name.
 * @param[out] value State observed at the peer.
 * @return Zero on success or negative errno.
 */
int qcom_smp2p_read(const struct device *dev, const char *name, uint32_t *value);

/**
 * @brief Update selected local bits and signal the peer.
 * @param dev SMP2P device.
 * @param name Outbound entry name.
 * @param mask Bits to replace.
 * @param value New bit values.
 * @return Zero on success or negative errno. A failed signal does not undo the write.
 */
int qcom_smp2p_update(const struct device *dev, const char *name, uint32_t mask, uint32_t value);

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_SOC_QCOM_INCLUDE_QCOM_SMP2P_H_ */
