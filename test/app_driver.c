/*
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief Runs the real Zephyr driver for Z-Wave on RAIL, unmodified, on the models.
 *
 * What it needs of Zephyr comes from zephyr_shim/. The -role option is "send", to send a frame at
 * each rate, "echo" to send back what is received, or "beam" to check for one.
 */
#include <stdio.h>
#include <string.h>
#include <zephyr/drivers/zwave_radio.h>
#include <zephyr/kernel.h>
#include "bs_tracing.h"
#include "board.h"

/** Microseconds per millisecond. */
#define MS 1000
/** When a simulation ends. */
#define END (200 * MS)
/** Node to check for beams for. */
#define BEAM_NODE 5

struct k_work *shim_pending_work;

/** Received frame to send back. */
static uint8_t echo_frame[ZWAVE_RADIO_MAX_FRAME_SIZE];
/** Its length and channel. */
static struct zwave_radio_rx_frame echo_info;
/** There is one. */
static volatile unsigned int echo_pending;

/** @brief Do the pending work. */
static void do_work(void)
{
  struct k_work *work = shim_pending_work;

  shim_pending_work = NULL;
  if (work != NULL) {
    work->handler(work);
  }
}

/** @brief A frame was received. */
static void rx_cb(const struct device *dev, const struct zwave_radio_rx_frame *frame,
                  void *user_data)
{
  char hex[2 * ZWAVE_RADIO_MAX_FRAME_SIZE + 1] = "";

  (void)dev;
  (void)user_data;
  for (int i = 0; i < frame->len; i++) {
    sprintf(&hex[2 * i], "%02x", frame->psdu[i]);
  }
  bs_trace_raw_time(0, "RX FRAME channel %u rate R%u rssi %d %s\n", frame->channel,
                    frame->rate + 1, frame->rssi_dbm, hex);
  memcpy(echo_frame, frame->psdu, frame->len);
  echo_info = *frame;
  echo_pending = 1;
}

/** @brief Send a frame and print the result. */
static void send(uint8_t channel, enum zwave_radio_rate rate, const uint8_t *psdu, uint8_t len)
{
  int ret = zwave_radio_tx(&shim_device, channel, rate, psdu, len, ZWAVE_RADIO_TX_CCA);

  bs_trace_raw_time(0, "TX R%u: %d\n", rate + 1, ret);
}

int app_main(void)
{
  static const uint8_t frame[] = {0xDE, 0xAD, 0xBE, 0xEF, 1, 0x41, 2, 11, 3, 0x20};
  const char *role = runner_get_role();

  cpu_deferred_work = do_work;
  if (shim_device.init(&shim_device) != 0 || zwave_radio_start(&shim_device, rx_cb, NULL) != 0) {
    bs_trace_error_time_line("The driver did not start\n");
  }

  if (strcmp(role, "send") == 0) {
    for (int r = ZWAVE_RADIO_RATE_R1; r < ZWAVE_RADIO_RATE_COUNT; r++) {
      cpu_sleep_until((10 + r * 50) * MS);
      send((r == ZWAVE_RADIO_RATE_R3) ? 0 : 1, r, frame, sizeof(frame));
    }
  } else if (strcmp(role, "echo") == 0) {
    while (cpu_wait(&echo_pending, END - 20 * MS)) {
      echo_pending = 0;
      send(echo_info.channel, echo_info.rate, echo_frame, echo_info.len);
    }
  } else {
    static const int times[] = {5, 50, 400};

    (void)zwave_radio_stop(&shim_device);
    for (size_t i = 0; i < ARRAY_SIZE(times); i++) {
      struct zwave_radio_beam beam = {0};
      int ret;

      cpu_sleep_until(times[i] * MS);
      ret = zwave_radio_receive_beam(&shim_device, BEAM_NODE, &beam);
      bs_trace_raw_time(0, "BEAM %d node %u hash %02x\n", ret, beam.node_id, beam.home_id_hash);
    }
    if (zwave_radio_start(&shim_device, rx_cb, NULL) != 0) {
      bs_trace_error_time_line("The driver did not start again\n");
    }
    cpu_sleep_until(500 * MS);
  }
  cpu_sleep_until(END);
  (void)zwave_radio_stop(&shim_device);
  bs_trace_raw_time(0, "END\n");
  return 0;
}
