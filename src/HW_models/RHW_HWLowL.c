/*
 * Copyright (c) 2017 Oticon A/S
 * Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
 *
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief Thin layer over the connection to the phy (derived from NRF_HWLowL.c of
 *        ext_nRF_hw_models).
 */
#include "bs_tracing.h"
#include "bs_pc_SubG.h"
#include "RHW_HWLowL.h"

/** There is no phy. */
static bool nosim;

void hwll_set_nosim(bool new_nosim)
{
  nosim = new_nosim;
}

void hwll_wait_for_phy_simu_time(bs_time_t phy_time)
{
  pb_wait_t wait = {.end = phy_time};

  if (nosim) {
    return;
  }
  if (pSubG_dev_req_wait_nc_b(&wait) != 0) {
    bs_trace_raw_manual_time(3, phy_time, "The phy disconnected us\n");
    hwll_disconnect_phy_and_exit();
  }
}

void hwll_sync_time_with_phy(bs_time_t d_t)
{
  /* Stay behind, for the radio may still start something now */
  hwll_wait_for_phy_simu_time((d_t == 0) ? 0 : d_t - 1);
}

int hwll_connect_to_phy(unsigned int d, const char *s, const char *p)
{
  return nosim ? 0 : pSubG_dev_initcom_nc(d, s, p);
}

void hwll_terminate_simulation(void)
{
  if (!nosim) {
    pSubG_dev_terminate_nc();
  }
}

void hwll_disconnect_phy(void)
{
  if (!nosim) {
    pSubG_dev_disconnect_nc();
  }
}

void hwll_disconnect_phy_and_exit(void)
{
  hwll_disconnect_phy();
  bs_trace_exit_line("\n");
}
