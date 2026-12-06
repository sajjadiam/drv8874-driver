/**
 * @file drv8874_ipropi.c
 * @brief Bounded fixed-point IPROPI transfer.
 */
#include "drv8874_ipropi.h"

#include <stddef.h>

#define DRV8874_IPROPI_VOLTAGE_MAX_UV UINT32_C(6000000)

/* Limit all operands before multiplication; reject unconfigured calibration. */
static bool drv8874_ipropi_cal_valid(const drv8874_ipropi_calibration_t *cal)
{
    return cal->adc_levels >= 2U && cal->adc_levels <= 65536U &&
        (cal->adc_levels & (cal->adc_levels - 1U)) == 0U &&
        cal->resistor_mohm > 0U && cal->resistor_mohm <= 10000000U &&
        cal->ratio_na_per_a > 0U && cal->ratio_na_per_a <= 1000000U &&
        cal->offset_uv >= -INT32_C(6000000) && cal->offset_uv <= INT32_C(6000000) &&
        cal->linear_limit_uv > 0U && cal->linear_limit_uv <= DRV8874_IPROPI_VOLTAGE_MAX_UV &&
        cal->max_age_us > 0U && cal->max_age_us < UINT32_C(0x80000000);
}

/* Check physical-observability metadata and age before conversion. */
static drv8874_ipropi_status_t drv8874_ipropi_validate_raw(
    const drv8874_ipropi_calibration_t *cal,
    const drv8874_ipropi_raw_t *raw,
    uint32_t age
)
{
    if (raw->adc_ref_uv == 0U || raw->adc_ref_uv > DRV8874_IPROPI_VOLTAGE_MAX_UV ||
        raw->code >= cal->adc_levels) {
        return DRV8874_IPROPI_INVALID_ARGUMENT;
    }
    if (!raw->settled || (unsigned int)raw->path == 0U ||
        (unsigned int)raw->path >= (unsigned int)DRV8874_IPROPI_PATH_COUNT) {
        return DRV8874_IPROPI_INVALID_PATH;
    }
    if (age > cal->max_age_us) {
        return DRV8874_IPROPI_STALE;
    }
    if (raw->clipped || raw->code == cal->adc_levels - 1U ||
        (uint64_t)raw->code * raw->adc_ref_uv >=
        (uint64_t)cal->linear_limit_uv * cal->adc_levels) {
        return DRV8874_IPROPI_SATURATED;
    }
    return DRV8874_IPROPI_OK;
}

/* =========================================================================
 * API 01: drv8874_ipropi_convert
 * ========================================================================= */

drv8874_ipropi_status_t drv8874_ipropi_convert(
    const drv8874_ipropi_calibration_t *cal,
    const drv8874_ipropi_raw_t *raw,
    uint32_t now_us,
    drv8874_ipropi_sample_t *sample
)
{
    if (cal == NULL || raw == NULL || sample == NULL || !drv8874_ipropi_cal_valid(cal)) {
        return DRV8874_IPROPI_INVALID_ARGUMENT;
    }
    const uint32_t age = now_us - raw->acquired_us;
    const drv8874_ipropi_status_t status = drv8874_ipropi_validate_raw(cal, raw, age);
    if (status != DRV8874_IPROPI_OK) {
        return status;
    }
    const uint32_t voltage = (uint32_t)(((uint64_t)raw->code * raw->adc_ref_uv +
        cal->adc_levels / 2U) / cal->adc_levels);
    const int64_t corrected = (int64_t)voltage - cal->offset_uv;
    const uint64_t denominator = (uint64_t)cal->resistor_mohm * cal->ratio_na_per_a;
    /* Max numerator < 1.2e16; denominator <= 1e13. No signed or unsigned overflow. */
    const uint64_t numerator = corrected > 0 ? (uint64_t)corrected * UINT64_C(1000000000) : 0U;
    const uint64_t current = (numerator + denominator / 2U) / denominator;
    if (current > UINT32_MAX) {
        return DRV8874_IPROPI_RANGE;
    }
    const drv8874_ipropi_sample_t value = {
        .current_ma = (uint32_t)current,
        .voltage_uv = voltage,
        .acquired_us = raw->acquired_us,
        .age_us = age,
        .path = raw->path,
        .below_offset = corrected < 0
    };
    *sample = value;
    return DRV8874_IPROPI_OK;
}
