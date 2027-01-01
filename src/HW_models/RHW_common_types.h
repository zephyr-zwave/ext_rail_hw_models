/*
 * Copyright (c) 2023 Nordic Semiconductor ASA
 * Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
 *
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief Types shared between the models (from ext_nRF_hw_models).
 */
#ifndef RAIL_HW_MODELS_COMMON_TYPES_H
#define RAIL_HW_MODELS_COMMON_TYPES_H

#include <stdbool.h>
#include <stdint.h>

/** Interrupt of a peripheral instance. */
struct rhw_irq_mapping {
  /** Interrupt controller instance. */
  int cntl_inst;
  /** Interrupt line. */
  unsigned int int_nbr;
};

#endif
