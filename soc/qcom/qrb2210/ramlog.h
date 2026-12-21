/* SPDX-License-Identifier: Apache-2.0 */
#ifndef QRB2210_RAMLOG_H_
#define QRB2210_RAMLOG_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define QRB2210_LOG_MAGIC 0x31305155U

struct qrb2210_channel {
	uint32_t magic;
	uint32_t length;
	char h2[64];
	char guest[64];
	char text[888];
	uint32_t ring[768];
};

void qrb2210_log_init(volatile struct qrb2210_channel *channel);
volatile void *qrb2210_ring_buffer(void);
void zhex_cache_clean(const void *p, size_t len);

int qrb2210_ring_init(uint32_t magic);
bool qrb2210_ring_put(uint8_t ch);
int qrb2210_ring_get(void);
void qrb2210_console_put(uint8_t ch);
void qrb2210_console_enable(void);

#endif
