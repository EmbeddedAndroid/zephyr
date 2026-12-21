/*
 * SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/sys/barrier.h>
#include <zephyr/sys/util.h>

#include <ramlog.h>

#define RING_SIZE 1024U

/* Host and DSP never write the same cache line. */
struct ring {
	uint32_t head;
	uint8_t pad_head[124];
	uint32_t tail;
	uint8_t pad_tail[124];
	uint8_t data[RING_SIZE];
	uint8_t pad_data[128];
};

struct transport {
	uint32_t magic;
	char build[64];
	uint8_t pad[60];
	struct ring rx;
	struct ring tx;
};

BUILD_ASSERT(sizeof(CONFIG_QRB2210_ADSP_BUILD_ID) <= 64);

BUILD_ASSERT(offsetof(struct transport, tx) == 1536);
BUILD_ASSERT(sizeof(struct transport) <= sizeof(((struct qrb2210_channel *)0)->ring));

static volatile struct transport *transport_page;

int qrb2210_ring_init(uint32_t magic)
{
	static const char id[] = CONFIG_QRB2210_ADSP_BUILD_ID;

	transport_page = qrb2210_ring_buffer();
	if (!transport_page) {
		return -ENODEV;
	}
	/* Publish the identifier only after resetting both rings. */
	transport_page->magic = 0;
	barrier_dsync_fence_full();
	transport_page->rx.head = 0;
	transport_page->rx.tail = 0;
	transport_page->tx.head = 0;
	transport_page->tx.tail = 0;
	/* Write byte-by-byte to Device memory so clang cannot emit unaligned stores. */
	for (size_t i = 0; i < sizeof(id); i++) {
		transport_page->build[i] = id[i];
	}
	barrier_dmem_fence_full();
	transport_page->magic = magic;
	barrier_dsync_fence_full();
	return 0;
}

bool qrb2210_ring_rx_ready(void)
{
	return transport_page != NULL && transport_page->rx.head != transport_page->rx.tail;
}

bool qrb2210_ring_put(uint8_t ch)
{
	volatile struct ring *tx = &transport_page->tx;
	uint32_t head = tx->head;

	if (head - tx->tail >= RING_SIZE) {
		return false;
	}
	tx->data[head % RING_SIZE] = ch;
	barrier_dsync_fence_full();
	tx->head = head + 1;
	barrier_dsync_fence_full();
	return true;
}

int qrb2210_ring_get(void)
{
	volatile struct ring *rx = &transport_page->rx;
	uint32_t tail = rx->tail;
	uint8_t ch;

	if (rx->head == tail) {
		return -EAGAIN;
	}
	barrier_dmem_fence_full();
	ch = rx->data[tail % RING_SIZE];
	barrier_dmem_fence_full();
	rx->tail = tail + 1;
	barrier_dsync_fence_full();
	return ch;
}
