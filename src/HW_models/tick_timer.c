/*
 * Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief Tick timer: raises an interrupt at a given time.
 *
 * It provides the part of the API of native_simulator's own timer model (nsi_timer_model.h) which
 * Zephyr's native_sim system timer driver uses, but raising RHW_TIMER_IRQ in this interrupt
 * controller.
 */
#include "bs_types.h"
#include "irq_ctrl.h"
#include "nsi_hw_scheduler.h"
#include "nsi_hws_models_if.h"
#include "RHW_config.h"
#include "tick_timer.h"

/** When the next interrupt is due. */
static bs_time_t Timer_tick = TIME_NEVER;

void hwtimer_set_tick_one_shot(uint64_t deadline)
{
  uint64_t now = nsi_hws_get_time();

  Timer_tick = (deadline < now) ? now : deadline;
  nsi_hws_find_next_event();
}

/** @brief The time came. */
static void tick_timer_reached(void)
{
  Timer_tick = TIME_NEVER;
  nsi_hws_find_next_event();
  hw_irq_ctrl_set_irq(0, RHW_TIMER_IRQ);
}

NSI_HW_EVENT(Timer_tick, tick_timer_reached, 100);
