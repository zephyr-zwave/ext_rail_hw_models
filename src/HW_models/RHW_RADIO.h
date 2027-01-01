/*
 * Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief Radio hardware: one reception or transmission at a time through the phy.
 *
 * It is told what to do with rhw_radio_rx(), rhw_radio_tx() and rhw_radio_stop(), from either
 * software or hardware context. Each replaces whatever was ongoing, whose result is lost. It
 * calls the rhw_radio_*_cb() functions, which its user must provide, in hardware context.
 */
#ifndef RAIL_HW_MODELS_RADIO_H
#define RAIL_HW_MODELS_RADIO_H

#include <stdbool.h>
#include <stdint.h>
#include "bs_pc_SubG_types.h"
#include "bs_pc_SubG_zwave.h"

#ifdef __cplusplus
extern "C" {
#endif

/** A channel with one data rate. */
typedef struct {
  /** Center frequency, in Hz, including @ref PSUBG_ZW_R1_FREQ_OFFSET. */
  pSubG_freq_t freq;
  /** Data rate. */
  pSubG_zw_rate_t rate;
} rhw_radio_channel_t;

/** Listen before talk: repeated tries of finding the channel free. */
typedef struct {
  /** How many tries; 0 to transmit without listening. */
  uint8_t tries;
  /** The channel is busy with this power or more, in dBm. */
  int8_t threshold_dBm;
  /** For how long to listen in each try, in microseconds. */
  uint32_t duration;
  /** The wait before each try is between these two, in microseconds. */
  uint32_t min_backoff;
  /** See min_backoff. */
  uint32_t max_backoff;
} rhw_radio_lbt_t;

/** What to transmit. */
typedef struct {
  /** Channel and data rate. */
  rhw_radio_channel_t channel;
  /** Transmit power. */
  double power_dBm;
  /** Length of the preamble. */
  uint32_t preamble_bits;
  /** What goes after the start of frame, with frame check sequence if any. */
  uint8_t psdu[PSUBG_ZW_MAX_PSDU];
  /** Length of psdu. */
  uint16_t psdu_size;
  /** How many times to send it. */
  uint32_t packets;
  /** Silence between them, in microseconds. */
  uint32_t gap;
  /** Listen before talk. */
  rhw_radio_lbt_t lbt;
} rhw_radio_tx_t;

/** How long a receiver listens when it should not stop by itself. */
#define RHW_RADIO_FOREVER PSUBG_RX_SCAN_FOREVER

/**
 * @brief Receive one packet.
 *
 * @param channels Channels to hop over.
 * @param n_channels How many; up to PSUBG_RX_MAX_CHANNELS.
 * @param delay When to start, in microseconds from now.
 * @param duration For how long to look for a packet, or @ref RHW_RADIO_FOREVER.
 */
void rhw_radio_rx(const rhw_radio_channel_t *channels, uint8_t n_channels, uint32_t delay,
                  uint32_t duration);

/**
 * @brief Transmit.
 *
 * @param tx What.
 * @param delay When to start, in microseconds from now.
 */
void rhw_radio_tx(const rhw_radio_tx_t *tx, uint32_t delay);

/** @brief Stop whatever is ongoing. */
void rhw_radio_stop(void);

/**
 * @brief A reception ended.
 *
 * @param done How; the channel in it is an index of those given to rhw_radio_rx().
 * @param packet Its content.
 */
void rhw_radio_rx_cb(const pSubG_rx_done_t *done, const uint8_t *packet);

/**
 * @brief One of the packets was sent.
 *
 * @param last There are no more of them: the transmission ended.
 */
void rhw_radio_tx_cb(bool last);

/** @brief The transmission did not start, because the channel was busy in all tries. */
void rhw_radio_busy_cb(void);

/**
 * @brief The phy is now at some time, so there is no need to tell it for a while.
 *
 * The program which uses these models may provide it: see README.md.
 *
 * @param time The time.
 */
void phy_sync_ctrl_set_last_phy_sync_time(bs_time_t time);

#ifdef __cplusplus
}
#endif

#endif
