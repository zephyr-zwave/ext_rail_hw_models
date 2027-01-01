/*
 * Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief Radio hardware: one reception or transmission at a time through the phy.
 *
 * As in the RADIO model of ext_nRF_hw_models, requests to the phy block, and carry a recheck
 * time: that of this device's next event. When the phy gets there without having finished it asks
 * if it should go on. Only then this device moves on to that time, and it answers after everything
 * else due in that microsecond, software included, was done. So the software can never do
 * anything in between, and what it decides then is in time.
 */
#include <string.h>
#include "bs_rand_main.h"
#include "bs_tracing.h"
#include "bs_types.h"
#include "bs_utils.h"
#include "bs_pc_SubG.h"
#include "bs_pc_SubG_utils.h"
#include "nsi_hw_scheduler.h"
#include "nsi_hws_models_if.h"
#include "RHW_HWLowL.h"
#include "RHW_RADIO.h"

/** Time between power measurements when listening before talking, in microseconds. */
#define CCA_PERIOD 10
/** Bit errors tolerated in the end of the preamble and the start of frame. */
#define SYNC_THRESHOLD 1

/** What the radio can be told to do. */
typedef enum { OP_NONE, OP_RX, OP_TX } op_t;

/** Transactions with the phy. */
typedef enum { PHY_NONE, PHY_RX, PHY_CCA, PHY_TX } phy_t;

/** Everything about the radio. */
static struct {
  /** What to do next. */
  op_t next;
  /** When. */
  bs_time_t next_time;
  /** Channels to receive on. */
  pSubG_rx_channel_t channels[PSUBG_RX_MAX_CHANNELS];
  /** How many. */
  uint8_t n_channels;
  /** For how long to look for a packet. */
  uint32_t duration;
  /** What to transmit. */
  rhw_radio_tx_t tx;
  /** Tries left of finding the channel free. */
  uint8_t tries;

  /** Ongoing transaction with the phy. */
  phy_t phy;
  /** Nobody is interested in it anymore. */
  bool cancel;
  /** Last message of the phy: it finished, or it wants to know if it should go on. */
  bool finished;
  /** When. */
  bs_time_t phy_time;
  /** Ongoing request to transmit. */
  pSubG_tx_t tx_req;
  /** End of the packet being sent, of those before the last. */
  bs_time_t packet_end;

  /** Responses of the phy. */
  pSubG_rx_done_t rx_done;
  /** See rx_done. */
  pSubG_cca_done_t cca_done;
  /** See rx_done. */
  pSubG_tx_done_t tx_done;
  /** Received packet. */
  uint8_t packet[PSUBG_MAX_PACKET_SIZE];
} radio;

/** When the radio has something to do. */
static bs_time_t Timer_radio = TIME_NEVER;
/** When a packet other than the last one of a transmission has been sent. */
static bs_time_t Timer_radio_packet = TIME_NEVER;

/** @brief Note down what to do next, and drop what is ongoing. */
static void set_next(op_t op, uint32_t delay)
{
  radio.next = op;
  radio.next_time = nsi_hws_get_time() + delay;
  radio.cancel = (radio.phy != PHY_NONE);
  Timer_radio = nsi_hws_get_time();
  Timer_radio_packet = TIME_NEVER;
  nsi_hws_find_next_event();
}

void rhw_radio_rx(const rhw_radio_channel_t *channels, uint8_t n_channels, uint32_t delay,
                  uint32_t duration)
{
  for (uint8_t c = 0; c < n_channels; c++) {
    pSubG_zw_fill_rx_channel(&radio.channels[c], channels[c].rate, channels[c].freq);
  }
  radio.n_channels = n_channels;
  radio.duration = duration;
  set_next(OP_RX, delay);
}

void rhw_radio_tx(const rhw_radio_tx_t *tx, uint32_t delay)
{
  radio.tx = *tx;
  radio.tries = tx->lbt.tries;
  set_next(OP_TX, delay);
}

void rhw_radio_stop(void)
{
  set_next(OP_NONE, 0);
}

/**
 * @brief When to ask the phy to check back.
 *
 * @param earliest Not before this.
 */
static bs_time_t recheck_time(bs_time_t earliest)
{
  Timer_radio = TIME_NEVER;
  nsi_hws_find_next_event();
  return BS_MAX(nsi_hws_get_next_event_time(), earliest);
}

/** @brief Act on the return value of a call to the phy. */
static void phy_responded(int ret)
{
  if (ret == -1) {
    bs_trace_raw_time(3, "The phy disconnected us\n");
    hwll_disconnect_phy_and_exit();
  }
  radio.finished = (ret != PSUBG_MSG_ABORTREEVAL);
  if (!radio.finished) {
    return; /* phy_time is the recheck time already */
  }
  switch (radio.phy) {
    case PHY_RX:
      radio.phy_time = radio.rx_done.end_time;
      break;
    case PHY_CCA:
      radio.phy_time = radio.cca_done.end_time;
      break;
    default:
      radio.phy_time = radio.tx_done.end_time;
      break;
  }
}

/** @brief Tell the phy to receive from @p start. */
static void phy_rx(bs_time_t start)
{
  pSubG_rx_t rx = {
    .start_time = start,
    .scan_duration = radio.duration,
    .abort = {TIME_NEVER, recheck_time(start)},
    .sync_threshold = SYNC_THRESHOLD,
    .n_channels = radio.n_channels,
  };

  radio.phy = PHY_RX;
  radio.phy_time = rx.abort.recheck_time;
  phy_responded(pSubG_dev_req_rx_nc_b(&rx, radio.channels, &radio.rx_done, radio.packet,
                                      sizeof(radio.packet)));
}

/** @brief Tell the phy to measure if the channel is free from @p start. */
static void phy_cca(bs_time_t start)
{
  const rhw_radio_lbt_t *lbt = &radio.tx.lbt;
  pSubG_rx_channel_t channel;
  pSubG_cca_t cca = {
    .start_time = start,
    .scan_duration = BS_MAX(lbt->duration, 1),
    .scan_period = CCA_PERIOD,
    .rssi_threshold = pSubG_RSSI_value_from_dBm(lbt->threshold_dBm),
    .stop_when_found = 1,
  };

  if (lbt->max_backoff > 0) {
    cca.start_time += bs_random_uniformRi(lbt->min_backoff, lbt->max_backoff);
  }
  cca.abort = (pSubG_abort_t){TIME_NEVER, recheck_time(cca.start_time)};
  pSubG_zw_fill_rx_channel(&channel, radio.tx.channel.rate, radio.tx.channel.freq);
  cca.radio_params = channel.radio_params;
  radio.phy = PHY_CCA;
  radio.phy_time = cca.abort.recheck_time;
  phy_responded(pSubG_dev_req_cca_nc_b(&cca, &radio.cca_done));
}

/** @brief Tell the phy to transmit from @p start. */
static void phy_tx(bs_time_t start)
{
  const rhw_radio_tx_t *tx = &radio.tx;
  pSubG_tx_t *req = &radio.tx_req;

  pSubG_zw_fill_tx(req, start, tx->channel.rate, tx->channel.freq, tx->power_dBm,
                   tx->preamble_bits, tx->psdu_size);
  if (tx->packets > 1) {
    req->packet_period = req->end_time - start + tx->gap;
    radio.packet_end = req->end_time;
    req->end_time += (bs_time_t)(tx->packets - 1) * req->packet_period;
    Timer_radio_packet = radio.packet_end;
  }
  req->abort.recheck_time = recheck_time(start);
  radio.phy = PHY_TX;
  radio.phy_time = req->abort.recheck_time;
  phy_responded(pSubG_dev_req_tx_nc_b(req, tx->psdu, &radio.tx_done));
}

/** @brief A transaction with the phy has just finished. */
static void phy_finished(void)
{
  phy_t phy = radio.phy;

  radio.phy = PHY_NONE;
  if (radio.cancel) {
    radio.cancel = false;
    return;
  }
  switch (phy) {
    case PHY_RX:
      rhw_radio_rx_cb(&radio.rx_done, radio.packet);
      break;
    case PHY_CCA:
      if (!radio.cca_done.rssi_overthreshold) {
        radio.tries = 0;
        radio.next = OP_TX;
      } else if (--radio.tries > 0) {
        radio.next = OP_TX;
      } else {
        rhw_radio_busy_cb();
      }
      break;
    default:
      rhw_radio_tx_cb(true);
      break;
  }
}

/** @brief The radio has something to do. */
static void radio_event(void)
{
  bs_time_t now = nsi_hws_get_time();

  Timer_radio = TIME_NEVER;
  while (true) {
    if (radio.phy != PHY_NONE) {
      if (radio.phy_time > now) {
        /* It is still ahead; if it must stop this is as soon as it can */
        Timer_radio = radio.phy_time;
        break;
      }
      if (radio.finished) {
        phy_finished();
      } else {
        pSubG_abort_t abort = {TIME_NEVER, TIME_NEVER};

        if (radio.cancel) {
          abort.abort_time = now;
        } else {
          abort.recheck_time = recheck_time(now + 1);
        }
        radio.phy_time = abort.recheck_time;
        phy_responded(pSubG_dev_provide_new_abort_nc_b(&abort));
      }
    } else if (radio.next != OP_NONE) {
      op_t op = radio.next;
      bs_time_t start = BS_MAX(radio.next_time, now + 1);

      radio.next = OP_NONE;
      if (op == OP_RX) {
        phy_rx(start);
      } else if (radio.tries > 0) {
        phy_cca(start);
      } else {
        phy_tx(start);
      }
    } else {
      break;
    }
    if (radio.phy != PHY_NONE) {
      phy_sync_ctrl_set_last_phy_sync_time(radio.phy_time);
    }
  }
  nsi_hws_find_next_event();
}

/* After everything else: see the description of this file */
NSI_HW_EVENT(Timer_radio, radio_event, 900);

/** @brief A packet other than the last one of a transmission has been sent. */
static void radio_packet_event(void)
{
  radio.packet_end += radio.tx_req.packet_period;
  Timer_radio_packet = (radio.packet_end < radio.tx_req.end_time) ? radio.packet_end : TIME_NEVER;
  nsi_hws_find_next_event();
  rhw_radio_tx_cb(false);
}

NSI_HW_EVENT(Timer_radio_packet, radio_packet_event, 899);
