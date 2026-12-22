/*
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief What a program needs from the RAIL model other than RAIL's own API.
 */
#ifndef SL_RAIL_MODEL_H
#define SL_RAIL_MODEL_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Interrupt handler of RAIL, which the software must run for the RHW_RAIL_IRQ interrupt.
 *
 * It calls the events callback which was given to sl_rail_init().
 *
 * @param arg Unused; it is there to be able to use the function as Zephyr interrupt handler.
 */
void sl_rail_model_isr(const void *arg);

#ifdef __cplusplus
}
#endif

#endif
