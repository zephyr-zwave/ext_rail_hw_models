/*
 * Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief The part of the API of Silicon Labs' RAIL 3 library which a Z-Wave radio driver uses, on
 *        top of the radio model.
 *
 * RAIL is a closed library for Arm, so this is where the software under test ends. It was written
 * from the documentation in the RAIL headers.
 *
 * Events are queued by the radio, in hardware context, and given to the software by
 * sl_rail_model_isr().
 *
 * shortcut: starting something else, or idling in any mode, ends an ongoing reception or
 * transmission at once, model the graceful modes when a driver relies on them.
 * shortcut: nothing is received while listening before talking, add it when a driver has backoffs.
 * shortcut: no automatic acknowledgment and no filtering by node or home ID other than of beams,
 * add them when a driver enables them.
 */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "sl_rail.h"
#include "sl_rail_zwave.h"
#include "sl_rail_util_compatible_pa.h"
#include "bs_tracing.h"
#include "bs_utils.h"
#include "bs_pc_SubG_utils.h"
#include "bs_pc_SubG_zwave.h"
#include "irq_ctrl.h"
#include "nsi_hw_scheduler.h"
#include "RHW_config.h"
#include "RHW_RADIO.h"
#include "sl_rail_model.h"

/** Events which can wait for the software; also the entries of the packet queue. */
#define EVENT_QUEUE_SIZE 16
/** Size of the receive FIFO, in bytes; just what is reported, as packets are in the event queue. */
#define RX_FIFO_BYTES 512
/** Smallest transmit FIFO RAIL supports, in bytes. */
#define MIN_TX_FIFO_BYTES 64
/** Words RAIL needs for hopping (measured: the same for 2, 3 and 4 channels). */
#define HOP_BUFFER_WORDS 1050
/** RAIL's unit of power, per dBm. */
#define DDBM_PER_DBM 10.0
/** Bits per byte. */
#define BITS 8
/** Link quality of a received packet: the best. */
#define LQI_MAX 255
/** Bytes of a Z-Wave frame up to its length, which RAIL reads to know how much to send. */
#define LENGTH_FIELD_END 8
/** Second byte of a beam of Long Range: high bits of the node ID... */
#define LR_NODE_ID_HIGH 0x0F
/** ...and where the transmit power starts. */
#define LR_TX_POWER_SHIFT 4
/** Shortest silence between repeated transmissions, for the ramps of the PA (measured at R2)... */
#define MIN_REPEAT_GAP_US 290
/** ...at R3... */
#define MIN_REPEAT_GAP_US_R3 180
/** ...and at LR1 (729 beams more take 824.4 ms more). */
#define MIN_REPEAT_GAP_US_LR1 91

/** Shortest silence between repeated transmissions at a data rate, in us. */
#define REPEAT_GAP_US(rate)                      \
  (((rate) == PSUBG_ZW_LR1)  ? MIN_REPEAT_GAP_US_LR1 \
   : ((rate) == PSUBG_ZW_R3) ? MIN_REPEAT_GAP_US_R3  \
                             : MIN_REPEAT_GAP_US)

/** Repeat forever. */
#define INFINITE_ITERATIONS 0xFFFF

/** Return @p status if @p condition does not hold. */
#define REQUIRE(condition, status) \
  do {                             \
    if (!(condition)) {            \
      return (status);             \
    }                              \
  } while (0)

/** Return if @p handle is not that of the initialized radio. */
#define REQUIRE_HANDLE(handle) \
  REQUIRE((handle) == RAIL_HANDLE, SL_RAIL_STATUS_INVALID_PARAMETER)

/** What the radio is doing. */
typedef enum { ST_IDLE, ST_RX, ST_TX, ST_BEAM } state_t;

/** A received packet. */
typedef struct {
  /** Its content without frame check sequence. */
  uint8_t data[PSUBG_ZW_MAX_PSDU];
  /** Length of data. */
  uint16_t size;
  /** RAIL channel. */
  uint8_t channel;
  /** Signal strength, in dBm. */
  int8_t rssi;
  /** When it ended. */
  sl_rail_time_t end;
} packet_t;

/** Events which happened at once. */
typedef struct {
  /** Which. */
  sl_rail_events_t events;
  /** The packet of SL_RAIL_EVENT_RX_PACKET_RECEIVED. */
  packet_t packet;
} event_t;

/** State of the library. */
static struct {
  /** sl_rail_init() was called. */
  bool initialized;
  /** sl_rail_zwave_init() was called. */
  bool zwave;
  /** The power amplifier is configured. */
  bool pa_ready;
  /** Configuration. */
  sl_rail_config_t config;
  /** Enabled events. */
  sl_rail_events_t event_mask;
  /** Z-Wave options. */
  sl_rail_zwave_options_t options;
  /** Times of the transitions between states. */
  sl_rail_state_timing_t timings;
  /** State after a reception. */
  sl_rail_state_transitions_t rx_transitions;
  /** State after a transmission. */
  sl_rail_state_transitions_t tx_transitions;
  /** Own node, for beams. */
  sl_rail_zwave_node_id_t node_id;
  /** Hash of the own network, for beams. */
  sl_rail_zwave_home_id_hash_t home_id_hash;
  /** Transmit power in dBm. */
  double power;

  /** Region, or NULL if it must be configured. */
  const sl_rail_zwave_region_config_t *region;
  /** The software provided the memory for hopping at least once. */
  bool hop_buffer;
  /** Channels to hop over, or 0 if it must be configured. */
  uint8_t hop_channels;
  /** Hopping is enabled. */
  bool hopping;

  /** What the radio is doing. */
  state_t state;
  /** Channel it is doing it on, when not hopping. */
  uint8_t channel;
  /** RAIL channel of each one of the ongoing reception. */
  uint8_t rx_channels[SL_RAIL_NUM_ZWAVE_CHANNELS];

  /** Bytes in the transmit FIFO. */
  uint16_t tx_bytes;
  /** They have been sent already. */
  bool tx_sent;
  /** The next FCS is to be wrong, see sl_rail_model_corrupt_fcs(). */
  bool corrupt_fcs;
  /** Repetitions of the next transmission. */
  sl_rail_tx_repeat_config_t repeat;
  /** Length of all frames, or @c SL_RAIL_SET_FIXED_LENGTH_INVALID if they carry it. */
  uint16_t fixed_length;
  /** Alternative preamble length. */
  uint16_t alt_preamble_bits;

  /** Last beam. */
  sl_rail_zwave_beam_details_t beam;
  /** There was a beam. */
  bool beam_valid;

  /** Events for the software, a ring. */
  event_t events[EVENT_QUEUE_SIZE];
  /** Index of the first. */
  uint8_t first_event;
  /** How many. */
  uint8_t n_events;
  /** Packet the software is being told about. */
  const packet_t *packet;
} rail;

/** The handle which the software gets. */
#define RAIL_HANDLE (rail.initialized ? (sl_rail_handle_t)&rail : NULL)

/** The library's own receive FIFO: software may give it to sl_rail_init(). */
static sl_rail_fifo_buffer_align_t rx_fifo[RX_FIFO_BYTES / sizeof(sl_rail_fifo_buffer_align_t)];
/** The same for its packet queue. */
static sl_rail_packet_queue_entry_t rx_queue[EVENT_QUEUE_SIZE];

const uint16_t sl_rail_builtin_rx_fifo_bytes = RX_FIFO_BYTES;
sl_rail_fifo_buffer_align_t *const sl_rail_builtin_rx_fifo_ptr = rx_fifo;
const uint16_t sl_rail_builtin_rx_packet_queue_entries = EVENT_QUEUE_SIZE;
sl_rail_packet_queue_entry_t *const sl_rail_builtin_rx_packet_queue_ptr = rx_queue;

/** Channel of a region which it does not have. */
#define NO_CHANNEL SL_RAIL_ZWAVE_FREQ_INVALID
/** Data rate of NO_CHANNEL. */
#define NO_BAUD SL_RAIL_ZWAVE_BAUD_INVALID
/** Biggest power, in RAIL's units. */
#define NO_POWER_LIMIT SL_RAIL_TX_POWER_MAX

/** Region with R3 on @p r3 kHz, and R2 and R1 on @p r2 kHz (5005 Table 3.1). */
#define REGION_2CH(name, id, r3, r2)                                                              \
  const sl_rail_zwave_region_config_t sl_rail_zwave_region_##name = {                             \
    .frequency_hz = {(r3) * 1000U, (r2) * 1000U, (r2) * 1000U + PSUBG_ZW_R1_FREQ_OFFSET,          \
                     NO_CHANNEL},                                                                 \
    .max_power_dbm = {NO_POWER_LIMIT, NO_POWER_LIMIT, NO_POWER_LIMIT, NO_POWER_LIMIT},            \
    .baud_rate = {SL_RAIL_ZWAVE_BAUD_100_K, SL_RAIL_ZWAVE_BAUD_40_K, SL_RAIL_ZWAVE_BAUD_9600,     \
                  NO_BAUD},                                                                       \
    .region_id = SL_RAIL_ZWAVE_REGION_ID_##id,                                                    \
  }

/** Region with R3 on three channels (5005 Table 3.1). */
#define REGION_3CH(name, id, f1, f2, f3)                                                          \
  const sl_rail_zwave_region_config_t sl_rail_zwave_region_##name = {                             \
    .frequency_hz = {(f1) * 1000U, (f2) * 1000U, (f3) * 1000U, NO_CHANNEL},                       \
    .max_power_dbm = {NO_POWER_LIMIT, NO_POWER_LIMIT, NO_POWER_LIMIT, NO_POWER_LIMIT},            \
    .baud_rate = {SL_RAIL_ZWAVE_BAUD_100_K, SL_RAIL_ZWAVE_BAUD_100_K, SL_RAIL_ZWAVE_BAUD_100_K,   \
                  NO_BAUD},                                                                       \
    .region_id = SL_RAIL_ZWAVE_REGION_ID_##id,                                                    \
  }

/** Region as REGION_2CH, with Long Range on @p lr kHz: that of a controlling device (5009 Table 5.3). */
#define REGION_2CH_LR(name, id, r3, r2, lr)                                                       \
  const sl_rail_zwave_region_config_t sl_rail_zwave_region_##name = {                             \
    .frequency_hz = {(r3) * 1000U, (r2) * 1000U, (r2) * 1000U + PSUBG_ZW_R1_FREQ_OFFSET,          \
                     (lr) * 1000U},                                                               \
    .max_power_dbm = {NO_POWER_LIMIT, NO_POWER_LIMIT, NO_POWER_LIMIT, NO_POWER_LIMIT},            \
    .baud_rate = {SL_RAIL_ZWAVE_BAUD_100_K, SL_RAIL_ZWAVE_BAUD_40_K, SL_RAIL_ZWAVE_BAUD_9600,     \
                  SL_RAIL_ZWAVE_BAUD_LR},                                                         \
    .region_id = SL_RAIL_ZWAVE_REGION_ID_##id,                                                    \
  }

/** Region with both channels of Long Range and nothing else: that of an end device. */
#define REGION_LR(name, id, a, b)                                                                 \
  const sl_rail_zwave_region_config_t sl_rail_zwave_region_##name = {                             \
    .frequency_hz = {(a) * 1000U, (b) * 1000U, NO_CHANNEL, NO_CHANNEL},                           \
    .max_power_dbm = {NO_POWER_LIMIT, NO_POWER_LIMIT, NO_POWER_LIMIT, NO_POWER_LIMIT},            \
    .baud_rate = {SL_RAIL_ZWAVE_BAUD_LR, SL_RAIL_ZWAVE_BAUD_LR, NO_BAUD, NO_BAUD},                \
    .region_id = SL_RAIL_ZWAVE_REGION_ID_##id,                                                    \
  }

REGION_2CH(anz, ANZ, 919800, 921400);
REGION_2CH(cn, CN, 868400, 868400);
REGION_2CH(eu, EU, 869850, 868400);
REGION_2CH(hk, HK, 919800, 919800);
REGION_2CH(il, IL, 916000, 916000);
REGION_2CH(in, IN, 865200, 865200);
REGION_3CH(jp, JP, 922500, 923900, 926300);
REGION_3CH(kr, KR, 920900, 921700, 923100);
REGION_2CH(ru, RU, 869000, 869000);
REGION_2CH(us, US, 916000, 908400);
REGION_2CH_LR(us_lr_1, US_LR_1, 916000, 908400, 912000);
REGION_2CH_LR(us_lr_2, US_LR_2, 916000, 908400, 920000);
REGION_LR(us_lr_3, US_LR_3, 912000, 920000);
REGION_2CH_LR(eu_lr_1, EU_LR_1, 869850, 868400, 864000);
REGION_2CH_LR(eu_lr_2, EU_LR_2, 869850, 868400, 866000);
REGION_LR(eu_lr_3, EU_LR_3, 864000, 866000);

/** @brief Whether the region has a channel. */
static bool channel_exists(uint16_t channel)
{
  return (rail.region != NULL) && (channel < SL_RAIL_NUM_ZWAVE_CHANNELS) &&
         (rail.region->frequency_hz[channel] != NO_CHANNEL);
}

/** @brief A channel of the region, for the radio. */
static rhw_radio_channel_t radio_channel(uint8_t channel)
{
  static const pSubG_zw_rate_t rates[] = {
    [SL_RAIL_ZWAVE_BAUD_9600] = PSUBG_ZW_R1,
    [SL_RAIL_ZWAVE_BAUD_40_K] = PSUBG_ZW_R2,
    [SL_RAIL_ZWAVE_BAUD_100_K] = PSUBG_ZW_R3,
    [SL_RAIL_ZWAVE_BAUD_LR] = PSUBG_ZW_LR1,
  };

  return (rhw_radio_channel_t){
    .freq = rail.region->frequency_hz[channel],
    .rate = rates[rail.region->baud_rate[channel]],
  };
}

/** @brief Queue events for the software; with a packet if @p packet is not NULL. */
static void post(sl_rail_events_t events, const packet_t *packet)
{
  event_t *event;

  if ((events & rail.event_mask) == 0) {
    return;
  }
  if (rail.n_events == EVENT_QUEUE_SIZE) {
    /* No room even to tell about it, other than in the last one */
    bs_trace_warning_line_time("RAIL model: event queue overflow, events lost\n");
    event = &rail.events[(rail.first_event + rail.n_events - 1) % EVENT_QUEUE_SIZE];
    event->events |= SL_RAIL_EVENT_RX_FIFO_OVERFLOW & rail.event_mask;
    return;
  }
  event = &rail.events[(rail.first_event + rail.n_events++) % EVENT_QUEUE_SIZE];
  event->events = events & rail.event_mask;
  if (packet != NULL) {
    event->packet = *packet;
  }
  hw_irq_ctrl_set_irq(0, RHW_RAIL_IRQ);
}

void sl_rail_model_isr(const void *arg)
{
  (void)arg;
  while (rail.n_events > 0) {
    event_t *event = &rail.events[rail.first_event];
    sl_rail_events_t events = event->events & rail.event_mask;

    if (events != 0) {
      rail.packet = (events & SL_RAIL_EVENT_RX_PACKET_RECEIVED) ? &event->packet : NULL;
      rail.config.events_callback(RAIL_HANDLE, events);
      rail.packet = NULL;
    }
    rail.first_event = (rail.first_event + 1) % EVENT_QUEUE_SIZE;
    rail.n_events--;
  }
}

/** @brief Turn the receiver on, in @p delay microseconds. */
static void receive(uint32_t delay)
{
  rhw_radio_channel_t channels[SL_RAIL_NUM_ZWAVE_CHANNELS];
  uint8_t n = 0;

  if (rail.hopping) {
    for (; n < rail.hop_channels; n++) {
      rail.rx_channels[n] = n;
      channels[n] = radio_channel(n);
    }
  } else {
    rail.rx_channels[n] = rail.channel;
    channels[n++] = radio_channel(rail.channel);
  }
  rail.state = ST_RX;
  rhw_radio_rx(channels, n, delay, RHW_RADIO_FOREVER);
}

/** @brief Go to the state which was configured to follow what has just ended. */
static void transition(sl_rail_radio_state_t state, uint32_t delay)
{
  if (state & SL_RAIL_RF_STATE_RX) {
    receive(delay);
  } else {
    rail.state = ST_IDLE;
  }
}

/** @brief A beam was received; tell the software if it is for this node. */
static bool beam_received(const pSubG_rx_done_t *done, const uint8_t *data)
{
  bool lr = radio_channel(rail.rx_channels[done->channel]).rate == PSUBG_ZW_LR1;
  /* That of Long Range has 4 bits of transmit power before a node ID of 12 bits (5009) */
  uint16_t node_id = lr ? (uint16_t)((data[1] & LR_NODE_ID_HIGH) << BITS | data[2]) : data[1];
  uint16_t broadcast = lr ? (uint16_t)SL_RAIL_ZWAVE_NODE_ID_LONG_RANGE_BROADCAST
                          : (uint16_t)SL_RAIL_ZWAVE_NODE_ID_BROADCAST;
  uint8_t hash = lr                                         ? data[3]
                 : (done->packet_size == PSUBG_ZW_BEAM_SIZE) ? data[2]
                                                            : SL_RAIL_ZWAVE_HOME_ID_HASH_DONT_CARE;
  /* These three mean that there is no hash (G.9959 Table 8-17) */
  bool any_hash = (!lr && (hash == SL_RAIL_ZWAVE_HOME_ID_HASH_ILLEGAL_0 ||
                           hash == SL_RAIL_ZWAVE_HOME_ID_HASH_ILLEGAL_1 ||
                           hash == SL_RAIL_ZWAVE_HOME_ID_HASH_DONT_CARE)) ||
                  (rail.home_id_hash == SL_RAIL_ZWAVE_HOME_ID_HASH_DONT_CARE);
  bool for_us = ((node_id == broadcast) || (node_id == rail.node_id)) &&
                (any_hash || (hash == rail.home_id_hash));

  if (!for_us && !(rail.options & SL_RAIL_ZWAVE_OPTION_PROMISCUOUS_BEAM_MODE)) {
    return false;
  }
  rail.beam = (sl_rail_zwave_beam_details_t){
    .channel_index = (rail.hopping || rail.state == ST_BEAM) ? rail.rx_channels[done->channel]
                                                             : SL_RAIL_CHANNEL_HOPPING_INVALID_INDEX,
    .node_id = node_id,
    .home_id_hash = hash,
    .rssi_dbm = lrint(pSubG_RSSI_value_to_dBm(done->rssi)),
    .lr_tx_power = lr ? data[1] >> LR_TX_POWER_SHIFT : SL_RAIL_ZWAVE_LR_BEAM_TX_POWER_INVALID,
  };
  rail.beam_valid = true;
  return true;
}

void rhw_radio_rx_cb(const pSubG_rx_done_t *done, const uint8_t *data)
{
  bool beam_check = (rail.state == ST_BEAM);
  sl_rail_events_t events = 0;
  packet_t packet;

  if (done->status == PSUBG_RXSTATUS_OK &&
      pSubG_zw_is_beam(radio_channel(rail.rx_channels[done->channel]).rate, data,
                       done->packet_size)) {
    if ((beam_check || (rail.options & SL_RAIL_ZWAVE_OPTION_DETECT_BEAM_FRAMES)) &&
        beam_received(done, data)) {
      events |= SL_RAIL_EVENT_ZWAVE_BEAM;
    }
    events |= SL_RAIL_EVENT_RX_PACKET_ABORTED;
  } else if (done->status != PSUBG_RXSTATUS_NOSYNC) {
    int size = -1;

    packet.channel = rail.rx_channels[done->channel];
    if (done->status == PSUBG_RXSTATUS_OK && done->packet_size <= PSUBG_ZW_MAX_PSDU) {
      size = pSubG_zw_check_fcs(radio_channel(packet.channel).rate, data, done->packet_size);
    }
    if (size >= 0) {
      memcpy(packet.data, data, size);
      packet.size = size;
      packet.rssi = lrint(pSubG_RSSI_value_to_dBm(done->rssi));
      packet.end = done->end_time;
      events |= SL_RAIL_EVENT_RX_PACKET_RECEIVED;
    } else {
      events |= SL_RAIL_EVENT_RX_FRAME_ERROR;
    }
  }

  if (beam_check) {
    rail.state = ST_IDLE;
    if (!(events & (SL_RAIL_EVENT_ZWAVE_BEAM | SL_RAIL_EVENT_RX_PACKET_RECEIVED))) {
      events |= SL_RAIL_EVENT_RX_CHANNEL_HOPPING_COMPLETE;
    }
  } else {
    transition((events & SL_RAIL_EVENT_RX_PACKET_RECEIVED) ? rail.rx_transitions.success
                                                           : rail.rx_transitions.error, 0);
  }
  post(events, (events & SL_RAIL_EVENT_RX_PACKET_RECEIVED) ? &packet : NULL);
}

void rhw_radio_tx_cb(bool last)
{
  if (last) {
    rail.tx_sent = true;
    transition(rail.tx_transitions.success, rail.timings.tx_to_rx);
  }
  post(SL_RAIL_EVENT_TX_PACKET_SENT, NULL);
}

void sl_rail_model_corrupt_fcs(void)
{
  rail.corrupt_fcs = true;
}

void rhw_radio_busy_cb(void)
{
  transition(rail.tx_transitions.error, 0);
  post(SL_RAIL_EVENT_TX_CHANNEL_BUSY, NULL);
}

/**
 * @brief Start to transmit after a delay, if needed after listening.
 *
 * The time from RX to TX of the configuration is not for this, only for automatic
 * acknowledgments: measured on an EFR32ZG23, whose frames start some 0.3 ms after the call.
 */
static sl_rail_status_t transmit(uint16_t channel, sl_rail_tx_options_t options,
                                 const rhw_radio_lbt_t *lbt, uint32_t delay)
{
  const sl_rail_tx_options_t supported = SL_RAIL_TX_OPTION_REMOVE_CRC | SL_RAIL_TX_OPTION_RESEND |
                                         SL_RAIL_TX_OPTION_ALT_PREAMBLE_LEN;
  uint16_t max_size = PSUBG_ZW_MAX_PSDU;
  uint16_t min_size = LENGTH_FIELD_END;
  rhw_radio_tx_t tx = {.power_dBm = rail.power, .psdu_size = rail.tx_bytes};
  bool resend = (options & SL_RAIL_TX_OPTION_RESEND) != 0;

  REQUIRE(channel_exists(channel) && (options & ~supported) == 0,
          SL_RAIL_STATUS_INVALID_PARAMETER);
  REQUIRE(rail.pa_ready && (rail.state == ST_IDLE || rail.state == ST_RX),
          SL_RAIL_STATUS_INVALID_STATE);
  /* Each repetition would need its own packet in the FIFO otherwise */
  REQUIRE(rail.repeat.iterations == 0 || resend, SL_RAIL_STATUS_INVALID_PARAMETER);

  tx.channel = radio_channel(channel);
  if (!(options & SL_RAIL_TX_OPTION_REMOVE_CRC)) {
    max_size -= PSUBG_ZW_MAX_FCS;
  }
  REQUIRE(rail.tx_bytes <= max_size, SL_RAIL_STATUS_INVALID_PARAMETER);
  if (rail.fixed_length != SL_RAIL_SET_FIXED_LENGTH_INVALID) {
    min_size = rail.fixed_length;
    tx.psdu_size = rail.fixed_length;
  }
  if (rail.tx_bytes < min_size || (rail.tx_sent && !resend)) {
    post(SL_RAIL_EVENT_TX_UNDERFLOW, NULL);
    return SL_RAIL_STATUS_NO_ERROR;
  }

  memcpy(tx.psdu, rail.config.p_tx_fifo_buffer, rail.tx_bytes);
  if (!(options & SL_RAIL_TX_OPTION_REMOVE_CRC)) {
    tx.psdu_size = pSubG_zw_add_fcs(tx.channel.rate, tx.psdu, tx.psdu_size);
    if (rail.corrupt_fcs) {
      tx.psdu[tx.psdu_size - 1] ^= 1;
      rail.corrupt_fcs = false;
    }
  }
  tx.preamble_bits = (options & SL_RAIL_TX_OPTION_ALT_PREAMBLE_LEN)
                       ? rail.alt_preamble_bits
                       : pSubG_zw_preamble_bytes[tx.channel.rate] * BITS;
  tx.packets = rail.repeat.iterations + 1;
  tx.gap = BS_MAX(rail.repeat.delay_or_hop.delay_us, REPEAT_GAP_US(tx.channel.rate));
  rail.repeat.iterations = 0;
  if (lbt != NULL) {
    tx.lbt = *lbt;
  }

  if (rail.state == ST_IDLE) {
    delay = BS_MAX(delay, rail.timings.idle_to_tx);
  }
  rail.channel = channel;
  rail.state = ST_TX;
  rhw_radio_tx(&tx, delay);
  return SL_RAIL_STATUS_NO_ERROR;
}

/** @brief Stop whatever the radio is doing. */
static void stop(void)
{
  bool transmitting = (rail.state == ST_TX);

  if (rail.state == ST_IDLE) {
    return;
  }
  rail.state = ST_IDLE;
  rhw_radio_stop();
  if (transmitting) {
    post(SL_RAIL_EVENT_TX_ABORTED, NULL);
  }
}

/*
 * General
 */

sl_rail_status_t sl_rail_init(sl_rail_handle_t *p_rail_handle,
                              const sl_rail_config_t *p_rail_config,
                              sl_rail_init_complete_callback_t init_complete_callback)
{
  REQUIRE(p_rail_handle != NULL && p_rail_config != NULL, SL_RAIL_STATUS_INVALID_PARAMETER);
  REQUIRE(p_rail_config->events_callback != NULL && p_rail_config->p_tx_fifo_buffer != NULL &&
            p_rail_config->tx_fifo_bytes >= MIN_TX_FIFO_BYTES,
          SL_RAIL_STATUS_INVALID_PARAMETER);
  REQUIRE(!rail.initialized, SL_RAIL_STATUS_INVALID_STATE);

  rail.initialized = true;
  rail.config = *p_rail_config;
  rail.tx_bytes = p_rail_config->tx_fifo_init_bytes;
  rail.fixed_length = SL_RAIL_SET_FIXED_LENGTH_INVALID;
  rail.rx_transitions = (sl_rail_state_transitions_t){SL_RAIL_RF_STATE_IDLE,
                                                      SL_RAIL_RF_STATE_IDLE};
  rail.tx_transitions = rail.rx_transitions;
  rail.node_id = SL_RAIL_ZWAVE_NODE_ID_DEFAULT;
  rail.home_id_hash = SL_RAIL_ZWAVE_HOME_ID_HASH_DEFAULT;
  *p_rail_handle = RAIL_HANDLE;
  if (init_complete_callback != NULL) {
    init_complete_callback(RAIL_HANDLE);
  }
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_time_t sl_rail_get_time(sl_rail_handle_t rail_handle)
{
  (void)rail_handle;
  return (sl_rail_time_t)nsi_hws_get_time();
}

sl_rail_status_t sl_rail_config_events(sl_rail_handle_t rail_handle, sl_rail_events_t mask,
                                       sl_rail_events_t events)
{
  REQUIRE_HANDLE(rail_handle);
  rail.event_mask = (rail.event_mask & ~mask) | (events & mask);
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_status_t sl_rail_set_rx_transitions(sl_rail_handle_t rail_handle,
                                            const sl_rail_state_transitions_t *p_transitions)
{
  REQUIRE_HANDLE(rail_handle);
  REQUIRE(p_transitions != NULL, SL_RAIL_STATUS_INVALID_PARAMETER);
  rail.rx_transitions = *p_transitions;
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_status_t sl_rail_set_tx_transitions(sl_rail_handle_t rail_handle,
                                            const sl_rail_state_transitions_t *p_transitions)
{
  REQUIRE_HANDLE(rail_handle);
  REQUIRE(p_transitions != NULL, SL_RAIL_STATUS_INVALID_PARAMETER);
  rail.tx_transitions = *p_transitions;
  rail.repeat.iterations = 0;
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_radio_state_t sl_rail_get_radio_state(sl_rail_handle_t rail_handle)
{
  REQUIRE(rail_handle == RAIL_HANDLE, SL_RAIL_RF_STATE_INACTIVE);
  switch (rail.state) {
    case ST_IDLE:
      return SL_RAIL_RF_STATE_IDLE;
    case ST_TX:
      return SL_RAIL_RF_STATE_TX_ACTIVE;
    default:
      return SL_RAIL_RF_STATE_RX;
  }
}

sl_rail_status_t sl_rail_idle(sl_rail_handle_t rail_handle, sl_rail_idle_mode_t mode, bool wait)
{
  (void)mode;
  (void)wait;
  REQUIRE_HANDLE(rail_handle);
  rail.repeat.iterations = 0;
  stop();
  return SL_RAIL_STATUS_NO_ERROR;
}

/*
 * Receive
 */

sl_rail_status_t sl_rail_enable_rx_channel_hopping(sl_rail_handle_t rail_handle, bool enable,
                                                   bool reset)
{
  (void)reset;
  REQUIRE_HANDLE(rail_handle);
  REQUIRE(!enable || rail.hop_channels > 0, SL_RAIL_STATUS_INVALID_STATE);
  REQUIRE(rail.state == ST_IDLE, SL_RAIL_STATUS_INVALID_STATE);
  rail.hopping = enable;
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_status_t sl_rail_start_rx(sl_rail_handle_t rail_handle, uint16_t channel,
                                  const sl_rail_scheduler_info_t *p_scheduler_info)
{
  (void)p_scheduler_info;
  REQUIRE_HANDLE(rail_handle);
  REQUIRE(channel_exists(channel), SL_RAIL_STATUS_INVALID_PARAMETER);
  REQUIRE(rail.state == ST_IDLE || rail.state == ST_RX, SL_RAIL_STATUS_INVALID_STATE);

  if (rail.state == ST_RX && (rail.hopping || channel == rail.channel)) {
    return SL_RAIL_STATUS_NO_ERROR;
  }
  rail.channel = channel;
  receive(rail.state == ST_IDLE ? rail.timings.idle_to_rx : 0);
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_rx_packet_handle_t sl_rail_get_rx_packet_info(sl_rail_handle_t rail_handle,
                                                      sl_rail_rx_packet_handle_t packet_handle,
                                                      sl_rail_rx_packet_info_t *p_packet_info)
{
  const packet_t *packet = rail.packet;

  /* shortcut: only the packet of the ongoing callback, add holding when a driver needs it */
  if (rail_handle != RAIL_HANDLE || packet == NULL || p_packet_info == NULL ||
      (packet_handle != SL_RAIL_RX_PACKET_HANDLE_NEWEST &&
       packet_handle != SL_RAIL_RX_PACKET_HANDLE_OLDEST &&
       packet_handle != SL_RAIL_RX_PACKET_HANDLE_OLDEST_COMPLETE && packet_handle != packet)) {
    return SL_RAIL_RX_PACKET_HANDLE_INVALID;
  }
  *p_packet_info = (sl_rail_rx_packet_info_t){
    .packet_status = SL_RAIL_RX_PACKET_READY_SUCCESS,
    .packet_bytes = packet->size,
    .first_portion_bytes = packet->size,
    .p_first_portion_data = (uint8_t *)packet->data,
  };
  return packet;
}

sl_rail_status_t sl_rail_get_rx_packet_details(sl_rail_handle_t rail_handle,
                                               sl_rail_rx_packet_handle_t packet_handle,
                                               sl_rail_rx_packet_details_t *p_packet_details)
{
  const packet_t *packet = rail.packet;

  REQUIRE_HANDLE(rail_handle);
  REQUIRE(packet != NULL && packet_handle == packet && p_packet_details != NULL,
          SL_RAIL_STATUS_INVALID_PARAMETER);
  *p_packet_details = (sl_rail_rx_packet_details_t){
    .time_received = {.packet_time = packet->end,
                      .time_position = SL_RAIL_PACKET_TIME_AT_PACKET_END},
    .crc_passed = true,
    .rssi_dbm = packet->rssi,
    .lqi = LQI_MAX,
    .channel_hopping_channel_index = rail.hopping ? packet->channel
                                                  : SL_RAIL_CHANNEL_HOPPING_INVALID_INDEX,
    .channel = packet->channel,
  };
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_status_t sl_rail_get_rx_time_frame_end(sl_rail_handle_t rail_handle,
                                               sl_rail_rx_packet_details_t *p_packet_details)
{
  REQUIRE_HANDLE(rail_handle);
  REQUIRE(p_packet_details != NULL && p_packet_details->time_received.total_packet_bytes > 0,
          SL_RAIL_STATUS_INVALID_PARAMETER);
  /* It is that already */
  return SL_RAIL_STATUS_NO_ERROR;
}

int16_t sl_rail_get_channel_hopping_rssi(sl_rail_handle_t rail_handle, uint8_t channel_index)
{
  (void)rail_handle;
  (void)channel_index;
  /* shortcut: only there to link, measure when a test needs the level of an idle channel */
  return SL_RAIL_RSSI_INVALID;
}

sl_rail_status_t sl_rail_start_tx_stream(sl_rail_handle_t rail_handle, uint16_t channel,
                                         sl_rail_stream_mode_t mode,
                                         sl_rail_tx_options_t tx_options)
{
  (void)channel;
  (void)mode;
  (void)tx_options;
  REQUIRE_HANDLE(rail_handle);
  /* shortcut: only there to link, send one when a test needs a jammer */
  return SL_RAIL_STATUS_INVALID_CALL;
}

sl_rail_status_t sl_rail_stop_tx_stream(sl_rail_handle_t rail_handle)
{
  REQUIRE_HANDLE(rail_handle);
  return SL_RAIL_STATUS_NO_ERROR;
}

/* It is inline in some versions of RAIL */
#undef sl_rail_copy_rx_packet
sl_rail_status_t sl_rail_copy_rx_packet(sl_rail_handle_t rail_handle, uint8_t *p_dest,
                                        const sl_rail_rx_packet_info_t *p_packet_info)
{
  REQUIRE_HANDLE(rail_handle);
  REQUIRE(p_dest != NULL && p_packet_info != NULL, SL_RAIL_STATUS_INVALID_PARAMETER);
  memcpy(p_dest, p_packet_info->p_first_portion_data, p_packet_info->first_portion_bytes);
  return SL_RAIL_STATUS_NO_ERROR;
}

/*
 * Transmit
 */

uint16_t sl_rail_write_tx_fifo(sl_rail_handle_t rail_handle, const uint8_t *p_data,
                               uint16_t write_bytes, bool reset)
{
  REQUIRE(rail_handle == RAIL_HANDLE && rail_handle != NULL && p_data != NULL, 0);
  REQUIRE(rail.state != ST_TX, 0);
  if (reset || rail.tx_sent) {
    rail.tx_bytes = 0;
    rail.tx_sent = false;
  }
  write_bytes = BS_MIN(write_bytes, rail.config.tx_fifo_bytes - rail.tx_bytes);
  memcpy((uint8_t *)rail.config.p_tx_fifo_buffer + rail.tx_bytes, p_data, write_bytes);
  rail.tx_bytes += write_bytes;
  return write_bytes;
}

uint16_t sl_rail_set_fixed_length(sl_rail_handle_t rail_handle, uint16_t bytes)
{
  REQUIRE(rail_handle == RAIL_HANDLE && rail_handle != NULL, SL_RAIL_SET_FIXED_LENGTH_INVALID);
  /* shortcut: only for transmitting, model it in the receiver when a driver needs it */
  REQUIRE(rail.state != ST_TX && bytes != 0, rail.fixed_length);
  rail.fixed_length = bytes;
  return rail.fixed_length;
}

sl_rail_status_t sl_rail_set_tx_power_dbm(sl_rail_handle_t rail_handle,
                                          sl_rail_tx_power_t power_ddbm)
{
  REQUIRE_HANDLE(rail_handle);
  REQUIRE(rail.pa_ready, SL_RAIL_STATUS_INVALID_STATE);
  rail.power = power_ddbm / DDBM_PER_DBM;
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_status_t sl_rail_set_tx_alt_preamble_length(sl_rail_handle_t rail_handle, uint16_t bits)
{
  REQUIRE_HANDLE(rail_handle);
  REQUIRE(bits != UINT16_MAX, SL_RAIL_STATUS_INVALID_PARAMETER);
  rail.alt_preamble_bits = bits;
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_status_t sl_rail_set_next_tx_repeat(sl_rail_handle_t rail_handle,
                                            const sl_rail_tx_repeat_config_t *p_repeat_config)
{
  REQUIRE_HANDLE(rail_handle);
  /* shortcut: finite and on one channel, add the rest when a driver needs it */
  REQUIRE(p_repeat_config != NULL && p_repeat_config->iterations != INFINITE_ITERATIONS &&
            p_repeat_config->repeat_options == SL_RAIL_TX_REPEAT_OPTIONS_NONE,
          SL_RAIL_STATUS_INVALID_PARAMETER);
  REQUIRE(rail.state != ST_TX, SL_RAIL_STATUS_INVALID_STATE);
  rail.repeat = *p_repeat_config;
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_status_t sl_rail_start_tx(sl_rail_handle_t rail_handle, uint16_t channel,
                                  sl_rail_tx_options_t tx_options,
                                  const sl_rail_scheduler_info_t *p_scheduler_info)
{
  (void)p_scheduler_info;
  REQUIRE_HANDLE(rail_handle);
  return transmit(channel, tx_options, NULL, 0);
}

sl_rail_status_t sl_rail_start_scheduled_tx(sl_rail_handle_t rail_handle, uint16_t channel,
                                            sl_rail_tx_options_t tx_options,
                                            const sl_rail_scheduled_tx_config_t *p_config,
                                            const sl_rail_scheduler_info_t *p_scheduler_info)
{
  int32_t delay;

  (void)p_scheduler_info;
  REQUIRE_HANDLE(rail_handle);
  /* shortcut: only absolute times, add relative ones when a driver uses them */
  REQUIRE(p_config != NULL && p_config->mode == SL_RAIL_TIME_ABSOLUTE,
          SL_RAIL_STATUS_INVALID_PARAMETER);
  delay = (int32_t)(p_config->when - sl_rail_get_time(rail_handle));
  REQUIRE(delay >= 0, SL_RAIL_STATUS_INVALID_PARAMETER);
  return transmit(channel, tx_options, NULL, delay);
}

sl_rail_status_t sl_rail_start_cca_lbt_tx(sl_rail_handle_t rail_handle, uint16_t channel,
                                          sl_rail_tx_options_t tx_options,
                                          const sl_rail_lbt_config_t *p_lbt_config,
                                          const sl_rail_scheduler_info_t *p_scheduler_info)
{
  rhw_radio_lbt_t lbt;

  (void)p_scheduler_info;
  REQUIRE_HANDLE(rail_handle);
  REQUIRE(p_lbt_config != NULL && p_lbt_config->lbt_min_bo_rand <= p_lbt_config->lbt_max_bo_rand,
          SL_RAIL_STATUS_INVALID_PARAMETER);
  /* shortcut: no overall timeout, add it when a driver sets lbt_timeout_us */
  lbt = (rhw_radio_lbt_t){
    .tries = p_lbt_config->lbt_tries,
    .threshold_dBm = p_lbt_config->lbt_threshold_dbm,
    .duration = p_lbt_config->lbt_duration_us,
    .min_backoff = (uint32_t)p_lbt_config->lbt_min_bo_rand * p_lbt_config->lbt_backoff_us,
    .max_backoff = (uint32_t)p_lbt_config->lbt_max_bo_rand * p_lbt_config->lbt_backoff_us,
  };
  return transmit(channel, tx_options, &lbt, 0);
}

/*
 * Z-Wave
 */

/** @brief Take over a transition time unless it says to keep the former. */
static void set_timing(sl_rail_transition_time_t *timing, sl_rail_transition_time_t value)
{
  if (value != SL_RAIL_TRANSITION_TIME_KEEP) {
    *timing = value;
  }
}

sl_rail_status_t sl_rail_zwave_init(sl_rail_handle_t rail_handle,
                                    const sl_rail_zwave_config_t *p_config)
{
  REQUIRE_HANDLE(rail_handle);
  REQUIRE(p_config != NULL, SL_RAIL_STATUS_INVALID_PARAMETER);
  rail.zwave = true;
  rail.options = p_config->options;
  set_timing(&rail.timings.idle_to_rx, p_config->timings.idle_to_rx);
  set_timing(&rail.timings.tx_to_rx, p_config->timings.tx_to_rx);
  set_timing(&rail.timings.idle_to_tx, p_config->timings.idle_to_tx);
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_status_t sl_rail_zwave_config_region(sl_rail_handle_t rail_handle,
                                             const sl_rail_zwave_region_config_t *p_region_config)
{
  REQUIRE_HANDLE(rail_handle);
  REQUIRE(p_region_config != NULL, SL_RAIL_STATUS_INVALID_PARAMETER);
  for (int i = 0; i < (int)SL_RAIL_NUM_ZWAVE_CHANNELS; i++) {
    REQUIRE(p_region_config->frequency_hz[i] == NO_CHANNEL ||
              p_region_config->baud_rate[i] <= SL_RAIL_ZWAVE_BAUD_LR,
            SL_RAIL_STATUS_INVALID_PARAMETER);
  }
  REQUIRE(rail.zwave && rail.state == ST_IDLE, SL_RAIL_STATUS_INVALID_STATE);
  rail.region = p_region_config;
  rail.hop_channels = 0;
  rail.hopping = false;
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_status_t sl_rail_zwave_config_rx_channel_hopping(
  sl_rail_handle_t rail_handle, sl_rail_rx_channel_hopping_config_t *p_config)
{
  uint16_t needed;

  REQUIRE_HANDLE(rail_handle);
  REQUIRE(p_config != NULL && p_config->p_buffer != NULL && p_config->p_entries != NULL &&
            p_config->number_of_channels > 0 &&
            channel_exists(p_config->number_of_channels - 1),
          SL_RAIL_STATUS_INVALID_PARAMETER);
  REQUIRE(rail.state == ST_IDLE, SL_RAIL_STATUS_INVALID_STATE);

  needed = HOP_BUFFER_WORDS;
  if (p_config->buffer_words < needed) {
    p_config->buffer_words = needed;
    return SL_RAIL_STATUS_INVALID_PARAMETER;
  }
  for (uint8_t i = 0; i < p_config->number_of_channels; i++) {
    p_config->p_entries[i].channel = i;
  }
  rail.hop_buffer = true;
  rail.hop_channels = p_config->number_of_channels;
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_status_t sl_rail_zwave_perform_ir_cal(sl_rail_handle_t rail_handle,
                                              sl_rail_zwave_ir_cal_val_t *p_ir_cal_vals,
                                              bool force_ir_cal)
{
  (void)p_ir_cal_vals;
  (void)force_ir_cal;
  REQUIRE_HANDLE(rail_handle);
  REQUIRE(!rail.hopping, SL_RAIL_STATUS_INVALID_CALL);
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_status_t sl_rail_zwave_set_node_id(sl_rail_handle_t rail_handle,
                                           sl_rail_zwave_node_id_t node_id)
{
  REQUIRE_HANDLE(rail_handle);
  rail.node_id = node_id;
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_status_t sl_rail_zwave_set_home_id(sl_rail_handle_t rail_handle,
                                           sl_rail_zwave_home_id_t home_id,
                                           sl_rail_zwave_home_id_hash_t home_id_hash)
{
  (void)home_id;
  REQUIRE_HANDLE(rail_handle);
  rail.home_id_hash = home_id_hash;
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_status_t sl_rail_zwave_receive_beam(sl_rail_handle_t rail_handle,
                                            uint8_t *p_beam_detect_index,
                                            const sl_rail_scheduler_info_t *p_scheduler_info)
{
  rhw_radio_channel_t channels[SL_RAIL_NUM_ZWAVE_CHANNELS];
  uint32_t duration = 0;
  uint8_t n = 0;

  (void)p_beam_detect_index;
  (void)p_scheduler_info;
  REQUIRE_HANDLE(rail_handle);
  REQUIRE(!rail.hopping, SL_RAIL_STATUS_INVALID_CALL);
  REQUIRE(rail.region != NULL && rail.hop_buffer && rail.state == ST_IDLE,
          SL_RAIL_STATUS_INVALID_STATE);

  /* Beams are sent at R2, but in the regions which only have R3 (G.9959 Table 7-10) or LR1 */
  for (pSubG_zw_rate_t rate = PSUBG_ZW_R2; rate < PSUBG_ZW_N_RATES && n == 0; rate++) {
    for (uint8_t c = 0; channel_exists(c); c++) {
      channels[n] = radio_channel(c);
      if (channels[n].rate == rate) {
        rail.rx_channels[n++] = c;
        /* A chip also finds a beam when it starts between two frames (measured: 1471 of 1471) */
        duration += pSubG_zw_beam_check_us(rate) + REPEAT_GAP_US(rate);
      }
    }
  }
  /* It leaves the setup of hopping and transitions altered */
  rail.hop_channels = 0;
  rail.rx_transitions = (sl_rail_state_transitions_t){SL_RAIL_RF_STATE_IDLE,
                                                      SL_RAIL_RF_STATE_IDLE};
  rail.state = ST_BEAM;
  rhw_radio_rx(channels, n, rail.timings.idle_to_rx, duration);
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_status_t sl_rail_zwave_get_rx_beam_details(sl_rail_handle_t rail_handle,
                                                   sl_rail_zwave_beam_details_t *p_beam_details)
{
  REQUIRE_HANDLE(rail_handle);
  REQUIRE(p_beam_details != NULL, SL_RAIL_STATUS_INVALID_PARAMETER);
  REQUIRE(rail.beam_valid, SL_RAIL_STATUS_INVALID_STATE);
  *p_beam_details = rail.beam;
  return SL_RAIL_STATUS_NO_ERROR;
}

/*
 * Stubs: what has no effect on a simulated radio
 */

sl_rail_status_t sl_rail_config_cal(sl_rail_handle_t rail_handle,
                                    sl_rail_cal_mask_t cal_enable_mask)
{
  (void)cal_enable_mask;
  REQUIRE_HANDLE(rail_handle);
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_status_t sl_rail_calibrate(sl_rail_handle_t rail_handle, sl_rail_cal_values_t *p_cal_values,
                                   sl_rail_cal_mask_t cal_force_mask)
{
  (void)p_cal_values;
  (void)cal_force_mask;
  REQUIRE_HANDLE(rail_handle);
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_status_t sl_rail_config_sleep(sl_rail_handle_t rail_handle,
                                      const sl_rail_timer_sync_config_t *p_timer_sync_config)
{
  (void)p_timer_sync_config;
  REQUIRE_HANDLE(rail_handle);
  return SL_RAIL_STATUS_NO_ERROR;
}

sl_rail_status_t sl_rail_init_power_manager(void)
{
  return SL_RAIL_STATUS_NO_ERROR;
}

void sl_rail_util_pa_init(void)
{
}

sl_rail_status_t sl_rail_util_pa_post_init(sl_rail_handle_t rail_handle,
                                           sl_rail_tx_pa_mode_t pa_mode)
{
  (void)pa_mode;
  REQUIRE_HANDLE(rail_handle);
  rail.pa_ready = true;
  return SL_RAIL_STATUS_NO_ERROR;
}
