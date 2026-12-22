/*
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief Configuration of the models: one CPU, and the interrupt lines of the peripherals.
 *
 * It keeps the file and macro names of ext_nRF_hw_models, see NHW_common_types.h.
 */
#ifndef RAIL_HW_MODELS_CONFIG_H
#define RAIL_HW_MODELS_CONFIG_H

/** Interrupt controllers: one per CPU. */
#define NHW_INTCTRL_TOTAL_INST 1
/** Interrupt lines of each. */
#define NHW_INTCTRL_MAX_INTLINES 8

/** Interrupt of the tick timer. */
#define RHW_TIMER_IRQ 0
/** Interrupt of the radio, whose handler must be sl_rail_model_isr(). */
#define RHW_RAIL_IRQ 1
/** First of the interrupt lines which are free for the software; so are all after it. */
#define RHW_FIRST_SW_IRQ 2

/** Names of the interrupts, for the traces. */
#define NHW_INT_NAMES {{"TIMER", "RAIL", "SW0", "SW1", "SW2", "SW3", "SW4", "SW5"}}

/** Fake timers: one per CPU. */
#define NHW_FAKE_TIMER_TOTAL_INST 1
/** Interrupt controller they wake. */
#define NHW_FAKE_TIMER_INT_MAP {{0, 0}}

/** Tickers of the tests: one per CPU. */
#define NHW_BSTICKER_TOTAL_INST 1
/** Interrupt controller they wake. */
#define NHW_BSTICKER_TIMER_INT_MAP {{0, 0}}

#endif
