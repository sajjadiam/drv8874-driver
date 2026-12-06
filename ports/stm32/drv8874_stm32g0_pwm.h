/** @file drv8874_stm32g0_pwm.h @brief Internal, host-testable STM32G0 compare conversion. */
#ifndef DRV8874_STM32G0_PWM_H
#define DRV8874_STM32G0_PWM_H

#include <stddef.h>
#include "drv8874_port.h"

/* Reject intermediate duty if truncation would erase either logic level. */
static inline bool drv8874_stm32g0_pwm_compare(
    uint32_t period_ticks,
    drv8874_duty_t duty,
    uint32_t *compare
)
{
    if (compare == NULL || period_ticks == 0U || period_ticks > UINT16_MAX ||
        duty > DRV8874_DUTY_MAX) {
        return false;
    }
    /* 65535 * 10000 fits uint32_t; CCR=ARR+1 implements constant high. */
    const uint32_t ticks = (period_ticks * (uint32_t)duty) / DRV8874_DUTY_MAX;
    if (duty != 0U && duty != DRV8874_DUTY_MAX &&
        (ticks == 0U || ticks == period_ticks)) {
        return false;
    }
    *compare = ticks;
    return true;
}

#endif /* DRV8874_STM32G0_PWM_H */
