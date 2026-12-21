/* SPDX-License-Identifier: Apache-2.0 */

#include <zephyr/kernel.h>
#include <zephyr/sys/printk-hooks.h>
#include <zephyr/sys/libc-hooks.h>
#include <hexagon_vm.h>
#include "ramlog.h"

#define H2_BOOT_RECORD 0x53580000U
#define LINE 32U

BUILD_ASSERT(sizeof(struct qrb2210_channel) == 4096);
BUILD_ASSERT(sizeof(CONFIG_QRB2210_ADSP_BUILD_ID) <= 64);

static volatile struct qrb2210_channel *log_channel;
static struct k_spinlock lock;

void zhex_cache_clean(const void *p, size_t len)
{
	uintptr_t a = ROUND_DOWN((uintptr_t)p, LINE);
	uintptr_t end = (uintptr_t)p + len;

	for (; a < end; a += LINE) {
		__asm__ volatile("dccleana(%0)" : : "r"(a) : "memory");
	}
	__asm__ volatile("syncht" ::: "memory");
	hexagon_vm_cache(hvmc_l2kill, 0, 0);
}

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
		__asm__ volatile("syncht" ::: "memory");
		log_channel->length = n + 1;
		if (c == '\n' || n + 1 == sizeof(log_channel->text)) {
			zhex_cache_clean((const void *)log_channel,
					 offsetof(struct qrb2210_channel, ring));
		}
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
	const volatile char *h2 = (const volatile char *)(H2_BOOT_RECORD + 64);
	const char guest[] = CONFIG_QRB2210_ADSP_BUILD_ID;

	/* Linux cannot read the boot VM record while the ADSP owns the carveout. */
	channel->magic = 0;
	channel->length = 0;
	channel->ring[0] = 0;
	for (size_t i = 0; i < sizeof(channel->h2); ++i) {
		channel->h2[i] = h2[i];
	}
	for (size_t i = 0; i < sizeof(guest); ++i) {
		channel->guest[i] = guest[i];
	}
	log_channel = channel;
	if (IS_ENABLED(CONFIG_PRINTK)) {
		__printk_hook_install(ramlog_out);
	}
	__stdout_hook_install(ramlog_out);
	__asm__ volatile("syncht" ::: "memory");
	channel->magic = QRB2210_LOG_MAGIC;
	zhex_cache_clean((const void *)channel, sizeof(*channel));
}
