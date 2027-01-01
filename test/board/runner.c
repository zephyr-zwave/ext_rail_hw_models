/*
 * Copyright (c) 2017-2018 Oticon A/S
 * Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
 *
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief The host side of the test board: command line, tracing, and keeping in sync with the phy.
 *
 * In Zephyr the board's bsim_args_runner.c does this; this is the minimum of it.
 */
#include <limits.h>
#include <stdarg.h>
#include "bs_cmd_line.h"
#include "bs_cmd_line_typical.h"
#include "bs_rand_main.h"
#include "bs_tracing.h"
#include "bs_types.h"
#include "nsi_hw_scheduler.h"
#include "nsi_hws_models_if.h"
#include "nsi_main.h"
#include "nsi_tasks.h"
#include "nsi_tracing.h"
#include "RHW_HWLowL.h"
#include "board.h"

/** The phy may be this behind of this device when it does not use the radio, in microseconds. */
#define MAX_RESYNC_OFFSET 1000000
/** The random seed is by default this plus the device number. */
#define DEFAULT_SEED 0x1000
/** Exit code after an error. */
#define EXIT_ERROR 255

/** Values of the command line options. */
static struct {
  BS_BASIC_DEVICE_OPTIONS_FIELDS
  /** What the test must do. */
  char *role;
} options;

/** BabbleSim's definitions of the typical options need a pointer with this name. */
#define args (&options)

/** When to tell the phy which time it is. */
static bs_time_t Timer_phy_sync = TIME_NEVER;
/** Exit code. */
static uint8_t exit_code;

const char *runner_get_role(void)
{
  return args->role;
}

/** @brief Set the trace level as soon as it is known. */
static void cmd_trace_lvl_found(char *argv, int offset)
{
  (void)argv;
  (void)offset;
  bs_trace_set_level(args->verb);
}

/** @brief Set the device number of the traces as soon as it is known. */
static void cmd_gdev_nbr_found(char *argv, int offset)
{
  (void)argv;
  (void)offset;
  bs_trace_set_prefix_dev(args->global_device_nbr);
}

void nsi_handle_cmd_line(int argc, char *argv[])
{
  static bs_args_struct_t args_struct[] = {
    ARG_TABLE_S_ID,
    ARG_TABLE_P_ID_2G4,
    ARG_TABLE_DEV_NBR,
    ARG_TABLE_GDEV_NBR,
    ARG_TABLE_VERB,
    ARG_TABLE_SEED,
    ARG_TABLE_COLOR,
    ARG_TABLE_NOCOLOR,
    ARG_TABLE_FORCECOLOR,
    {.option = "role", .name = "role", .type = 's', .dest = (void *)&args->role,
     .descript = "What this device does in the test"},
    ARG_TABLE_ENDMARKER
  };

  bs_args_set_defaults(args_struct);
  args->verb = 2;
  args->role = "";
  bs_args_parse_all_cmd_line(argc - 1, &argv[1], args_struct);
  if (args->s_id == NULL || args->device_nbr == UINT_MAX) {
    bs_trace_error_line("The simulation id (-s) and the device number (-d) must be set\n");
  }
  if (args->p_id == NULL) {
    args->p_id = "SubG";
  }
  bs_trace_set_prefix_dev(args->device_nbr);
  bs_random_init(args->rseed == UINT_MAX ? DEFAULT_SEED + args->device_nbr : args->rseed);
}

void runner_connect(void)
{
  if (hwll_connect_to_phy(args->device_nbr, args->s_id, args->p_id) != 0) {
    bs_trace_error_line("Could not connect to the phy\n");
  }
}

/** @brief Clean up after an error. */
static uint8_t clean_up(void)
{
  return nsi_exit_inner(exit_code);
}

/** @brief Set up tracing. */
static void trace_init(void)
{
  bs_trace_register_cleanup_function(clean_up);
  bs_trace_register_time_function(nsi_hws_get_time);
}

NSI_TASK(trace_init, PRE_BOOT_1, 0);

/** @brief Leave the simulation; the other devices go on. */
static void exit_hook(void)
{
  hwll_disconnect_phy();
}

NSI_TASK(exit_hook, ON_EXIT_PRE, 500);

void phy_sync_ctrl_set_last_phy_sync_time(bs_time_t time)
{
  Timer_phy_sync = time + MAX_RESYNC_OFFSET;
  nsi_hws_find_next_event();
}

/** @brief Tell the phy which time it is. */
static void phy_sync(void)
{
  hwll_sync_time_with_phy(nsi_hws_get_time());
  phy_sync_ctrl_set_last_phy_sync_time(nsi_hws_get_time());
}

NSI_HW_EVENT(Timer_phy_sync, phy_sync, 900);

/** @brief Start to synchronize with the phy. */
static void phy_sync_init(void)
{
  phy_sync_ctrl_set_last_phy_sync_time(0);
}

NSI_TASK(phy_sync_init, HW_INIT, 100);

void nsi_vprint_error_and_exit(const char *format, va_list vargs)
{
  exit_code = EXIT_ERROR;
  bs_trace_vprint(BS_TRACE_ERROR, NULL, 0, 0, BS_TRACE_AUTOTIME, 0, format, vargs);
  nsi_exit(exit_code); /* Not reached: tracing an error ends the program */
}

void nsi_vprint_warning(const char *format, va_list vargs)
{
  bs_trace_vprint(BS_TRACE_WARNING, NULL, 0, 0, BS_TRACE_AUTOTIME, 0, format, vargs);
}

void nsi_vprint_trace(const char *format, va_list vargs)
{
  bs_trace_vprint(BS_TRACE_RAW, NULL, 0, 2, BS_TRACE_AUTOTIME, 0, format, vargs);
}
