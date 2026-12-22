/*
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief Stand-in for Zephyr's header: just what the radio driver uses.
 */
#ifndef ZEPHYR_SHIM_UTIL_H
#define ZEPHYR_SHIM_UTIL_H

#include <stddef.h>
#include <stdint.h>

/** Bit @p n. */
#define BIT(n) (1UL << (n))
/** Elements of an array. */
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
/** Structure of type @p type whose member @p field is at @p ptr. */
#define CONTAINER_OF(ptr, type, field) ((type *)((char *)(ptr) - offsetof(type, field)))
/** The options are always defined here, unlike in Zephyr. */
#define IS_ENABLED(option) (option)

#endif
