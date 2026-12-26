## RAIL HW models

Models of the hardware a Z-Wave (ITU-T G.9959) device with a Silicon Labs EFR32 has, for running its
software on [BabbleSim](https://babblesim.github.io) with the `ext_SubG` sub-GHz phy: a radio, a
timer, an interrupt controller, and the HW event loop through native_simulator.

The radio of an EFR32 is only used through RAIL, a closed library for Arm. So these models end at its
API: they implement the `sl_rail_*` functions which a Z-Wave radio driver needs, with the types of
the real RAIL 3 headers. Such a driver compiles and runs unmodified. The headers are not part of
this repository; they are taken from a Simplicity SDK at build time.

It is derived from BabbleSim's [ext_nRF_hw_models](https://github.com/BabbleSim/ext_nRF_hw_models)
v2.2, by Oticon A/S and Nordic Semiconductor ASA: the interrupt controller, the fake timer and the
makefiles are theirs with small changes, and the radio follows the approach of their RADIO model.
Licence: Apache 2.0, see [LICENSE](LICENSE).

### Contents

| Path | What |
|---|---|
| `src/HW_models/irq_ctrl.*` | Interrupt controller, with the API of the nRF models (`hw_irq_ctrl_*`) |
| `src/HW_models/fake_timer.*` | Wakes the CPU from busy waits, as in the nRF models |
| `src/HW_models/bstest_ticker.*` | Wakes a test at a fixed period, as in the nRF models |
| `src/HW_models/tick_timer.*` | `hwtimer_set_tick_one_shot()`, as native_simulator's own, for the system timer |
| `src/HW_models/RHW_RADIO.*` | Radio: receives, listens before talking, and transmits through the phy |
| `src/HW_models/RHW_HWLowL.*` | Connection to the phy (`hwll_*`) |
| `src/HW_models/NHW_config.h` | Interrupt numbers |
| `src/rail/sl_rail_model.*` | The RAIL API |
| `src/rail_config/em_device.h` | Tells the RAIL headers that they are built for an EFR32xG23 |
| `make_inc/hw_files` | All source files, relative to the root of the repository |
| `test/` | Tests, with a minimal board which also serves as example of how to use the models |

### How to use them

Everything is compiled in the context of native_simulator's *runner*; the software (*embedded* side)
only has the headers and calls the functions. Both sides need `src/rail_config`, before any other
folder with an `em_device.h`, and the folders and definitions of `make_inc/rail_flags.mk`. If one is
compiled with `-fshort-enums` the other must be too.

In Zephyr this repository is a module: a board which selects `CONFIG_RAIL_HW_MODELS` gets the models
and the include paths. Otherwise build `librail_hw_models.32.a` with `make install`; see
[test/build.sh](../test/build.sh) for the environment it needs.

The board must, in this order (`test/board/` does all of it):

1. Parse the command line, call `bs_random_init()`, and register `nsi_hws_get_time()` with
   `bs_trace_register_time_function()`.
2. Before the HW is initialized, call `hwll_connect_to_phy(<device number>, <simulation id>, "SubG")`.
3. Provide `phy_sync_ctrl_set_last_phy_sync_time(time)`, and in an event of priority 900 at most
   1 s after the last `time` it got, call `hwll_sync_time_with_phy(now)`. Otherwise all other devices
   wait for this one while its radio is off. Each `time` starts that second anew: the model gives it
   while the radio is busy, when the phy must not be asked to wait.
4. When booting the CPU enable `RHW_TIMER_IRQ` and `RHW_RAIL_IRQ`, and set their priorities. The
   handler of the latter must be `sl_rail_model_isr()`, in Zephyr
   `IRQ_CONNECT(RHW_RAIL_IRQ, 1, sl_rail_model_isr, NULL, 0)`.
5. On exit, call `hwll_disconnect_phy()`, or `hwll_terminate_simulation()` to end that of all.

Zephyr's `boards/native/nrf_bsim/irq_handler.c`, with this `NHW_config.h`, and its
`drivers/timer/native_sim_timer.c`, with `TIMER_TICK_IRQ` defined as `RHW_TIMER_IRQ`, are written for
the same interfaces. `common/phy_sync_ctrl.c` needs the header `RHW_HWLowL.h` instead of
`NRF_HWLowL.h`, and no `xo_model_set_toffset()`.

### RAIL functions

Modelled: `sl_rail_init`, `get_time`, `config_events`, `set_rx_transitions`, `set_tx_transitions`,
`get_radio_state`, `idle`, `enable_rx_channel_hopping`, `start_rx`, `get_rx_packet_info`,
`get_rx_packet_details`, `copy_rx_packet`, `write_tx_fifo`, `set_fixed_length`, `set_tx_power_dbm`,
`set_tx_alt_preamble_length`, `set_next_tx_repeat`, `start_tx`, `start_scheduled_tx` (at an absolute time), `start_cca_lbt_tx`,
`get_rx_time_frame_end`; and
`sl_rail_zwave_init`, `config_region`, `config_rx_channel_hopping`, `set_node_id`, `set_home_id`,
`receive_beam`, `get_rx_beam_details`. And the tables `sl_rail_zwave_region_*` of ANZ, CN, EU, HK, IL,
IN, JP, KR, RU, US, `us_lr_*` and `eu_lr_*`, and `sl_rail_builtin_rx_*`.

Stubs, which only check the handle and succeed: `sl_rail_config_cal`, `calibrate`, `config_sleep`,
`init_power_manager`, `sl_rail_util_pa_init`, `sl_rail_util_pa_post_init` (needed before setting the
power and transmitting), and `sl_rail_zwave_perform_ir_cal` (refused while hopping is enabled).

Nothing else is there: a driver which needs more does not link.

RAIL has no function for sending a beam (G.9959 clause 8.1.3.10). Write one fragment without FCS to
the transmit FIFO, set its length with `sl_rail_set_fixed_length()` (otherwise RAIL reads it from the
8th byte and underflows), the preamble with `sl_rail_set_tx_alt_preamble_length()` and the number of
repetitions with `sl_rail_set_next_tx_repeat()`, and call `sl_rail_start_tx()` with
`SL_RAIL_TX_OPTION_REMOVE_CRC`, `SL_RAIL_TX_OPTION_RESEND` and `SL_RAIL_TX_OPTION_ALT_PREAMBLE_LEN`:
see `role_beam_tx()` in [test/app_rail.c](../test/app_rail.c). It is one transmission for the phy.
This also works on a real EFR32ZG23, where RAIL leaves some 0.3 ms between the fragments.

### Limits

* No clock drift: the time of the device is that of the phy.
* Starting to transmit, or idling in any mode, ends an ongoing reception at once. RAIL would wait for
  the end of the packet.
* Nothing is received while listening before talking, and `lbt_timeout_us` is ignored.
* A transmission starts at once, or at its scheduled time; an EFR32ZG23 takes some 0.3 ms. As there,
  `timings.rx_to_tx` does not delay it: it is for automatic acknowledgments. Nothing is received while
  waiting for the scheduled time.
* `start_tx_stream` is there but fails.
* `get_channel_hopping_rssi` is there but never has a value.
* No automatic acknowledgment, no filtering by node or home ID except of beams, no
  packet holding: the packet is available only in the events callback.
* `CAL_NEEDED` never occurs, calibrations take no time, and the power amplifier has no limits.
* The time stamp of received packets is that of their end, whatever the software asks for.

### Tests

They need BabbleSim built with the `ext_SubG` components, see the README.md of `ext_SubG_phy_v1`:

```
export BSIM_OUT_PATH=<output> BSIM_COMPONENTS_PATH=<bsim>/components
export NATIVE_SIM_PATH=<zephyr>/scripts/native_simulator
export SIMPLICITY_SDK_PATH=<modules>/hal/silabs/simplicity_sdk
test/build.sh && test/run_tests.sh
```

`app_rail.c` makes the calls of a driver itself. The Zephyr driver for Z-Wave is tested on
the models by the tests of its own module.
