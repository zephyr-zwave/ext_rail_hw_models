/*
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief The embedded side of the test board: one thread, and interrupt handling.
 *
 * In Zephyr the architecture and the board's irq_handler.c and nsi_if.c do this.
 */
#include <stddef.h>
#include "irq_ctrl.h"
#include "nce_if.h"
#include "nsi_cpu_if.h"
#include "nsi_hw_scheduler.h"
#include "nsi_main.h"
#include "NHW_config.h"
#include "sl_rail_model.h"
#include "tick_timer.h"
#include "board.h"

/** Priority of thread context, lower than that of any interrupt. */
#define PRIO_NONE 256

/** The CPU. */
static void *cpu;

void (*cpu_deferred_work)(void);

/** @brief Run the handlers of all pending interrupts. */
static void irq_handler(void)
{
  int irq;

  while ((irq = hw_irq_ctrl_get_highest_prio_irq(0)) != -1) {
    int prio = hw_irq_ctrl_get_cur_prio(0);

    hw_irq_ctrl_set_cur_prio(0, hw_irq_ctrl_get_prio(0, irq));
    hw_irq_ctrl_clear_irq(0, irq);
    if (irq == RHW_RAIL_IRQ) {
      sl_rail_model_isr(NULL);
    } /* That of the timer only has to wake the CPU */
    hw_irq_ctrl_set_cur_prio(0, prio);
  }
}

bool cpu_wait(const volatile unsigned int *flag, uint64_t timeout)
{
  uint64_t now = nsi_hws_get_time();
  uint64_t end = (timeout > UINT64_MAX - now) ? UINT64_MAX : now + timeout;

  while (true) {
    if (cpu_deferred_work != NULL) {
      cpu_deferred_work();
    }
    if (flag != NULL && *flag != 0) {
      return true;
    }
    if (nsi_hws_get_time() >= end) {
      return false;
    }
    hwtimer_set_tick_one_shot(end);
    nce_halt_cpu(cpu);
    irq_handler();
  }
}

void cpu_sleep_until(uint64_t time)
{
  uint64_t now = nsi_hws_get_time();

  if (time > now) {
    cpu_wait(NULL, time - now);
  }
}

/** @brief Entry point of the software. */
static void cpu_start(void)
{
  static const unsigned int irqs[] = {RHW_TIMER_IRQ, RHW_RAIL_IRQ};

  for (size_t i = 0; i < sizeof(irqs) / sizeof(irqs[0]); i++) {
    hw_irq_ctrl_prio_set(0, irqs[i], 1);
    hw_irq_ctrl_enable_irq(0, irqs[i]);
  }
  nsi_exit(app_main());
}

NATIVE_SIMULATOR_IF void nsif_cpu0_pre_hw_init_hooks(void)
{
  runner_connect();
}

NATIVE_SIMULATOR_IF void nsif_cpu0_boot(void)
{
  cpu = nce_init();
  hw_irq_ctrl_set_cur_prio(0, PRIO_NONE);
  nce_boot_cpu(cpu, cpu_start);
}

NATIVE_SIMULATOR_IF int nsif_cpu0_cleanup(void)
{
  if (cpu != NULL) {
    nce_terminate(cpu); /* It may not return, see nsi_exit_inner() */
    cpu = NULL;
  }
  return 0;
}

NATIVE_SIMULATOR_IF void nsif_cpu0_irq_raised(void)
{
  nce_wake_cpu(cpu);
}

NATIVE_SIMULATOR_IF void nsif_cpu0_irq_raised_from_sw(void)
{
  irq_handler();
}
