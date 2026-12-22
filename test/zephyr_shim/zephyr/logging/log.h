/*
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief Stand-in for Zephyr's header: just what the radio driver uses.
 */
#ifndef ZEPHYR_SHIM_LOG_H
#define ZEPHYR_SHIM_LOG_H

#include "bs_tracing.h"

/** Nothing. */
#define LOG_MODULE_REGISTER(...) struct shim_unused
/** Errors. */
#define LOG_ERR(fmt, ...) bs_trace_raw_time(0, "LOG ERR " fmt "\n", ##__VA_ARGS__)
/** Warnings. */
#define LOG_WRN(fmt, ...) bs_trace_raw_time(0, "LOG WRN " fmt "\n", ##__VA_ARGS__)
/** The rest. */
#define LOG_DBG(fmt, ...) bs_trace_raw_time(4, "LOG DBG " fmt "\n", ##__VA_ARGS__)

#endif
