/**
 * @file drv8874_config.h
 * @brief Core API version and shared compile-time constants.
 * @note No optional feature switches are introduced in this baseline.
 */
#ifndef DRV8874_CONFIG_H
#define DRV8874_CONFIG_H

#include <stdint.h>

/** @brief Portable driver API major version. */
#define DRV8874_API_VERSION_MAJOR (10U)
/** @brief Portable driver API minor version. */
#define DRV8874_API_VERSION_MINOR (0U)
/** @brief Maximum normalized duty representing 100.00 percent. */
#define DRV8874_DUTY_MAX           (10000U)
/** @brief Zero initializer for a portable driver instance. */
#define DRV8874_INSTANCE_INITIALIZER {0}

/** @brief Minimum wake guard, TI SLVSF66A section 6.5 (tWAKE max 1 ms). */
#define DRV8874_WAKE_MIN_US UINT32_C(1000)
/** @brief Minimum sleep-entry guard, TI SLVSF66A section 6.5 (tSLEEP max 1 ms). */
#define DRV8874_SLEEP_MIN_US UINT32_C(1000)

/** @brief Maximum recommended PWM input frequency (TI SLVSF66A section 6.3). */
#define DRV8874_PWM_MAX_HZ UINT32_C(100000)

#endif /* DRV8874_CONFIG_H */
