/*
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief Stand-in for Zephyr's header: just what the radio driver uses.
 */
#ifndef ZEPHYR_SHIM_DEVICE_H
#define ZEPHYR_SHIM_DEVICE_H

#include <stdbool.h>

/** A device. */
struct device {
  /** Its initialization function. */
  int (*init)(const struct device *dev);
  /** Its driver's functions. */
  const void *api;
  /** Its driver's state. */
  void *data;
};

/** Nothing. */
#define __subsystem
/** Type and name of the functions of a driver. */
#define DEVICE_API(class, name) const struct class##_driver_api name
/** Functions of a device. */
#define DEVICE_API_GET(class, dev) ((const struct class##_driver_api *)(dev)->api)
/** The only device. */
extern const struct device shim_device;
/** Define it. */
#define DEVICE_DT_INST_DEFINE(inst, init_fn, pm, data_ptr, config, level, prio, api_ptr) \
  const struct device shim_device = {.init = (init_fn), .api = (api_ptr), .data = (data_ptr)}

#endif
