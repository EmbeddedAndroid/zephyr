/*
 * SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

int main(void)
{
	printk("UNO Q ADSP ready %s\n", CONFIG_QRB2210_ADSP_BUILD_ID);
	printk("UNO Q ADSP running\n");
	return 0;
}
