/** @file motor_example.c @brief Explicit startup and periodic service example. */
#include "motor_example.h"

#include <stddef.h>

drv8874_result_t motor_example_init(
    motor_example_t *motor,
    const drv8874_stm32g0_config_t *hw,
    const drv8874_board_t *board
)
{
    if (motor == NULL || hw == NULL || board == NULL) {
        return DRV8874_RESULT_NULL_ARGUMENT;
    }
    /* Deliberately use fixed-off-time PH/EN, avoiding ambiguous CBC chopping
     * indications. No guessed physical straps, pin assignments or clocks. */
    if (!hw->exti_fault_guard ||
        hw->inputs[0].kind != DRV8874_STM32G0_ENDPOINT_PWM ||
        hw->inputs[1].kind != DRV8874_STM32G0_ENDPOINT_GPIO ||
        board->pmode != DRV8874_PMODE_LOW ||
        (board->imode != DRV8874_IMODE_GND && board->imode != DRV8874_IMODE_HIZ)) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }

    drv8874_config_t config = {
        .control_mode = DRV8874_CONTROL_PH_EN,
        .imode = board->imode,
        .initial_action = DRV8874_SAFE_SLEEP,
        .fault_action = DRV8874_SAFE_SLEEP,
        .fault_policy = DRV8874_FAULT_LATCH_MANUAL,
        .wake_delay_us = 2000U,
        .recovery_delay_us = 2000U
    };
    drv8874_result_t result = drv8874_stm32g0_port_init(&motor->adapter, hw, &config.port);
    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    return drv8874_init_checked(&motor->driver, &config, board);
}

drv8874_result_t motor_example_service(motor_example_t *motor, uint32_t now_us)
{
    if (motor == NULL) {
        return DRV8874_RESULT_NULL_ARGUMENT;
    }
    drv8874_result_t result = drv8874_service(&motor->driver, now_us);
    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    drv8874_snapshot_t snapshot;
    result = drv8874_get_snapshot(&motor->driver, &snapshot);
    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (snapshot.state == DRV8874_STATE_IDLE_BRAKE ||
        snapshot.state == DRV8874_STATE_DRIVING) {
        result = drv8874_poll_fault(&motor->driver, now_us);
        if (result != DRV8874_RESULT_OK && result != DRV8874_RESULT_FAULT_ACTIVE) {
            /* Best-effort stop on monitoring failure; board owns independent inhibit. */
            const drv8874_result_t stop = drv8874_sleep(&motor->driver);
            return stop == DRV8874_RESULT_OK ? result : stop;
        }
    }
    return result;
}

bool motor_example_fault_irq(motor_example_t *motor)
{
    return motor != NULL && drv8874_stm32g0_fault_irq(&motor->adapter);
}
