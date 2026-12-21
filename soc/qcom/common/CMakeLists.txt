# SPDX-FileCopyrightText: Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
# SPDX-License-Identifier: Apache-2.0

zephyr_library()
zephyr_include_directories(../include)
zephyr_library_sources_ifdef(CONFIG_QCOM_SMEM qcom_smem.c)
zephyr_library_sources_ifdef(CONFIG_QCOM_SMP2P qcom_smp2p.c)
