/**
 * @file drv8874_config.h
 * @brief Core API version and shared compile-time constants.
 * @note No optional feature switches are introduced in this baseline.
 */
#ifndef DRV8874_CONFIG_H
#define DRV8874_CONFIG_H

/** @brief Portable driver API major version. */
#define DRV8874_API_VERSION_MAJOR (2U)
/** @brief Portable driver API minor version. */
#define DRV8874_API_VERSION_MINOR (0U)
/** @brief Maximum normalized duty representing 100.00 percent. */
#define DRV8874_DUTY_MAX           (10000U)
/** @brief Zero initializer for a portable driver instance. */
#define DRV8874_INSTANCE_INITIALIZER {0}

#endif /* DRV8874_CONFIG_H */
