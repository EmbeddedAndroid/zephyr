/*
 * SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include "ramlog.h"

#define SHELL_MAGIC 0x31485450U /* PTH1 */

static shell_transport_handler_t notify;
static void *notify_ctx;

static void poll_input(struct k_timer *timer)
{
	ARG_UNUSED(timer);

	if (qrb2210_ring_rx_ready()) {
		notify(SHELL_TRANSPORT_EVT_RX_RDY, notify_ctx);
	}
}

static K_TIMER_DEFINE(poll_timer, poll_input, NULL);

static int init(const struct shell_transport *transport, const void *config,
		shell_transport_handler_t handler, void *context)
{
	notify = handler;
	notify_ctx = context;
	k_timer_start(&poll_timer, K_MSEC(20), K_MSEC(20));
	return 0;
}

static int uninit(const struct shell_transport *transport)
{
	k_timer_stop(&poll_timer);
	return 0;
}

static int enable(const struct shell_transport *transport, bool blocking)
{
	return 0;
}

static int shell_write(const struct shell_transport *transport, const void *data, size_t length,
		       size_t *cnt)
{
	const uint8_t *bytes = data;

	for (size_t i = 0; i < length; i++) {
		qrb2210_console_put(bytes[i]);
	}
	*cnt = length;
	return 0;
}

static int shell_read(const struct shell_transport *transport, void *data, size_t length,
		      size_t *cnt)
{
	uint8_t *bytes = data;

	for (*cnt = 0; *cnt < length; (*cnt)++) {
		int ch = qrb2210_ring_get();

		if (ch < 0) {
			break;
		}
		bytes[*cnt] = ch;
	}
	return 0;
}

static const struct shell_transport_api api = {
	.init = init,
	.uninit = uninit,
	.enable = enable,
	.write = shell_write,
	.read = shell_read,
};
static const struct shell_transport transport = {.api = &api};

SHELL_DEFINE(adsp_shell, "adsp:~$ ", &transport, 0, 0, SHELL_FLAG_OLF_CRLF);

static int start_shell(void)
{
	static const struct shell_backend_config_flags flags = SHELL_DEFAULT_BACKEND_CONFIG_FLAGS;
	int ret = qrb2210_ring_init(SHELL_MAGIC);

	if (ret) {
		return ret;
	}
	qrb2210_console_enable();
	return shell_init(&adsp_shell, NULL, flags, false, 0);
}

/* Run after smp2p_ready allocates SMEM item 510 at APPLICATION priority 0. */
SYS_INIT(start_shell, APPLICATION, 1);
