/*
 * Copyright (c) 2023 Nordic Semiconductor ASA
 *
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief Types shared between the models (from ext_nRF_hw_models).
 *
 * It keeps the file and type names of the nRF models, so that the code which boards have for
 * their interrupt controller works with both.
 */
#ifndef RAIL_HW_MODELS_COMMON_TYPES_H
#define RAIL_HW_MODELS_COMMON_TYPES_H

#include <stdbool.h>
#include <stdint.h>

/** Interrupt of a peripheral instance. */
struct nhw_irq_mapping {
  /** Interrupt controller instance. */
  int cntl_inst;
  /** Interrupt line. */
  unsigned int int_nbr;
};

#endif
