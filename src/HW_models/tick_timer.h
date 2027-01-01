/*
 * Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief Tick timer: raises an interrupt at a given time.
 */
#ifndef RAIL_HW_MODELS_TICK_TIMER_H
#define RAIL_HW_MODELS_TICK_TIMER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Raise RHW_TIMER_IRQ once.
 *
 * @param deadline When, in microseconds of simulated time. Immediately if it has passed;
 *                 UINT64_MAX for never. It replaces that of a former call.
 */
void hwtimer_set_tick_one_shot(uint64_t deadline);

#ifdef __cplusplus
}
#endif

#endif
