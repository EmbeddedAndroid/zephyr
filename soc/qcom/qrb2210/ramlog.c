/*
 * SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk-hooks.h>
#include <zephyr/sys/libc-hooks.h>
#include <zephyr/sys/barrier.h>
#include "ramlog.h"

BUILD_ASSERT(sizeof(struct qrb2210_channel) == 4096);
BUILD_ASSERT(sizeof(CONFIG_QRB2210_ADSP_BUILD_ID) <= 64);

static volatile struct qrb2210_channel *log_channel;
static struct k_spinlock lock;

#ifdef CONFIG_QRB2210_ADSP_SHELL
static bool console_enabled;

void qrb2210_console_enable(void)
{
	K_SPINLOCK(&lock) {
		console_enabled = true;
	}
}

void qrb2210_console_put(uint8_t ch)
{
	K_SPINLOCK(&lock) {
		qrb2210_ring_put(ch);
	}
}
#endif

static int ramlog_out(int c)
{
	k_spinlock_key_t key = k_spin_lock(&lock);
	uint32_t n = log_channel->length;

	if (n < sizeof(log_channel->text)) {
		log_channel->text[n] = c;
		barrier_dsync_fence_full();
		log_channel->length = n + 1;
	}
#ifdef CONFIG_QRB2210_ADSP_SHELL
	if (console_enabled) {
		qrb2210_ring_put(c);
	}
#endif
	k_spin_unlock(&lock, key);
	return c;
}

volatile void *qrb2210_ring_buffer(void)
{
	return log_channel ? log_channel->ring : NULL;
}

void qrb2210_log_init(volatile struct qrb2210_channel *channel)
{
	static const volatile char guest[] = "QRB2210:" CONFIG_QRB2210_ADSP_BUILD_ID;
	const size_t prefix = sizeof("QRB2210:") - 1;

	channel->magic = 0;
	barrier_dsync_fence_full();
	channel->length = 0;
	channel->ring[0] = 0;
	for (size_t i = 0; i < sizeof(guest) - prefix; ++i) {
		channel->guest[i] = guest[prefix + i];
	}
	log_channel = channel;
	if (IS_ENABLED(CONFIG_PRINTK)) {
		__printk_hook_install(ramlog_out);
	}
	__stdout_hook_install(ramlog_out);
	barrier_dsync_fence_full();
	channel->magic = QRB2210_LOG_MAGIC;
	barrier_dsync_fence_full();
}
