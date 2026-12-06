/**
 * @file drv8874_ipropi.h
 * @brief Pure fixed-point conversion and validity checks for DRV8874 IPROPI.
 */
#ifndef DRV8874_IPROPI_H
#define DRV8874_IPROPI_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Typical mirror ratio, TI SLVSF66A section 6.5, in nA/A. */
#define DRV8874_IPROPI_NOMINAL_NA_PER_A UINT32_C(450000)

/** @brief Actual observable current path at ADC acquisition, certified by the provider. */
typedef enum {
    DRV8874_IPROPI_PATH_INVALID = 0, /**< Coast, sleep, unknown or unobservable path. */
    DRV8874_IPROPI_PATH_DRIVE, /**< Qualifying low-side drain-to-source drive current. */
    DRV8874_IPROPI_PATH_BRAKE, /**< Qualifying low-side slow-decay current. */
    DRV8874_IPROPI_PATH_INDEPENDENT_SUM, /**< Sum of qualifying independent low-side currents. */
    DRV8874_IPROPI_PATH_COUNT
} drv8874_ipropi_path_t;

/** @brief Raw ADC record, coherently published by the platform. */
typedef struct {
    uint32_t code; /**< Unsigned ADC code in 0..adc_levels-1. */
    uint32_t adc_ref_uv; /**< ADC full-scale reference in microvolts at acquisition. */
    uint32_t acquired_us; /**< Timestamp at acquisition, wrapping microsecond timebase. */
    drv8874_ipropi_path_t path; /**< Actual sensing path, not just requested PWM state. */
    bool settled; /**< Provider has verified sensing and analog acquisition settling. */
    bool clipped; /**< ADC or analog front end detected clipping. */
} drv8874_ipropi_raw_t;

/** @brief Board-calibrated direct-ADC transfer and validity limits. */
typedef struct {
    uint32_t adc_levels; /**< Power of two, 2..65536; voltage model code/levels. */
    uint32_t resistor_mohm; /**< Effective RIPROPI in milliohms, 1..10000000. */
    uint32_t ratio_na_per_a; /**< Calibrated mirror gain in nA/A, 1..1000000. */
    int32_t offset_uv; /**< Signed input-referred voltage offset to subtract, +/-6000000. */
    uint32_t linear_limit_uv; /**< Exclusive conservative linear voltage ceiling, 1..6000000. */
    uint32_t max_age_us; /**< Maximum accepted age, 1..2^31-1 us. */
} drv8874_ipropi_calibration_t;

/** @brief Converted measurement; no sign or individual independent-load decomposition. */
typedef struct {
    uint32_t current_ma; /**< Nonnegative sensed-current estimate in milliamps. */
    uint32_t voltage_uv; /**< Reconstructed ADC input voltage before offset subtraction. */
    uint32_t acquired_us; /**< Timestamp of original ADC acquisition. */
    uint32_t age_us; /**< Modular age at conversion. */
    drv8874_ipropi_path_t path; /**< Observable current path at acquisition. */
    bool below_offset; /**< Corrected voltage was negative and estimate was clipped to zero. */
} drv8874_ipropi_sample_t;

/** @brief Conversion status; output is unchanged for every non-OK result. */
typedef enum {
    DRV8874_IPROPI_OK = 0,
    DRV8874_IPROPI_INVALID_ARGUMENT,
    DRV8874_IPROPI_INVALID_PATH,
    DRV8874_IPROPI_STALE,
    DRV8874_IPROPI_SATURATED,
    DRV8874_IPROPI_RANGE
} drv8874_ipropi_status_t;

/**
 * @brief Convert a settled, fresh, unclipped direct ADC record using integer arithmetic.
 * @param[in] cal Board calibration and conservative linear limit.
 * @param[in] raw Coherent acquisition record.
 * @param[in] now_us Current time in the acquisition clock domain; not before acquisition.
 * @param[out] sample Written only on success.
 * @return Conversion status. Does not verify physical conduction or analog settling.
 * @note Round voltage and current to nearest, ties upward; clamp negative corrected voltage
 * to zero and report below_offset. ADC highest code is conservatively rejected.
 * @warning No automatic ADC acquisition, PWM manipulation, current control or safety claim.
 */
drv8874_ipropi_status_t drv8874_ipropi_convert(
    const drv8874_ipropi_calibration_t *cal,
    const drv8874_ipropi_raw_t *raw,
    uint32_t now_us,
    drv8874_ipropi_sample_t *sample
);

#ifdef __cplusplus
}
#endif

#endif /* DRV8874_IPROPI_H */
