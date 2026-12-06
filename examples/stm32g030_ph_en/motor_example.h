/** @file motor_example.h @brief Board-owned, single-owner PH/EN integration example. */
#ifndef DRV8874_MOTOR_EXAMPLE_H
#define DRV8874_MOTOR_EXAMPLE_H

#include "drv8874_stm32g0.h"

typedef struct {
    drv8874_t driver;
    drv8874_stm32g0_adapter_t adapter;
} motor_example_t;

#define MOTOR_EXAMPLE_INITIALIZER {0}

/* hw must remain immutable and alive. Board must independently hold nSLEEP low
 * before binding. Init does not ACK, wake or drive. Failed init requires board
 * diagnosis; never retry by zeroing a live instance. */
drv8874_result_t motor_example_init(
    motor_example_t *motor,
    const drv8874_stm32g0_config_t *hw,
    const drv8874_board_t *board
);

/* Call in owner context with a fresh monotonic timestamp; no automatic restart.
 * This is not a motion controller. Caller handles all non-OK/non-IN_PROGRESS
 * outcomes, observes snapshots, and independently removes motion permission. */
drv8874_result_t motor_example_service(motor_example_t *motor, uint32_t now_us);

/* Board ISR dispatch, before generic HAL clears the dedicated falling flag.
 * Board owns IRQ routing, initialization ordering and other shared sources. */
bool motor_example_fault_irq(motor_example_t *motor);

#endif /* DRV8874_MOTOR_EXAMPLE_H */
