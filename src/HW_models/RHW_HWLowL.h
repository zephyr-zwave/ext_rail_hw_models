/*
 * Copyright (c) 2017 Oticon A/S
 * Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
 *
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief Thin layer over the connection to the phy (derived from NRF_HWLowL.h of
 *        ext_nRF_hw_models, with the same functions).
 *
 * shortcut: the device's clock is that of the phy, add a crystal model when a test needs clock drift.
 */
#ifndef RAIL_HW_MODELS_HWLOWL_H
#define RAIL_HW_MODELS_HWLOWL_H

#include <stdbool.h>
#include "bs_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Connect to the phy.
 *
 * @param d Number of this device in the phy.
 * @param s Simulation id.
 * @param p Phy id.
 * @return 0 when connected, -1 otherwise.
 */
int hwll_connect_to_phy(unsigned int d, const char *s, const char *p);

/** @brief Disconnect from the phy, and let the simulation go on without this device. */
void hwll_disconnect_phy(void);

/** @brief Disconnect from the phy and exit the program. */
void hwll_disconnect_phy_and_exit(void);

/** @brief Disconnect from the phy and ask it to end the simulation. */
void hwll_terminate_simulation(void);

/** @brief If @p new_nosim, do not connect to any phy; the radio must not be used then. */
void hwll_set_nosim(bool new_nosim);

/**
 * @brief Let the phy know that this device got to some time.
 *
 * Without this the phy, and with it all other devices, would wait for this one while its radio
 * is off.
 *
 * @param d_t The time.
 */
void hwll_sync_time_with_phy(bs_time_t d_t);

/** @brief Wait until the phy gets to @p phy_time. Only for before booting. */
void hwll_wait_for_phy_simu_time(bs_time_t phy_time);

#ifdef __cplusplus
}
#endif

#endif
