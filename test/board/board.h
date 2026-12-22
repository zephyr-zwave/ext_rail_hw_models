/*
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief A minimal simulated board for the tests: what an operating system and its board code
 *        would provide.
 */
#ifndef TEST_BOARD_H
#define TEST_BOARD_H

#include <stdbool.h>
#include <stdint.h>

/** Wait forever. */
#define CPU_FOREVER UINT64_MAX

/** @name In the embedded software (cpu.c) @{ */

/**
 * @brief Let time pass until the interrupt handlers make something true.
 *
 * @param flag Until this is not zero, or NULL.
 * @param timeout For how long at most, in microseconds, or @ref CPU_FOREVER.
 * @return Whether @p flag is not zero.
 */
bool cpu_wait(const volatile unsigned int *flag, uint64_t timeout);

/** @brief Sleep until some time, in microseconds from the start. */
void cpu_sleep_until(uint64_t time);

/** @brief The test: the software's main function, whose return value is the exit code. */
int app_main(void);

/** Called after each interrupt out of interrupt context, if not NULL. */
extern void (*cpu_deferred_work)(void);

/** @} */

/** @name In the simulator's runner (runner.c) @{ */

/** @brief Value of the -role option. */
const char *runner_get_role(void);

/** @brief Connect to the phy as the command line options say. */
void runner_connect(void);

/** @} */

#endif
