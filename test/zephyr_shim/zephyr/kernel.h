/*
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief Stand-in for Zephyr's kernel: just what the radio driver uses, for a single thread.
 *
 * The driver can so be run on the models without Zephyr. Real software uses the real kernel.
 */
#ifndef ZEPHYR_SHIM_KERNEL_H
#define ZEPHYR_SHIM_KERNEL_H

#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/sys/util.h>
#include "board.h"

/** A time, in microseconds. */
typedef uint64_t k_timeout_t;
/** Do not wait. */
#define K_NO_WAIT 0
/** Wait forever. */
#define K_FOREVER CPU_FOREVER
/** Milliseconds. */
#define K_MSEC(ms) ((k_timeout_t)(ms) * 1000)
/** Microseconds in a millisecond. */
#define USEC_PER_MSEC 1000U

/** With a single thread there is nothing to do for a mutex. */
struct k_mutex {
  /** Unused. */
  int unused;
};

static inline int k_mutex_init(struct k_mutex *mutex)
{
  (void)mutex;
  return 0;
}

static inline int k_mutex_lock(struct k_mutex *mutex, k_timeout_t timeout)
{
  (void)mutex;
  (void)timeout;
  return 0;
}

static inline int k_mutex_unlock(struct k_mutex *mutex)
{
  (void)mutex;
  return 0;
}

/** A semaphore. */
struct k_sem {
  /** Its count. */
  volatile unsigned int count;
  /** Limit of it. */
  unsigned int limit;
};

static inline int k_sem_init(struct k_sem *sem, unsigned int initial, unsigned int limit)
{
  sem->count = initial;
  sem->limit = limit;
  return 0;
}

static inline void k_sem_give(struct k_sem *sem)
{
  if (sem->count < sem->limit) {
    sem->count++;
  }
}

static inline void k_sem_reset(struct k_sem *sem)
{
  sem->count = 0;
}

static inline int k_sem_take(struct k_sem *sem, k_timeout_t timeout)
{
  if (!cpu_wait(&sem->count, timeout)) {
    return -EAGAIN;
  }
  sem->count--;
  return 0;
}

/** A queue of messages. */
struct k_msgq {
  /** Memory for them. */
  char *buffer;
  /** Size of each. */
  size_t size;
  /** How many fit. */
  unsigned int max;
  /** Index of the first. */
  unsigned int first;
  /** How many there are. */
  unsigned int used;
};

static inline void k_msgq_init(struct k_msgq *q, char *buffer, size_t size, uint32_t max)
{
  *q = (struct k_msgq){.buffer = buffer, .size = size, .max = max};
}

static inline int k_msgq_put(struct k_msgq *q, const void *data, k_timeout_t timeout)
{
  (void)timeout;
  if (q->used == q->max) {
    return -ENOMSG;
  }
  memcpy(q->buffer + (q->first + q->used++) % q->max * q->size, data, q->size);
  return 0;
}

static inline int k_msgq_get(struct k_msgq *q, void *data, k_timeout_t timeout)
{
  (void)timeout;
  if (q->used == 0) {
    return -ENOMSG;
  }
  memcpy(data, q->buffer + q->first * q->size, q->size);
  q->first = (q->first + 1) % q->max;
  q->used--;
  return 0;
}

static inline void k_msgq_purge(struct k_msgq *q)
{
  q->used = 0;
}

/** Work to do out of interrupt context. */
struct k_work {
  /** What to do. */
  void (*handler)(struct k_work *work);
};

/** The work which is pending; app_driver.c does it. */
extern struct k_work *shim_pending_work;

static inline void k_work_init(struct k_work *work, void (*handler)(struct k_work *work))
{
  work->handler = handler;
}

static inline int k_work_submit(struct k_work *work)
{
  shim_pending_work = work;
  return 1;
}

#endif
