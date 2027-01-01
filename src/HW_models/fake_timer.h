/*
 * Copyright (c) 2017 Oticon A/S
 * Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef RAIL_HW_MODELS_FAKE_TIMER_H
#define RAIL_HW_MODELS_FAKE_TIMER_H

#include "bs_types.h"

#ifdef __cplusplus
extern "C"{
#endif

void rhw_fake_timer_wake_in_time(unsigned int inst, bs_time_t time);

#ifdef __cplusplus
}
#endif

#endif
