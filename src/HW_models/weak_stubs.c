/*
 * Copyright (c) 2023 Nordic Semiconductor ASA
 * Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
 *
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief What the integrating program may provide (from ext_nRF_hw_models).
 */
#include "bs_types.h"
#include "RHW_RADIO.h"

/** @brief Default for a program which does not synchronize with the phy periodically. */
__attribute__((weak)) void phy_sync_ctrl_set_last_phy_sync_time(bs_time_t time)
{
  (void)time;
}
