/*
 * Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief Software which uses the RAIL model, making the calls a Z-Wave radio driver makes, in the
 *        same order.
 *
 * It prints what happens, for run_tests.sh to check. The -role option selects what it does; see
 * the table at the end.
 */
#include <stdio.h>
#include <string.h>
#include "sl_rail.h"
#include "sl_rail_util_compatible_pa.h"
#include "sl_rail_zwave.h"
#include "bs_tracing.h"
#include "board.h"

/** Microseconds per millisecond. */
#define MS 1000
/** Size of the transmit FIFO, in bytes. */
#define TX_FIFO_BYTES 256
/** Words of memory for hopping: enough for RAIL's 4 channels. */
#define HOP_BUFFER_WORDS 1500
/** Channels of the EU region (5005 Table 3.1): R3, R2 and R1. */
#define EU_CHANNELS 3
/** The one of R2, which is the one with beams. */
#define EU_R2 1
/** Biggest frame without FCS (G.9959 Table 7-27). */
#define MAX_FRAME 168
/** When a simulation ends. */
#define END (200 * MS)
/** Threshold for a channel to be busy, in dBm (G.9959 clause 7.1.2.5.4). */
#define CCA_THRESHOLD (-80)
/** For how long to listen for that (G.9959 Table 7-27: aPhyTurnaroundTimeRXTX). */
#define CCA_DURATION (1 * MS)
/** Channels of a controlling device's region with Long Range: those, and that of LR1. */
#define LR_CHANNELS 4
/** Node which beams of Long Range are for. */
#define LR_BEAM_NODE 0x102
/** Transmit power in them. */
#define LR_BEAM_POWER 7
/** Preamble of an LR1 beam, in bits (5009 clause 5.3). */
#define LR_BEAM_PREAMBLE_BITS (8 * 8)
/** Biggest frame of Long Range without FCS. */
#define LR_MAX_FRAME 188
/** Longest transmission. */
#define TX_TIMEOUT (2000 * MS)
/** Longest brief check for beams. */
#define BEAM_TIMEOUT (200 * MS)
/** Preamble of an R2 beam, in bits (G.9959 Table 7-10). */
#define BEAM_PREAMBLE_BITS (20 * 8)
/** A continuous beam at R2 (G.9959 clause 8.1.3.12): 51 fragments of 4.8 ms are 245 ms. */
#define BEAM_REPETITIONS 50
/** First check of a sweep, within the beam. */
#define BEAM_SWEEP_START (30 * MS)
/** Two beam frames of 4.8 ms and gaps of 290 us, and less than a gap, which moves the phase. */
#define BEAM_SWEEP_STEP (2 * (4800 + 290) + 250)
/** Checks until the phase went through a whole frame. */
#define BEAM_SWEEP_CHECKS 21
/** Node which beams are for. */
#define BEAM_NODE 5
/** Hash of its network. */
#define BEAM_HASH 0x31

/** Stop the test if something fails. */
#define CHECK(x)                                                       \
  do {                                                                 \
    sl_rail_status_t status_ = (x);                                    \
    if (status_ != SL_RAIL_STATUS_NO_ERROR) {                          \
      bs_trace_error_time_line("%s: status %u\n", #x, (unsigned)status_); \
    }                                                                  \
  } while (0)

/** Print whether an invalid call is refused with the right status. */
#define EXPECT(x, status)                                                               \
  bs_trace_raw_time(0, "%s %s\n", ((x) == (status)) ? "REFUSED" : "NOT REFUSED", #x)

/** The radio. */
static sl_rail_handle_t handle = SL_RAIL_EFR32_HANDLE;
/** Its transmit FIFO. */
static sl_rail_fifo_buffer_align_t tx_fifo[TX_FIFO_BYTES / sizeof(sl_rail_fifo_buffer_align_t)];
/** Memory for hopping. */
static uint32_t hop_buffer[HOP_BUFFER_WORDS];
/** Channels to hop over. */
static sl_rail_rx_channel_hopping_config_entry_t hop_entries[SL_RAIL_NUM_ZWAVE_CHANNELS];
/** A transmission ended. */
static volatile unsigned int tx_done;
/** A check for beams ended. */
static volatile unsigned int beam_done;
/** Packets sent. */
static unsigned int sent;
/** Send each received frame back. */
static bool echo;
/** Channels to receive on. */
static uint8_t channels = EU_CHANNELS;
/** When the frame to send back ended. */
static sl_rail_time_t rx_end;

/** Back to receiving after everything. */
static const sl_rail_state_transitions_t to_rx = {SL_RAIL_RF_STATE_RX, SL_RAIL_RF_STATE_RX};

/** @brief Print the received frame. */
static void rx_event(void)
{
  sl_rail_scheduled_tx_config_t answer = {.mode = SL_RAIL_TIME_ABSOLUTE};
  sl_rail_rx_packet_info_t info;
  sl_rail_rx_packet_details_t details;
  uint8_t frame[LR_MAX_FRAME];
  char hex[2 * LR_MAX_FRAME + 1] = "";
  sl_rail_rx_packet_handle_t packet;

  packet = sl_rail_get_rx_packet_info(handle, SL_RAIL_RX_PACKET_HANDLE_NEWEST, &info);
  if (packet == SL_RAIL_RX_PACKET_HANDLE_INVALID ||
      info.packet_status != SL_RAIL_RX_PACKET_READY_SUCCESS || info.packet_bytes > LR_MAX_FRAME) {
    bs_trace_error_time_line("No packet\n");
  }
  CHECK(sl_rail_get_rx_packet_details(handle, packet, &details));
  CHECK(sl_rail_copy_rx_packet(handle, frame, &info));
  for (int i = 0; i < info.packet_bytes; i++) {
    sprintf(&hex[2 * i], "%02x", frame[i]);
  }
  bs_trace_raw_time(0, "RX FRAME channel %u rssi %d %s\n", details.channel, details.rssi_dbm, hex);

  if (echo) {
    sl_rail_write_tx_fifo(handle, frame, info.packet_bytes, true);
    details.time_received.total_packet_bytes = info.packet_bytes;
    CHECK(sl_rail_get_rx_time_frame_end(handle, &details));
    rx_end = details.time_received.packet_time;
    answer.when = rx_end - 1;
    EXPECT(sl_rail_start_scheduled_tx(handle, details.channel, SL_RAIL_TX_OPTIONS_DEFAULT, &answer,
                                      NULL),
           SL_RAIL_STATUS_INVALID_PARAMETER);
    answer.when = rx_end + SL_RAIL_ZWAVE_TIME_RX_TO_TX_US;
    CHECK(sl_rail_start_scheduled_tx(handle, details.channel, SL_RAIL_TX_OPTIONS_DEFAULT, &answer,
                                     NULL));
  }
}

/** @brief Events callback of RAIL. */
static void events_callback(sl_rail_handle_t rail_handle, sl_rail_events_t events)
{
  (void)rail_handle;
  if (events & SL_RAIL_EVENT_RX_PACKET_RECEIVED) {
    rx_event();
  }
  if (events & SL_RAIL_EVENT_RX_FRAME_ERROR) {
    bs_trace_raw_time(0, "RX ERROR\n");
  }
  if (events & SL_RAIL_EVENT_ZWAVE_BEAM) {
    sl_rail_zwave_beam_details_t beam;

    CHECK(sl_rail_zwave_get_rx_beam_details(handle, &beam));
    bs_trace_raw_time(0, "RX BEAM channel %u node %u hash %02x rssi %d power %u\n",
                      beam.channel_index, beam.node_id, beam.home_id_hash, beam.rssi_dbm,
                      beam.lr_tx_power);
    beam_done = 1;
  }
  if (events & SL_RAIL_EVENT_RX_CHANNEL_HOPPING_COMPLETE) {
    bs_trace_raw_time(0, "NO BEAM\n");
    beam_done = 1;
  }
  if (events & SL_RAIL_EVENTS_TX_COMPLETION) {
    if (events & SL_RAIL_EVENT_TX_PACKET_SENT) {
      sent++;
      if (echo) {
        bs_trace_raw_time(0, "ANSWERED IN %u us\n", sl_rail_get_time(handle) - rx_end);
      }
    }
    bs_trace_raw_time(0, "%s\n", (events & SL_RAIL_EVENT_TX_PACKET_SENT)    ? "TX SENT"
                                 : (events & SL_RAIL_EVENT_TX_CHANNEL_BUSY) ? "TX BUSY"
                                 : (events & SL_RAIL_EVENT_TX_ABORTED)      ? "TX ABORTED"
                                                                            : "TX ERROR");
    tx_done = 1;
  }
}

/** @brief Initialize RAIL. */
static void radio_init(void)
{
  const sl_rail_config_t config = {
    .events_callback = events_callback,
    .rx_packet_queue_entries = sl_rail_builtin_rx_packet_queue_entries,
    .p_rx_packet_queue = sl_rail_builtin_rx_packet_queue_ptr,
    .rx_fifo_bytes = sl_rail_builtin_rx_fifo_bytes,
    .p_rx_fifo_buffer = sl_rail_builtin_rx_fifo_ptr,
    .tx_fifo_bytes = sizeof(tx_fifo),
    .p_tx_fifo_buffer = tx_fifo,
  };
  const sl_rail_zwave_config_t zwave_config = {
    .options = SL_RAIL_ZWAVE_OPTION_PROMISCUOUS_MODE | SL_RAIL_ZWAVE_OPTION_DETECT_BEAM_FRAMES,
    .ack_config = {.ack_timeout_us = SL_RAIL_ZWAVE_MAX_ACK_TIMEOUT_US,
                   .rx_transitions = to_rx,
                   .tx_transitions = to_rx},
    .timings = {.idle_to_rx = SL_RAIL_ZWAVE_TIME_IDLE_TO_RX_US,
                .tx_to_rx = SL_RAIL_ZWAVE_TIME_TX_TO_RX_US,
                .idle_to_tx = SL_RAIL_ZWAVE_TIME_IDLE_TO_TX_US,
                .rx_to_tx = SL_RAIL_ZWAVE_TIME_RX_TO_TX_US},
  };
  sl_rail_handle_t second = SL_RAIL_EFR32_HANDLE;

  CHECK(sl_rail_init(&handle, &config, NULL));
  EXPECT(sl_rail_init(&second, &config, NULL), SL_RAIL_STATUS_INVALID_STATE);
  sl_rail_util_pa_init();
  CHECK(sl_rail_config_cal(handle, SL_RAIL_CAL_ALL));
  CHECK(sl_rail_config_events(handle, SL_RAIL_EVENTS_ALL,
                              SL_RAIL_EVENT_RX_PACKET_RECEIVED | SL_RAIL_EVENT_RX_FRAME_ERROR |
                                SL_RAIL_EVENTS_TX_COMPLETION | SL_RAIL_EVENT_CAL_NEEDED));
  CHECK(sl_rail_zwave_init(handle, &zwave_config));
  CHECK(sl_rail_zwave_config_region(handle, &sl_rail_zwave_region_eu));
  CHECK(sl_rail_zwave_perform_ir_cal(handle, NULL, false));
  CHECK(sl_rail_util_pa_post_init(handle, SL_RAIL_TX_PA_MODE_SUB_GHZ));
  CHECK(sl_rail_set_tx_transitions(handle, &to_rx));
  CHECK(sl_rail_set_rx_transitions(handle, &to_rx));
  CHECK(sl_rail_set_tx_power_dbm(handle, 0));
}

/** @brief Start to receive on all channels. */
static void radio_start(void)
{
  sl_rail_rx_channel_hopping_config_t hop = {
    .p_buffer = hop_buffer,
    .buffer_words = HOP_BUFFER_WORDS,
    .number_of_channels = channels,
    .p_entries = hop_entries,
  };

  CHECK(sl_rail_zwave_config_rx_channel_hopping(handle, &hop));
  CHECK(sl_rail_enable_rx_channel_hopping(handle, true, true));
  CHECK(sl_rail_start_rx(handle, 0, NULL));
}

/** @brief Stop the radio. */
static void radio_stop(void)
{
  CHECK(sl_rail_idle(handle, SL_RAIL_IDLE_ABORT, true));
  CHECK(sl_rail_enable_rx_channel_hopping(handle, false, true));
}

/** @brief Send a frame which starts with the channel number. */
static void send(uint8_t channel, uint8_t size, bool cca)
{
  const sl_rail_lbt_config_t lbt = {
    .lbt_tries = 1, .lbt_threshold_dbm = CCA_THRESHOLD, .lbt_duration_us = CCA_DURATION};
  uint8_t frame[LR_MAX_FRAME];

  for (int i = 0; i < size; i++) {
    frame[i] = channel + i;
  }
  tx_done = 0;
  if (sl_rail_write_tx_fifo(handle, frame, size, true) != size) {
    bs_trace_error_time_line("Could not write to the FIFO\n");
  }
  if (cca) {
    CHECK(sl_rail_start_cca_lbt_tx(handle, channel, SL_RAIL_TX_OPTIONS_DEFAULT, &lbt, NULL));
  } else {
    CHECK(sl_rail_start_tx(handle, channel, SL_RAIL_TX_OPTIONS_DEFAULT, NULL));
  }
  EXPECT(sl_rail_start_tx(handle, channel, SL_RAIL_TX_OPTIONS_DEFAULT, NULL),
         SL_RAIL_STATUS_INVALID_STATE);
}

/** @brief Send a frame on each channel, and receive the rest of the time. */
static void role_send(void)
{
  radio_start();
  for (uint8_t c = 0; c < EU_CHANNELS; c++) {
    cpu_sleep_until((10 + c * 50) * MS);
    send(c, 10, true);
    cpu_wait(&tx_done, TX_TIMEOUT);
  }
  cpu_sleep_until(160 * MS);
  send(0, MAX_FRAME, true);
  cpu_wait(&tx_done, TX_TIMEOUT);
  cpu_sleep_until(END);
  radio_stop();
}

/** @brief Receive. */
static void role_listen(void)
{
  radio_start();
  cpu_sleep_until(END);
  radio_stop();
}

/** @brief Send all received frames back. */
static void role_echo(void)
{
  echo = true;
  role_listen();
}

/** @brief Send a beam with RAIL's repeated transmissions. */
static void role_beam_tx(void)
{
  static const uint8_t beam[] = {0x55, BEAM_NODE, BEAM_HASH};
  const sl_rail_tx_repeat_config_t repeat = {.iterations = BEAM_REPETITIONS};

  cpu_sleep_until(10 * MS);
  sl_rail_write_tx_fifo(handle, beam, sizeof(beam), true);
  /* Without a fixed length RAIL looks for the length field, which a beam does not have */
  CHECK(sl_rail_start_tx(handle, EU_R2, SL_RAIL_TX_OPTION_REMOVE_CRC, NULL));
  cpu_wait(&tx_done, TX_TIMEOUT);
  tx_done = 0;
  sl_rail_set_fixed_length(handle, sizeof(beam));
  CHECK(sl_rail_set_tx_alt_preamble_length(handle, BEAM_PREAMBLE_BITS));
  CHECK(sl_rail_set_next_tx_repeat(handle, &repeat));
  CHECK(sl_rail_start_tx(handle, EU_R2,
                         SL_RAIL_TX_OPTION_REMOVE_CRC | SL_RAIL_TX_OPTION_RESEND |
                           SL_RAIL_TX_OPTION_ALT_PREAMBLE_LEN,
                         NULL));
  while (sent <= BEAM_REPETITIONS && cpu_wait(&tx_done, TX_TIMEOUT)) {
    tx_done = 0;
  }
  bs_trace_raw_time(0, "BEAM SENT %u\n", sent);
}

/** @brief Check briefly for a beam to @p node. */
static void beam_check(sl_rail_zwave_node_id_t node)
{
  const sl_rail_events_t events =
    SL_RAIL_EVENT_ZWAVE_BEAM | SL_RAIL_EVENT_RX_CHANNEL_HOPPING_COMPLETE;

  bs_trace_raw_time(0, "BEAM CHECK\n");
  beam_done = 0;
  CHECK(sl_rail_zwave_set_node_id(handle, node));
  CHECK(sl_rail_config_events(handle, events, events));
  CHECK(sl_rail_zwave_receive_beam(handle, NULL, NULL));
  if (!cpu_wait(&beam_done, BEAM_TIMEOUT)) {
    bs_trace_error_time_line("The check for beams did not end\n");
  }
  CHECK(sl_rail_config_events(handle, events, SL_RAIL_EVENTS_NONE));
  CHECK(sl_rail_idle(handle, SL_RAIL_IDLE_ABORT, true));
}

/** @brief Check briefly for a beam at some times, and then receive again. */
static void role_beam_rx(void)
{
  static const int times[] = {5, 50, 123, 200, 300};

  EXPECT(sl_rail_zwave_receive_beam(handle, NULL, NULL), SL_RAIL_STATUS_INVALID_STATE);
  radio_start();
  EXPECT(sl_rail_zwave_receive_beam(handle, NULL, NULL), SL_RAIL_STATUS_INVALID_CALL);
  radio_stop();

  for (size_t i = 0; i < sizeof(times) / sizeof(times[0]); i++) {
    cpu_sleep_until(times[i] * MS);
    /* The last but one is for another node */
    beam_check((times[i] == 200) ? BEAM_NODE + 1 : BEAM_NODE);
  }

  CHECK(sl_rail_zwave_config_region(handle, &sl_rail_zwave_region_eu));
  CHECK(sl_rail_set_rx_transitions(handle, &to_rx));
  radio_start();
  cpu_sleep_until(400 * MS);
  radio_stop();
}

/** @brief Check for a beam at every phase of its frames, also between them. */
static void role_beam_sweep(void)
{
  radio_start();
  radio_stop();
  for (int i = 0; i < BEAM_SWEEP_CHECKS; i++) {
    cpu_sleep_until(BEAM_SWEEP_START + i * BEAM_SWEEP_STEP);
    beam_check(BEAM_NODE);
  }
}

/** @brief Stop a transmission midway, and then receive and send again; and misuse RAIL. */
static void role_abort(void)
{
  sl_rail_rx_channel_hopping_config_t hop = {
    .p_buffer = hop_buffer, .number_of_channels = EU_CHANNELS, .p_entries = hop_entries};

  EXPECT(sl_rail_zwave_config_rx_channel_hopping(handle, &hop), SL_RAIL_STATUS_INVALID_PARAMETER);
  bs_trace_raw_time(0, "HOP BUFFER %u\n", hop.buffer_words);
  radio_start();
  EXPECT(sl_rail_zwave_perform_ir_cal(handle, NULL, false), SL_RAIL_STATUS_INVALID_CALL);
  cpu_sleep_until(10 * MS);
  send(0, MAX_FRAME, false);
  cpu_sleep_until(15 * MS);
  radio_stop();
  cpu_sleep_until(50 * MS);
  bs_trace_raw_time(0, "STATE %s\n",
                    sl_rail_get_radio_state(handle) == SL_RAIL_RF_STATE_IDLE ? "IDLE" : "NOT IDLE");
  radio_start();
  cpu_sleep_until(60 * MS);
  send(0, 10, false);
  cpu_wait(&tx_done, TX_TIMEOUT);
  cpu_sleep_until(END);
  radio_stop();
}

/** @brief Send a frame on both channels of an end device, and then a beam on the first one. */
static void role_lr_send(void)
{
  static const uint8_t beam[] = {0x55, LR_BEAM_POWER << 4 | LR_BEAM_NODE >> 8,
                                 LR_BEAM_NODE & 0xFF, BEAM_HASH};
  const sl_rail_tx_repeat_config_t repeat = {.iterations = BEAM_REPETITIONS};

  channels = 2;
  CHECK(sl_rail_zwave_config_region(handle, &sl_rail_zwave_region_eu_lr_3));
  radio_start();
  for (uint8_t c = 0; c < channels; c++) {
    cpu_sleep_until((10 + c * 50) * MS);
    send(c, LR_MAX_FRAME, true);
    cpu_wait(&tx_done, TX_TIMEOUT);
  }
  cpu_sleep_until(100 * MS);
  sl_rail_write_tx_fifo(handle, beam, sizeof(beam), true);
  sl_rail_set_fixed_length(handle, sizeof(beam));
  CHECK(sl_rail_set_tx_alt_preamble_length(handle, LR_BEAM_PREAMBLE_BITS));
  CHECK(sl_rail_set_next_tx_repeat(handle, &repeat));
  CHECK(sl_rail_start_tx(handle, 0,
                         SL_RAIL_TX_OPTION_REMOVE_CRC | SL_RAIL_TX_OPTION_RESEND |
                           SL_RAIL_TX_OPTION_ALT_PREAMBLE_LEN,
                         NULL));
  cpu_sleep_until(END);
  radio_stop();
}

/** @brief Receive as a controlling device does, with Long Range on one channel. */
static void role_lr_listen(void)
{
  channels = LR_CHANNELS;
  CHECK(sl_rail_zwave_config_region(handle, &sl_rail_zwave_region_eu_lr_1));
  role_listen();
}

/** @brief Receive as an end device, and check briefly for a beam. */
static void role_lr_beam(void)
{
  channels = 2;
  CHECK(sl_rail_zwave_config_region(handle, &sl_rail_zwave_region_eu_lr_3));
  radio_start();
  cpu_sleep_until(90 * MS);
  radio_stop();
  beam_check(LR_BEAM_NODE);
  cpu_sleep_until(120 * MS);
  beam_check(LR_BEAM_NODE);
  beam_check(LR_BEAM_NODE & 0xFF);
}

int app_main(void)
{
  static const struct {
    const char *name;
    void (*run)(void);
  } roles[] = {
    {"send", role_send},       {"listen", role_listen},   {"echo", role_echo},
    {"beam_tx", role_beam_tx}, {"beam_rx", role_beam_rx}, {"beam_sweep", role_beam_sweep},
    {"abort", role_abort},     {"lr_send", role_lr_send}, {"lr_listen", role_lr_listen},
    {"lr_beam", role_lr_beam},
  };

  for (size_t i = 0; i < sizeof(roles) / sizeof(roles[0]); i++) {
    if (strcmp(runner_get_role(), roles[i].name) == 0) {
      radio_init();
      roles[i].run();
      bs_trace_raw_time(0, "END\n");
      return 0;
    }
  }
  bs_trace_error_line("Unknown -role\n");
  return 1;
}
