/*
 * SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef QRB2210_RAMLOG_H_
#define QRB2210_RAMLOG_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define QRB2210_LOG_MAGIC 0x32305155U

struct qrb2210_channel {
	uint32_t magic;
	uint32_t length;
	char guest[64];
	char text[952];
	uint32_t ring[768];
};

/** Publish the guest ID and install the console hooks. */
void qrb2210_log_init(volatile struct qrb2210_channel *channel);
/** Return the shared ring area or NULL before log setup. */
volatile void *qrb2210_ring_buffer(void);

/** Reset both rings and publish the transport signature. */
int qrb2210_ring_init(uint32_t magic);
/** Queue a byte or return false when full. */
bool qrb2210_ring_put(uint8_t ch);
/** Read a byte or return -EAGAIN when empty. */
int qrb2210_ring_get(void);
/** Report whether the host has queued input. */
bool qrb2210_ring_rx_ready(void);
/** Serialize a shell byte with console output. */
void qrb2210_console_put(uint8_t ch);
/** Forward console output to the shell ring. */
void qrb2210_console_enable(void);

#endif
