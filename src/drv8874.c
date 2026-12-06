/**
 * @file drv8874.c
 * @brief Portable non-blocking DRV8874 core implementation.
 *
 * @details
 * The caller owns each instance and serializes API access in application
 * context. Hardware access is delegated to the configured port. The core
 * records accepted input commands and sampled fault state, not physical
 * standstill or system-level motion authorization.
 */
#include "drv8874.h"

#include <stddef.h>

/* Signature distinguishes a bound instance from a zero-initialized object. */
#define DRV8874_INSTANCE_SIGNATURE UINT32_C(0x44525634)

/* Temporary effect: commit only after the caller's required port operations succeed. */
typedef struct {
    drv8874_input_command_t inputs[DRV8874_INPUT_COUNT]; /**< Proposed input pair. */
    drv8874_state_t state; /**< Resulting software state. */
} drv8874_safe_action_effect_t;

/* Translate platform results into the portable driver result domain. */
static drv8874_result_t drv8874_map_port_result(drv8874_port_result_t result)
{
    switch (result) {
        case DRV8874_PORT_OK:
            return DRV8874_RESULT_OK;
        case DRV8874_PORT_UNSUPPORTED:
        case DRV8874_PORT_REJECTED:
            return DRV8874_RESULT_UNSUPPORTED;
        case DRV8874_PORT_INHIBITED:
            return DRV8874_RESULT_FAULT_ACTIVE;
        case DRV8874_PORT_NO_SAMPLE:
            return DRV8874_RESULT_SAMPLE_INVALID;
        case DRV8874_PORT_ERROR:
        default:
            return DRV8874_RESULT_IO_ERROR;
    }
}

/* Retain diagnostic counts without wrapping after saturation. */
static void drv8874_increment_saturated(uint32_t *counter)
{
    if (*counter != UINT32_MAX) {
        (*counter)++;
    }
}

/* Compare wrapping microsecond ticks within the valid half-range. */
static bool drv8874_deadline_reached(uint32_t now_us, uint32_t deadline_us)
{
    return (uint32_t)(now_us - deadline_us) < UINT32_C(0x80000000);
}

/* Decode the current-regulation scheme selected by the declared IMODE strap. */
static bool drv8874_imode_is_cbc(drv8874_imode_t imode)
{
    return imode == DRV8874_IMODE_20K || imode == DRV8874_IMODE_62K;
}

/* Decode the hardware OCP reset behavior, independent of the software latch. */
static bool drv8874_imode_is_latched(drv8874_imode_t imode)
{
    return imode == DRV8874_IMODE_62K || imode == DRV8874_IMODE_HIZ;
}

/* Reject inconsistent capabilities, callbacks, safe actions and timing bounds. */
static drv8874_result_t drv8874_validate_config(const drv8874_config_t *config)
{
    const drv8874_capabilities_t known_capabilities =
        DRV8874_CAP_PWM_IN1 |
        DRV8874_CAP_PWM_IN2 |
        DRV8874_CAP_SLEEP_CONTROL |
        DRV8874_CAP_FAULT_READ |
        DRV8874_CAP_CURRENT_READ | DRV8874_CAP_FAULT_GUARD | DRV8874_CAP_PWM_PAIR |
        DRV8874_CAP_IPROPI_RAW | DRV8874_CAP_WAKE_OBSERVATION;
    drv8874_capabilities_t capabilities;

    if (config == NULL) {
        return DRV8874_RESULT_NULL_ARGUMENT;
    }

    capabilities = config->port.capabilities;

    if (((unsigned int)config->control_mode >= (unsigned int)DRV8874_CONTROL_MODE_COUNT) ||
       ((unsigned int)config->pwm_mode >= (unsigned int)DRV8874_PWM_MODE_COUNT) ||
       ((unsigned int)config->imode <= (unsigned int)DRV8874_IMODE_UNSPECIFIED) ||
       ((unsigned int)config->imode >= (unsigned int)DRV8874_IMODE_COUNT) ||
       ((unsigned int)config->initial_action >= (unsigned int)DRV8874_SAFE_ACTION_COUNT) ||
       ((unsigned int)config->fault_action >= (unsigned int)DRV8874_SAFE_ACTION_COUNT) ||
       ((unsigned int)config->fault_policy >= (unsigned int)DRV8874_FAULT_POLICY_COUNT)) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }

    /* Deadlines are valid only within half of the uint32_t time domain. */
    if ((((capabilities & DRV8874_CAP_SLEEP_CONTROL) != 0U) &&
         (config->wake_delay_us < DRV8874_WAKE_MIN_US)) ||
       (config->wake_delay_us >= UINT32_C(0x80000000)) ||
       (config->recovery_delay_us >= UINT32_C(0x80000000)) ||
       ((capabilities & ~known_capabilities) != 0U) ||
       (config->port.apply_inputs == NULL)) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }

    if ((((capabilities & DRV8874_CAP_SLEEP_CONTROL) != 0U) !=
        (config->port.set_sleep != NULL)) ||
       (((capabilities & DRV8874_CAP_FAULT_READ) != 0U) !=
        (config->port.read_fault != NULL)) ||
       (((capabilities & DRV8874_CAP_CURRENT_READ) != 0U) !=
        (config->port.read_current_ma != NULL)) ||
       (((capabilities & DRV8874_CAP_IPROPI_RAW) != 0U) !=
        (config->port.read_ipropi_raw != NULL))) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }

    if (((capabilities & DRV8874_CAP_WAKE_OBSERVATION) != 0U) !=
        (config->port.finish_wake != NULL)) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }
    if ((capabilities & DRV8874_CAP_WAKE_OBSERVATION) != 0U &&
        (((capabilities & DRV8874_CAP_FAULT_GUARD) == 0U) ||
         config->control_mode == DRV8874_CONTROL_INDEPENDENT)) {
        return DRV8874_RESULT_UNSUPPORTED;
    }

    if ((capabilities & DRV8874_CAP_FAULT_GUARD) != 0U) {
        if ((config->port.force_inhibit == NULL) || (config->port.take_fault == NULL) ||
            (config->port.rearm == NULL) ||
            ((capabilities & (DRV8874_CAP_SLEEP_CONTROL | DRV8874_CAP_FAULT_READ)) !=
             (DRV8874_CAP_SLEEP_CONTROL | DRV8874_CAP_FAULT_READ)) ||
            (config->fault_policy != DRV8874_FAULT_LATCH_MANUAL)) {
            return DRV8874_RESULT_INVALID_ARGUMENT;
        }
    } else if ((config->port.force_inhibit != NULL) || (config->port.take_fault != NULL) ||
               (config->port.rearm != NULL)) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }

    if ((config->control_mode == DRV8874_CONTROL_PH_EN) &&
       ((capabilities & DRV8874_CAP_PWM_IN1) == 0U)) {
        return DRV8874_RESULT_UNSUPPORTED;
    }

    if ((config->control_mode == DRV8874_CONTROL_PWM) &&
       ((capabilities & (DRV8874_CAP_PWM_IN1 | DRV8874_CAP_PWM_IN2)) !=
        (DRV8874_CAP_PWM_IN1 | DRV8874_CAP_PWM_IN2))) {
        return DRV8874_RESULT_UNSUPPORTED;
    }

    if ((config->pwm_mode == DRV8874_PWM_DRIVE_BRAKE) &&
       ((config->control_mode != DRV8874_CONTROL_PWM) ||
        ((capabilities & DRV8874_CAP_PWM_PAIR) == 0U))) {
        return DRV8874_RESULT_UNSUPPORTED;
    }

    if (((config->initial_action == DRV8874_SAFE_SLEEP) ||
        (config->fault_action == DRV8874_SAFE_SLEEP)) &&
       ((capabilities & DRV8874_CAP_SLEEP_CONTROL) == 0U)) {
        return DRV8874_RESULT_UNSUPPORTED;
    }

    if ((capabilities & DRV8874_CAP_SLEEP_CONTROL) != 0U) {
        if ((config->initial_action != DRV8874_SAFE_SLEEP) ||
           (config->fault_action != DRV8874_SAFE_SLEEP)) {
            return DRV8874_RESULT_INVALID_ARGUMENT;
        }
    }

    if (((config->initial_action == DRV8874_SAFE_BRAKE) ||
        (config->fault_action == DRV8874_SAFE_BRAKE)) &&
       (config->control_mode == DRV8874_CONTROL_INDEPENDENT)) {
        return DRV8874_RESULT_UNSUPPORTED;
    }

    if (((config->initial_action == DRV8874_SAFE_COAST) ||
        (config->fault_action == DRV8874_SAFE_COAST)) &&
       (config->control_mode != DRV8874_CONTROL_PWM)) {
        return DRV8874_RESULT_UNSUPPORTED;
    }

    if (((config->initial_action == DRV8874_SAFE_INPUTS_LOW) ||
        (config->fault_action == DRV8874_SAFE_INPUTS_LOW)) &&
       (config->control_mode != DRV8874_CONTROL_INDEPENDENT)) {
        return DRV8874_RESULT_UNSUPPORTED;
    }

    if ((config->fault_policy == DRV8874_FAULT_LATCH_MANUAL) &&
       ((capabilities & DRV8874_CAP_FAULT_READ) == 0U)) {
        return DRV8874_RESULT_UNSUPPORTED;
    }

    return DRV8874_RESULT_OK;
}

/* Reject invalid lifecycle state or inconsistent deadline ownership. */
static drv8874_result_t drv8874_validate_instance(const drv8874_t *driver)
{
    if (driver == NULL) {
        return DRV8874_RESULT_NULL_ARGUMENT;
    }

    if (driver->signature != DRV8874_INSTANCE_SIGNATURE) {
        return DRV8874_RESULT_NOT_INITIALIZED;
    }

    if (((unsigned int)driver->runtime_state <= (unsigned int)DRV8874_STATE_UNINITIALIZED) ||
       ((unsigned int)driver->runtime_state >= (unsigned int)DRV8874_STATE_COUNT) ||
       ((unsigned int)driver->config.control_mode >= (unsigned int)DRV8874_CONTROL_MODE_COUNT) ||
       ((unsigned int)driver->config.imode <= (unsigned int)DRV8874_IMODE_UNSPECIFIED) ||
       ((unsigned int)driver->config.imode >= (unsigned int)DRV8874_IMODE_COUNT)) {
        return DRV8874_RESULT_INVALID_STATE;
    }

    if (driver->deadline_valid !=
       ((driver->runtime_state == DRV8874_STATE_WAKING) ||
        (driver->runtime_state == DRV8874_STATE_WAKE_GUARD) ||
        (driver->runtime_state == DRV8874_STATE_WAKE_ANCHOR) ||
        (driver->runtime_state == DRV8874_STATE_RESET_ANCHOR) ||
        (driver->runtime_state == DRV8874_STATE_RECOVERING))) {
        return DRV8874_RESULT_INVALID_STATE;
    }

    return DRV8874_RESULT_OK;
}

/* Publish a state-change bit only on a transition and coalesce other events. */
static void drv8874_transition_state(
    drv8874_t *driver,
    drv8874_state_t new_state,
    drv8874_events_t events
)
{
    if (driver->runtime_state != new_state) {
        driver->runtime_state = new_state;
        driver->pending_events |= DRV8874_EVENT_STATE_CHANGED;
    }
    driver->pending_events |= events;
}

/* Retain runtime error information and publish port I/O failures. */
static drv8874_result_t drv8874_record_runtime_error(drv8874_t *driver, drv8874_result_t result)
{
    driver->diagnostics.last_error = result;
    if (result == DRV8874_RESULT_IO_ERROR) {
        drv8874_increment_saturated(&driver->diagnostics.io_error_count);
        driver->pending_events |= DRV8874_EVENT_IO_ERROR;
    }
    return result;
}

/* Record failed initialization without publishing runtime events. */
static void drv8874_record_init_failure(drv8874_t *driver, drv8874_result_t result, bool io_error)
{
    driver->diagnostics.last_error = result;
    drv8874_increment_saturated(&driver->diagnostics.init_failure_count);
    if (io_error) {
        drv8874_increment_saturated(&driver->diagnostics.io_error_count);
    }
}

/* Apply the selected safe action and prepare its software state for commit. */
static drv8874_result_t drv8874_apply_safe_action(
    const drv8874_config_t *config,
    drv8874_safe_action_t action,
    drv8874_safe_action_effect_t *effect
)
{
    drv8874_result_t sleep_result = DRV8874_RESULT_OK;
    drv8874_result_t input_result;

    effect->inputs[DRV8874_INPUT_1].kind = DRV8874_INPUT_LOW;
    effect->inputs[DRV8874_INPUT_1].duty = 0U;
    effect->inputs[DRV8874_INPUT_2].kind = DRV8874_INPUT_LOW;
    effect->inputs[DRV8874_INPUT_2].duty = 0U;

    switch (action) {
        case DRV8874_SAFE_SLEEP:
            if (((config->port.capabilities & DRV8874_CAP_SLEEP_CONTROL) == 0U) ||
                (config->port.set_sleep == NULL)) {
                return DRV8874_RESULT_UNSUPPORTED;
            }
            /* Assert sleep before forcing both logical inputs low. */
            effect->state = DRV8874_STATE_SLEEPING;
            sleep_result = drv8874_map_port_result(
                config->port.set_sleep(config->port.context, true)
            );
            break;

        case DRV8874_SAFE_BRAKE:
            if (config->control_mode == DRV8874_CONTROL_PH_EN) {
                effect->state = DRV8874_STATE_IDLE_BRAKE;
            } else if (config->control_mode == DRV8874_CONTROL_PWM) {
                effect->inputs[DRV8874_INPUT_1].kind = DRV8874_INPUT_HIGH;
                effect->inputs[DRV8874_INPUT_2].kind = DRV8874_INPUT_HIGH;
                effect->state = DRV8874_STATE_IDLE_BRAKE;
            } else {
                return DRV8874_RESULT_UNSUPPORTED;
            }
            break;

        case DRV8874_SAFE_COAST:
            if (config->control_mode != DRV8874_CONTROL_PWM) {
                return DRV8874_RESULT_UNSUPPORTED;
            }
            effect->state = DRV8874_STATE_IDLE_COAST;
            break;

        case DRV8874_SAFE_INPUTS_LOW:
            if (config->control_mode != DRV8874_CONTROL_INDEPENDENT) {
                return DRV8874_RESULT_UNSUPPORTED;
            }
            effect->state = DRV8874_STATE_INDEPENDENT;
            break;

        case DRV8874_SAFE_ACTION_COUNT:
        default:
            return DRV8874_RESULT_INVALID_ARGUMENT;
    }

    input_result = drv8874_map_port_result(
        config->port.apply_inputs(
            config->port.context,
            &effect->inputs[DRV8874_INPUT_1],
            &effect->inputs[DRV8874_INPUT_2]
        )
    );

    /* Still attempt the input write after a sleep error; report sleep failure first. */
    if (sleep_result != DRV8874_RESULT_OK) {
        return sleep_result;
    }
    return input_result;
}

/* Record accepted safe input commands and clear directional duty. */
static void drv8874_commit_safe_effect(
    drv8874_t *driver,
    const drv8874_safe_action_effect_t *effect
)
{
    driver->input_commands[DRV8874_INPUT_1] = effect->inputs[DRV8874_INPUT_1];
    driver->input_commands[DRV8874_INPUT_2] = effect->inputs[DRV8874_INPUT_2];
    driver->commanded_duty = 0U;
}

/* Request the port's dominant gate, then attempt the configured safe output transaction. */
static drv8874_result_t drv8874_force_safe(drv8874_t *driver)
{
    drv8874_safe_action_effect_t effect;
    drv8874_result_t gate = DRV8874_RESULT_OK;
    drv8874_result_t result;

    if ((driver->config.port.capabilities & DRV8874_CAP_FAULT_GUARD) != 0U) {
        gate = drv8874_map_port_result(
            driver->config.port.force_inhibit(driver->config.port.context)
        );
        if (gate != DRV8874_RESULT_OK) {
            (void)drv8874_record_runtime_error(driver, gate);
        }
    }
    result = drv8874_apply_safe_action(&driver->config, driver->config.fault_action, &effect);
    driver->output_uncertain = (gate != DRV8874_RESULT_OK) || (result != DRV8874_RESULT_OK);
    if (driver->output_uncertain) {
        driver->pending_events |= DRV8874_EVENT_INHIBIT_ERROR;
    }
    if (result != DRV8874_RESULT_OK) {
        (void)drv8874_record_runtime_error(driver, result);
    } else if (gate == DRV8874_RESULT_OK) {
        drv8874_commit_safe_effect(driver, &effect);
    }
    return gate != DRV8874_RESULT_OK ? gate : result;
}

/* Cancel authorization even when a partial hardware write cannot be undone. */
static drv8874_result_t drv8874_enter_output_fault(drv8874_t *driver, drv8874_result_t cause)
{
    (void)drv8874_record_runtime_error(driver, cause);
    driver->fault_latched = true;
    driver->deadline_valid = false;
    driver->next_deadline_us = 0U;
    drv8874_transition_state(driver, DRV8874_STATE_FAULT, DRV8874_EVENT_NONE);
    (void)drv8874_force_safe(driver);
    driver->diagnostics.last_error = cause;
    return cause;
}

/* Commit input commands only after the hardware port accepts both. */
static drv8874_result_t drv8874_apply_input_commands(
    drv8874_t *driver,
    const drv8874_input_command_t inputs[DRV8874_INPUT_COUNT]
)
{
    const drv8874_port_result_t port_result = driver->config.port.apply_inputs(
        driver->config.port.context,
        &inputs[DRV8874_INPUT_1],
        &inputs[DRV8874_INPUT_2]
    );
    const drv8874_result_t result = drv8874_map_port_result(port_result);

    if (port_result == DRV8874_PORT_REJECTED) {
        return drv8874_record_runtime_error(driver, result);
    }

    if (result != DRV8874_RESULT_OK) {
        return drv8874_enter_output_fault(driver, result);
    }

    driver->input_commands[DRV8874_INPUT_1] = inputs[DRV8874_INPUT_1];
    driver->input_commands[DRV8874_INPUT_2] = inputs[DRV8874_INPUT_2];
    return DRV8874_RESULT_OK;
}

/* Select the zero-drive software state for the configured control mode. */
static drv8874_state_t drv8874_awake_state_for_mode(drv8874_control_mode_t mode)
{
    switch (mode) {
        case DRV8874_CONTROL_PH_EN:
            return DRV8874_STATE_IDLE_BRAKE;
        case DRV8874_CONTROL_PWM:
            return DRV8874_STATE_IDLE_COAST;
        case DRV8874_CONTROL_INDEPENDENT:
            return DRV8874_STATE_INDEPENDENT;
        case DRV8874_CONTROL_MODE_COUNT:
        default:
            return DRV8874_STATE_COUNT;
    }
}

/* Sample the physical fault input and retain port read errors. */
static drv8874_result_t drv8874_read_fault_level(drv8874_t *driver, bool *fault_active)
{
    drv8874_result_t result = drv8874_map_port_result(
        driver->config.port.read_fault(driver->config.port.context, fault_active)
    );

    if (result != DRV8874_RESULT_OK) {
        return drv8874_record_runtime_error(driver, result);
    }
    return DRV8874_RESULT_OK;
}

/* Count guarded evidence once per explicit ACK epoch; polling counts sampled edges. */
static void drv8874_note_fault(drv8874_t *driver, uint32_t now_us, bool timed)
{
    const bool guarded = (driver->config.port.capabilities & DRV8874_CAP_FAULT_GUARD) != 0U;
    driver->fault_latched = true;
    driver->diagnostics.last_error = DRV8874_RESULT_FAULT_ACTIVE;
    if (guarded && driver->guarded_assertion_reported) {
        return;
    }
    driver->guarded_assertion_reported = guarded;
    drv8874_increment_saturated(&driver->diagnostics.fault_assertion_count);
    driver->diagnostics.last_fault_time_us = now_us;
    driver->diagnostics.last_fault_time_valid = timed;
    driver->pending_events |= DRV8874_EVENT_FAULT_ASSERTED;
}

/* Latch new faults, cancel pending deadlines and apply the fault action. */
static drv8874_result_t drv8874_handle_fault_sample(
    drv8874_t *driver,
    bool fault_active,
    uint32_t now_us
)
{
    const bool asserted_edge = fault_active && !driver->fault_active;
    drv8874_result_t result;

    /* Preserve historical fault evidence before attempting any safe output. */
    if (asserted_edge) {
        drv8874_note_fault(driver, now_us, true);
    }

    if (!fault_active) {
        if (driver->fault_active) {
            driver->pending_events |= DRV8874_EVENT_FAULT_CLEARED;
        }
        driver->fault_active = false;
        return DRV8874_RESULT_OK;
    }

    driver->fault_active = true;

    if (driver->runtime_state == DRV8874_STATE_SLEEPING) {
        return DRV8874_RESULT_FAULT_ACTIVE;
    }

    if (asserted_edge ||
       ((driver->runtime_state != DRV8874_STATE_FAULT) &&
        (driver->runtime_state != DRV8874_STATE_RECOVERING) &&
        (driver->runtime_state != DRV8874_STATE_RESET_ANCHOR))) {
        result = drv8874_force_safe(driver);

        /* Enter FAULT even if the port action failed; do not claim accepted inputs. */
        driver->deadline_valid = false;
        driver->next_deadline_us = 0U;
        drv8874_transition_state(driver, DRV8874_STATE_FAULT, DRV8874_EVENT_NONE);

        if (result != DRV8874_RESULT_OK) {
            return result;
        }
    }

    return DRV8874_RESULT_FAULT_ACTIVE;
}

/* Transfer a sticky edge into owner-context state; physical pin may already be high. */
static drv8874_result_t drv8874_consume_fault(drv8874_t *driver, uint32_t now_us, bool timed)
{
    drv8874_result_t result;
    bool pending = false;

    if ((driver->config.port.capabilities & DRV8874_CAP_FAULT_GUARD) == 0U) {
        return DRV8874_RESULT_OK;
    }
    result = drv8874_map_port_result(
        driver->config.port.take_fault(driver->config.port.context, &pending)
    );
    if (result != DRV8874_RESULT_OK) {
        return drv8874_enter_output_fault(driver, result);
    }
    if (!pending) {
        return DRV8874_RESULT_OK;
    }
    /* Owner receipt timestamp is not the physical edge timestamp. */
    drv8874_note_fault(driver, now_us, timed);
    driver->deadline_valid = false;
    driver->next_deadline_us = 0U;
    drv8874_transition_state(driver, DRV8874_STATE_FAULT, DRV8874_EVENT_NONE);
    result = drv8874_force_safe(driver);
    return result == DRV8874_RESULT_OK ? DRV8874_RESULT_FAULT_ACTIVE : result;
}

/* =========================================================================
 * API 01: drv8874_init
 * ========================================================================= */

drv8874_result_t drv8874_init(drv8874_t *driver, const drv8874_config_t *config)
{
    drv8874_result_t result;
    drv8874_result_t fallback_result;
    drv8874_safe_action_effect_t effect;
    bool initial_fault_active = false;

    if (driver == NULL) {
        return DRV8874_RESULT_NULL_ARGUMENT;
    }
    if (driver->signature == DRV8874_INSTANCE_SIGNATURE) {
        return DRV8874_RESULT_ALREADY_INITIALIZED;
    }
    if (driver->signature != 0U) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }

    result = drv8874_validate_config(config);
    if (result != DRV8874_RESULT_OK) {
        drv8874_record_init_failure(driver, result, false);
        return result;
    }

    if ((config->port.capabilities & DRV8874_CAP_FAULT_GUARD) != 0U) {
        result = drv8874_map_port_result(config->port.force_inhibit(config->port.context));
        if (result != DRV8874_RESULT_OK) {
            fallback_result = drv8874_apply_safe_action(config, config->fault_action, &effect);
            driver->diagnostics.init_output_uncertain = true;
            if (fallback_result == DRV8874_RESULT_IO_ERROR) {
                drv8874_increment_saturated(&driver->diagnostics.io_error_count);
            }
            drv8874_record_init_failure(driver, result, result == DRV8874_RESULT_IO_ERROR);
            return result;
        }
    }

    result = drv8874_apply_safe_action(config, config->initial_action, &effect);
    if (result != DRV8874_RESULT_OK) {
        fallback_result = drv8874_apply_safe_action(config, config->fault_action, &effect);
        drv8874_record_init_failure(driver, result, result == DRV8874_RESULT_IO_ERROR);
        if (fallback_result != DRV8874_RESULT_OK) {
            driver->diagnostics.init_output_uncertain = true;
        }
        if (fallback_result == DRV8874_RESULT_IO_ERROR) {
            drv8874_increment_saturated(&driver->diagnostics.io_error_count);
        }
        return result;
    }

    if (config->fault_policy == DRV8874_FAULT_LATCH_MANUAL) {
        result = drv8874_map_port_result(
            config->port.read_fault(config->port.context, &initial_fault_active)
        );
        if (result != DRV8874_RESULT_OK) {
            fallback_result = drv8874_apply_safe_action(config, config->fault_action, &effect);
            if (fallback_result != DRV8874_RESULT_OK) {
                driver->diagnostics.init_output_uncertain = true;
                if (fallback_result == DRV8874_RESULT_IO_ERROR) {
                    drv8874_increment_saturated(&driver->diagnostics.io_error_count);
                }
            }
            drv8874_record_init_failure(driver, result, result == DRV8874_RESULT_IO_ERROR);
            return result;
        }

        if (initial_fault_active) {
            result = drv8874_apply_safe_action(config, config->fault_action, &effect);
            if (result != DRV8874_RESULT_OK) {
                driver->diagnostics.init_output_uncertain = true;
                drv8874_record_init_failure(driver, result, result == DRV8874_RESULT_IO_ERROR);
                return result;
            }
            effect.state = DRV8874_STATE_FAULT;
        }
    }

    driver->config = *config;
    driver->runtime_state = effect.state;
    driver->direction = DRV8874_DIRECTION_FORWARD;
    driver->commanded_duty = 0U;
    driver->input_commands[DRV8874_INPUT_1] = effect.inputs[DRV8874_INPUT_1];
    driver->input_commands[DRV8874_INPUT_2] = effect.inputs[DRV8874_INPUT_2];
    driver->fault_active = initial_fault_active;
    /* A guarded binding must receive explicit ACK even at healthy startup. */
    driver->fault_latched = initial_fault_active ||
        ((config->port.capabilities & DRV8874_CAP_FAULT_GUARD) != 0U);
    driver->output_uncertain = false;
    driver->guarded_assertion_reported = false;
    driver->diagnostics.init_output_uncertain = false;
    driver->pending_events = DRV8874_EVENT_NONE;
    driver->next_deadline_us = 0U;
    driver->deadline_valid = false;

    if (initial_fault_active) {
        drv8874_note_fault(driver, 0U, false);
        /* Retain baseline initialization event semantics. */
        driver->pending_events &= (drv8874_events_t)~DRV8874_EVENT_FAULT_ASSERTED;
    }

    /* Publish initialization only after configuration and state have been committed. */
    driver->signature = DRV8874_INSTANCE_SIGNATURE;
    return initial_fault_active ? DRV8874_RESULT_FAULT_ACTIVE : DRV8874_RESULT_OK;
}

/* =========================================================================
 * API 02: drv8874_wake
 * ========================================================================= */

drv8874_result_t drv8874_wake(drv8874_t *driver, uint32_t now_us)
{
    drv8874_result_t result = drv8874_validate_instance(driver);

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    result = drv8874_consume_fault(driver, now_us, true);
    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (driver->runtime_state != DRV8874_STATE_SLEEPING) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_INVALID_STATE);
    }

    if (driver->fault_active || driver->fault_latched) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_FAULT_ACTIVE);
    }

    if (((driver->config.port.capabilities & DRV8874_CAP_SLEEP_CONTROL) == 0U) ||
       (driver->config.port.set_sleep == NULL)) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_UNSUPPORTED);
    }

    /* The sleep API has no timestamp; start a conservative low guard here. */
    driver->next_deadline_us = now_us + DRV8874_SLEEP_MIN_US;
    driver->deadline_valid = true;
    drv8874_transition_state(driver, DRV8874_STATE_WAKE_GUARD, DRV8874_EVENT_NONE);
    return DRV8874_RESULT_ACCEPTED;
}

/* =========================================================================
 * API 03: drv8874_service
 * ========================================================================= */

/* Complete a pending manual recovery without clearing the historical fault latch. */
static drv8874_result_t drv8874_service_recovery(drv8874_t *driver, uint32_t now_us)
{
    drv8874_result_t result;
    drv8874_safe_action_effect_t effect;
    bool fault_active;

    if (!drv8874_deadline_reached(now_us, driver->next_deadline_us)) {
        return DRV8874_RESULT_IN_PROGRESS;
    }

    result = drv8874_read_fault_level(driver, &fault_active);
    if (result != DRV8874_RESULT_OK) {
        driver->deadline_valid = false;
        driver->next_deadline_us = 0U;
        drv8874_transition_state(driver, DRV8874_STATE_FAULT, DRV8874_EVENT_NONE);
        return result;
    }

    result = drv8874_handle_fault_sample(driver, fault_active, now_us);
    if (result == DRV8874_RESULT_FAULT_ACTIVE) {
        driver->deadline_valid = false;
        driver->next_deadline_us = 0U;
        drv8874_transition_state(driver, DRV8874_STATE_FAULT, DRV8874_EVENT_NONE);
        return result;
    }
    if (result != DRV8874_RESULT_OK) {
        return result;
    }

    result = drv8874_apply_safe_action(
        &driver->config,
        driver->config.initial_action,
        &effect
    );
    if (result != DRV8874_RESULT_OK) {
        driver->deadline_valid = false;
        driver->next_deadline_us = 0U;
        drv8874_transition_state(driver, DRV8874_STATE_FAULT, DRV8874_EVENT_NONE);
        return drv8874_enter_output_fault(driver, result);
    }

    /* Recovery restores the initial action without clearing the fault latch. */
    drv8874_commit_safe_effect(driver, &effect);
    driver->output_uncertain = false;
    driver->deadline_valid = false;
    driver->next_deadline_us = 0U;
    drv8874_increment_saturated(&driver->diagnostics.recovery_success_count);
    drv8874_transition_state(
        driver,
        effect.state,
        DRV8874_EVENT_RECOVERY_SUCCEEDED
    );
    return DRV8874_RESULT_OK;
}

/* Inhibit further commands and attempt sleep after an uncertain wake operation. */
static drv8874_result_t drv8874_abort_wake(drv8874_t *driver, drv8874_result_t cause)
{
    return drv8874_enter_output_fault(driver, cause);
}

/* Release nSLEEP only after the low guard; anchor high timing on the next service. */
static drv8874_result_t drv8874_release_sleep(drv8874_t *driver, uint32_t now_us)
{
    drv8874_result_t result;

    if (!drv8874_deadline_reached(now_us, driver->next_deadline_us)) {
        return DRV8874_RESULT_IN_PROGRESS;
    }
    result = drv8874_map_port_result(
        driver->config.port.set_sleep(driver->config.port.context, false)
    );
    if (result != DRV8874_RESULT_OK) {
        return drv8874_abort_wake(driver, result);
    }
    driver->next_deadline_us = now_us;
    drv8874_transition_state(driver, DRV8874_STATE_WAKE_ANCHOR, DRV8874_EVENT_NONE);
    return DRV8874_RESULT_IN_PROGRESS;
}

/* Check physical fault health before publishing wake completion. */
static drv8874_result_t drv8874_complete_wake(drv8874_t *driver, uint32_t now_us)
{
    drv8874_result_t result;
    drv8874_state_t awake_state;
    bool fault_active;
    bool observed = false;

    if (!drv8874_deadline_reached(now_us, driver->next_deadline_us)) {
        return DRV8874_RESULT_IN_PROGRESS;
    }
    if ((driver->config.port.capabilities & DRV8874_CAP_WAKE_OBSERVATION) != 0U) {
        result = drv8874_map_port_result(
            driver->config.port.finish_wake(driver->config.port.context, &observed)
        );
        if (result != DRV8874_RESULT_OK) {
            return drv8874_abort_wake(driver, result);
        }
        if (observed) {
            driver->pending_events |= DRV8874_EVENT_WAKE_INDICATION;
        }
    }
    if (driver->config.fault_policy == DRV8874_FAULT_LATCH_MANUAL) {
        result = drv8874_read_fault_level(driver, &fault_active);
        if (result != DRV8874_RESULT_OK) {
            return drv8874_abort_wake(driver, result);
        }
        result = drv8874_handle_fault_sample(driver, fault_active, now_us);
        if (result != DRV8874_RESULT_OK) {
            return result;
        }
    }
    /* Any edge after observation closure belongs to the operational guard. */
    result = drv8874_consume_fault(driver, now_us, true);
    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    awake_state = drv8874_awake_state_for_mode(driver->config.control_mode);
    if (awake_state == DRV8874_STATE_COUNT) {
        result = drv8874_record_runtime_error(driver, DRV8874_RESULT_INVALID_STATE);
        return drv8874_abort_wake(driver, result);
    }
    driver->deadline_valid = false;
    driver->next_deadline_us = 0U;
    drv8874_transition_state(driver, awake_state, DRV8874_EVENT_WAKE_COMPLETED);
    return DRV8874_RESULT_OK;
}

drv8874_result_t drv8874_service(drv8874_t *driver, uint32_t now_us)
{
    drv8874_result_t result = drv8874_validate_instance(driver);

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    result = drv8874_consume_fault(driver, now_us, true);
    if (result != DRV8874_RESULT_OK) {
        return result;
    }

    switch (driver->runtime_state) {
        case DRV8874_STATE_WAKE_GUARD:
            return drv8874_release_sleep(driver, now_us);

        case DRV8874_STATE_WAKE_ANCHOR:
            driver->next_deadline_us = now_us + driver->config.wake_delay_us;
            drv8874_transition_state(driver, DRV8874_STATE_WAKING, DRV8874_EVENT_NONE);
            return DRV8874_RESULT_IN_PROGRESS;

        case DRV8874_STATE_WAKING:
            return drv8874_complete_wake(driver, now_us);

        case DRV8874_STATE_RESET_ANCHOR:
            /* Timestamp is sampled after the sleep/reset callback returned. */
            driver->next_deadline_us = now_us +
                (driver->config.recovery_delay_us < DRV8874_SLEEP_MIN_US ?
                 DRV8874_SLEEP_MIN_US : driver->config.recovery_delay_us);
            drv8874_transition_state(driver, DRV8874_STATE_RECOVERING, DRV8874_EVENT_NONE);
            return DRV8874_RESULT_IN_PROGRESS;

        case DRV8874_STATE_RECOVERING:
            return drv8874_service_recovery(driver, now_us);

        case DRV8874_STATE_FAULT:
            return driver->fault_active ? DRV8874_RESULT_FAULT_ACTIVE : DRV8874_RESULT_OK;

        case DRV8874_STATE_SLEEPING:
        case DRV8874_STATE_IDLE_BRAKE:
        case DRV8874_STATE_IDLE_COAST:
        case DRV8874_STATE_DRIVING:
        case DRV8874_STATE_INDEPENDENT:
            return DRV8874_RESULT_OK;

        case DRV8874_STATE_UNINITIALIZED:
        case DRV8874_STATE_COUNT:
        default:
            return drv8874_record_runtime_error(driver, DRV8874_RESULT_INVALID_STATE);
    }
}

/* =========================================================================
 * API 04: drv8874_sleep
 * ========================================================================= */

drv8874_result_t drv8874_sleep(drv8874_t *driver)
{
    drv8874_result_t result = drv8874_validate_instance(driver);
    drv8874_safe_action_effect_t effect;

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (driver->runtime_state == DRV8874_STATE_SLEEPING) {
        return DRV8874_RESULT_OK;
    }

    result = drv8874_apply_safe_action(&driver->config, DRV8874_SAFE_SLEEP, &effect);
    if (result != DRV8874_RESULT_OK) {
        if (result == DRV8874_RESULT_UNSUPPORTED &&
            (driver->config.port.capabilities & DRV8874_CAP_SLEEP_CONTROL) == 0U) {
            return drv8874_record_runtime_error(driver, result);
        }
        return drv8874_enter_output_fault(driver, result);
    }

    drv8874_commit_safe_effect(driver, &effect);
    driver->output_uncertain = false;
    driver->deadline_valid = false;
    driver->next_deadline_us = 0U;
    drv8874_transition_state(driver, DRV8874_STATE_SLEEPING, DRV8874_EVENT_NONE);
    return DRV8874_RESULT_OK;
}

/* Map logical drive fraction to inputs (TI SLVSF66A tables 3 and 4). */
static void drv8874_encode_drive(
    const drv8874_config_t *config,
    drv8874_direction_t direction,
    drv8874_duty_t duty,
    drv8874_input_command_t inputs[DRV8874_INPUT_COUNT]
)
{
    const drv8874_input_t drive_pin = direction == DRV8874_DIRECTION_FORWARD ?
        DRV8874_INPUT_1 : DRV8874_INPUT_2;
    const drv8874_input_t other_pin = direction == DRV8874_DIRECTION_FORWARD ?
        DRV8874_INPUT_2 : DRV8874_INPUT_1;

    if (config->control_mode == DRV8874_CONTROL_PH_EN) {
        inputs[DRV8874_INPUT_1].kind = DRV8874_INPUT_PWM;
        inputs[DRV8874_INPUT_1].duty = duty;
        inputs[DRV8874_INPUT_2].kind = direction == DRV8874_DIRECTION_FORWARD ?
            DRV8874_INPUT_HIGH : DRV8874_INPUT_LOW;
    } else if (config->pwm_mode == DRV8874_PWM_DRIVE_BRAKE) {
        inputs[drive_pin].kind = DRV8874_INPUT_HIGH;
        inputs[other_pin].kind = DRV8874_INPUT_PWM;
        inputs[other_pin].duty = (drv8874_duty_t)(DRV8874_DUTY_MAX - duty);
    } else {
        inputs[drive_pin].kind = DRV8874_INPUT_PWM;
        inputs[drive_pin].duty = duty;
    }
}

/* =========================================================================
 * API 05: drv8874_drive
 * ========================================================================= */

drv8874_result_t drv8874_drive(
    drv8874_t *driver,
    drv8874_direction_t direction,
    drv8874_duty_t duty
)
{
    drv8874_result_t result = drv8874_validate_instance(driver);
    drv8874_input_command_t inputs[DRV8874_INPUT_COUNT] = {
        {DRV8874_INPUT_LOW, 0U},
        {DRV8874_INPUT_LOW, 0U}
    };

    if (result != DRV8874_RESULT_OK) {
        return result;
    }

    if (((unsigned int)direction >= (unsigned int)DRV8874_DIRECTION_COUNT) ||
       (duty == 0U) ||
       (duty > DRV8874_DUTY_MAX)) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_INVALID_ARGUMENT);
    }

    if ((driver->config.control_mode != DRV8874_CONTROL_PH_EN) &&
       (driver->config.control_mode != DRV8874_CONTROL_PWM)) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_UNSUPPORTED);
    }

    if ((duty == DRV8874_DUTY_MAX) && drv8874_imode_is_cbc(driver->config.imode)) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_UNSUPPORTED);
    }

    if (driver->fault_active || driver->fault_latched ||
       (driver->runtime_state == DRV8874_STATE_FAULT) ||
       (driver->runtime_state == DRV8874_STATE_RECOVERING)) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_FAULT_ACTIVE);
    }

    if ((driver->runtime_state != DRV8874_STATE_IDLE_BRAKE) &&
       (driver->runtime_state != DRV8874_STATE_IDLE_COAST) &&
       (driver->runtime_state != DRV8874_STATE_DRIVING)) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_INVALID_STATE);
    }

    /* A reversal must not be issued while a nonzero drive command is active. */
    if ((driver->runtime_state == DRV8874_STATE_DRIVING) &&
       (driver->commanded_duty != 0U) &&
       (driver->direction != direction)) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_INVALID_STATE);
    }

    drv8874_encode_drive(&driver->config, direction, duty, inputs);

    result = drv8874_apply_input_commands(driver, inputs);
    if (result != DRV8874_RESULT_OK) {
        return result;
    }

    driver->direction = direction;
    driver->commanded_duty = duty;
    drv8874_transition_state(driver, DRV8874_STATE_DRIVING, DRV8874_EVENT_NONE);
    return DRV8874_RESULT_OK;
}

/* =========================================================================
 * API 06: drv8874_brake
 * ========================================================================= */

drv8874_result_t drv8874_brake(drv8874_t *driver)
{
    drv8874_result_t result = drv8874_validate_instance(driver);
    drv8874_safe_action_effect_t effect;

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (driver->config.control_mode == DRV8874_CONTROL_INDEPENDENT) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_UNSUPPORTED);
    }
    if (driver->fault_active || driver->fault_latched ||
       (driver->runtime_state == DRV8874_STATE_FAULT) ||
       (driver->runtime_state == DRV8874_STATE_RECOVERING)) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_FAULT_ACTIVE);
    }
    if ((driver->runtime_state != DRV8874_STATE_IDLE_BRAKE) &&
       (driver->runtime_state != DRV8874_STATE_IDLE_COAST) &&
       (driver->runtime_state != DRV8874_STATE_DRIVING)) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_INVALID_STATE);
    }

    result = drv8874_apply_safe_action(&driver->config, DRV8874_SAFE_BRAKE, &effect);
    if (result != DRV8874_RESULT_OK) {
        return drv8874_enter_output_fault(driver, result);
    }

    drv8874_commit_safe_effect(driver, &effect);
    drv8874_transition_state(driver, effect.state, DRV8874_EVENT_NONE);
    return DRV8874_RESULT_OK;
}

/* =========================================================================
 * API 07: drv8874_coast
 * ========================================================================= */

drv8874_result_t drv8874_coast(drv8874_t *driver)
{
    drv8874_result_t result = drv8874_validate_instance(driver);
    drv8874_safe_action_effect_t effect;

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (driver->config.control_mode != DRV8874_CONTROL_PWM) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_UNSUPPORTED);
    }
    if (driver->fault_active || driver->fault_latched ||
       (driver->runtime_state == DRV8874_STATE_FAULT) ||
       (driver->runtime_state == DRV8874_STATE_RECOVERING)) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_FAULT_ACTIVE);
    }
    if ((driver->runtime_state != DRV8874_STATE_IDLE_BRAKE) &&
       (driver->runtime_state != DRV8874_STATE_IDLE_COAST) &&
       (driver->runtime_state != DRV8874_STATE_DRIVING)) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_INVALID_STATE);
    }

    result = drv8874_apply_safe_action(&driver->config, DRV8874_SAFE_COAST, &effect);
    if (result != DRV8874_RESULT_OK) {
        return drv8874_enter_output_fault(driver, result);
    }

    drv8874_commit_safe_effect(driver, &effect);
    drv8874_transition_state(driver, effect.state, DRV8874_EVENT_NONE);
    return DRV8874_RESULT_OK;
}

/* =========================================================================
 * API 08: drv8874_set_half_bridge
 * ========================================================================= */

drv8874_result_t drv8874_set_half_bridge(
    drv8874_t *driver,
    drv8874_half_bridge_t half_bridge,
    const drv8874_half_bridge_command_t *command
)
{
    drv8874_result_t result = drv8874_validate_instance(driver);
    drv8874_input_command_t inputs[DRV8874_INPUT_COUNT];
    drv8874_input_t selected_input;
    drv8874_capabilities_t required_pwm_capability;

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (command == NULL) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_NULL_ARGUMENT);
    }
    if (((unsigned int)half_bridge >= (unsigned int)DRV8874_HALF_BRIDGE_COUNT) ||
       ((unsigned int)command->kind >= (unsigned int)DRV8874_HALF_BRIDGE_COMMAND_KIND_COUNT) ||
       ((command->kind == DRV8874_HALF_BRIDGE_PWM) && (command->duty > DRV8874_DUTY_MAX))) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_INVALID_ARGUMENT);
    }
    if (driver->config.control_mode != DRV8874_CONTROL_INDEPENDENT) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_UNSUPPORTED);
    }
    if (driver->fault_active || driver->fault_latched ||
       (driver->runtime_state == DRV8874_STATE_FAULT) ||
       (driver->runtime_state == DRV8874_STATE_RECOVERING)) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_FAULT_ACTIVE);
    }
    if (driver->runtime_state != DRV8874_STATE_INDEPENDENT) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_INVALID_STATE);
    }

    selected_input = (half_bridge == DRV8874_HALF_BRIDGE_1)
        ? DRV8874_INPUT_1
        : DRV8874_INPUT_2;
    required_pwm_capability = (selected_input == DRV8874_INPUT_1)
        ? DRV8874_CAP_PWM_IN1
        : DRV8874_CAP_PWM_IN2;

    if ((command->kind == DRV8874_HALF_BRIDGE_PWM) &&
       ((driver->config.port.capabilities & required_pwm_capability) == 0U)) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_UNSUPPORTED);
    }

    inputs[DRV8874_INPUT_1] = driver->input_commands[DRV8874_INPUT_1];
    inputs[DRV8874_INPUT_2] = driver->input_commands[DRV8874_INPUT_2];
    inputs[selected_input].duty = 0U;

    switch (command->kind) {
        case DRV8874_HALF_BRIDGE_LOW_SIDE_ON:
            inputs[selected_input].kind = DRV8874_INPUT_LOW;
            break;
        case DRV8874_HALF_BRIDGE_HIGH_SIDE_ON:
            inputs[selected_input].kind = DRV8874_INPUT_HIGH;
            break;
        case DRV8874_HALF_BRIDGE_PWM:
            inputs[selected_input].kind = DRV8874_INPUT_PWM;
            inputs[selected_input].duty = command->duty;
            break;
        case DRV8874_HALF_BRIDGE_COMMAND_KIND_COUNT:
        default:
            return drv8874_record_runtime_error(driver, DRV8874_RESULT_INVALID_ARGUMENT);
    }

    return drv8874_apply_input_commands(driver, inputs);
}

/* =========================================================================
 * API 09: drv8874_poll_fault
 * ========================================================================= */

drv8874_result_t drv8874_poll_fault(drv8874_t *driver, uint32_t now_us)
{
    drv8874_result_t result = drv8874_validate_instance(driver);
    bool fault_active;

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    result = drv8874_consume_fault(driver, now_us, true);
    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (((driver->config.port.capabilities & DRV8874_CAP_FAULT_READ) == 0U) ||
       (driver->config.port.read_fault == NULL)) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_UNSUPPORTED);
    }

    /* The observing port captures startup evidence; a live low is not classified
     * by polling until finish_wake closes that explicitly selected interval. */
    if ((driver->config.port.capabilities & DRV8874_CAP_WAKE_OBSERVATION) != 0U &&
        (driver->runtime_state == DRV8874_STATE_WAKE_ANCHOR ||
         driver->runtime_state == DRV8874_STATE_WAKING)) {
        return DRV8874_RESULT_IN_PROGRESS;
    }
    result = drv8874_read_fault_level(driver, &fault_active);
    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    return drv8874_handle_fault_sample(driver, fault_active, now_us);
}

/* =========================================================================
 * API 10: drv8874_request_recovery
 * ========================================================================= */

/* Assert sleep before attempting a reset of latched-off hardware OCP. */
static drv8874_result_t drv8874_start_sleep_reset(drv8874_t *driver, uint32_t now_us)
{
    drv8874_result_t result = drv8874_force_safe(driver);

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    drv8874_increment_saturated(&driver->diagnostics.recovery_attempt_count);
    driver->next_deadline_us = now_us;
    driver->deadline_valid = true;
    drv8874_transition_state(
        driver,
        DRV8874_STATE_RESET_ANCHOR,
        DRV8874_EVENT_RECOVERY_STARTED
    );
    return DRV8874_RESULT_ACCEPTED;
}

drv8874_result_t drv8874_request_recovery(drv8874_t *driver, uint32_t now_us)
{
    drv8874_result_t result = drv8874_validate_instance(driver);
    bool fault_active;

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    result = drv8874_consume_fault(driver, now_us, true);
    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (driver->runtime_state != DRV8874_STATE_FAULT) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_INVALID_STATE);
    }
    if (((driver->config.port.capabilities & DRV8874_CAP_FAULT_READ) == 0U) ||
       (driver->config.port.read_fault == NULL)) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_UNSUPPORTED);
    }

    if ((driver->config.port.capabilities & DRV8874_CAP_SLEEP_CONTROL) == 0U) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_UNSUPPORTED);
    }
    if (drv8874_imode_is_latched(driver->config.imode)) {
        return drv8874_start_sleep_reset(driver, now_us);
    }

    result = drv8874_read_fault_level(driver, &fault_active);
    if (result != DRV8874_RESULT_OK) {
        return result;
    }

    result = drv8874_handle_fault_sample(driver, fault_active, now_us);
    if (result == DRV8874_RESULT_FAULT_ACTIVE) {
        return result;
    }
    if (result != DRV8874_RESULT_OK) {
        return result;
    }

    drv8874_increment_saturated(&driver->diagnostics.recovery_attempt_count);
    driver->next_deadline_us = now_us + driver->config.recovery_delay_us;
    driver->deadline_valid = true;
    drv8874_transition_state(
        driver,
        DRV8874_STATE_RECOVERING,
        DRV8874_EVENT_RECOVERY_STARTED
    );
    return DRV8874_RESULT_ACCEPTED;
}

/* =========================================================================
 * API 11: drv8874_read_current_ma
 * ========================================================================= */

drv8874_result_t drv8874_read_current_ma(drv8874_t *driver, uint32_t *current_ma)
{
    drv8874_result_t result = drv8874_validate_instance(driver);
    drv8874_port_result_t port_result;
    uint32_t value = 0U;

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (current_ma == NULL) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_NULL_ARGUMENT);
    }
    if (((driver->config.port.capabilities & DRV8874_CAP_CURRENT_READ) == 0U) ||
       (driver->config.port.read_current_ma == NULL)) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_UNSUPPORTED);
    }

    port_result = driver->config.port.read_current_ma(
        driver->config.port.context,
        &value
    );
    result = drv8874_map_port_result(port_result);
    if (result != DRV8874_RESULT_OK) {
        return drv8874_record_runtime_error(driver, result);
    }
    *current_ma = value;
    return DRV8874_RESULT_OK;
}

/* =========================================================================
 * API 12: drv8874_get_snapshot
 * ========================================================================= */

drv8874_result_t drv8874_get_snapshot(const drv8874_t *driver, drv8874_snapshot_t *snapshot)
{
    drv8874_result_t result = drv8874_validate_instance(driver);

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (snapshot == NULL) {
        return DRV8874_RESULT_NULL_ARGUMENT;
    }

    snapshot->state = driver->runtime_state;
    snapshot->direction = driver->direction;
    snapshot->commanded_duty = driver->commanded_duty;
    snapshot->fault_active = driver->fault_active;
    snapshot->fault_latched = driver->fault_latched;
    snapshot->output_uncertain = driver->output_uncertain;
    return DRV8874_RESULT_OK;
}

/* =========================================================================
 * API 13: drv8874_peek_events
 * ========================================================================= */

drv8874_result_t drv8874_peek_events(const drv8874_t *driver, drv8874_events_t *events)
{
    drv8874_result_t result = drv8874_validate_instance(driver);

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (events == NULL) {
        return DRV8874_RESULT_NULL_ARGUMENT;
    }

    *events = driver->pending_events;
    return DRV8874_RESULT_OK;
}

/* =========================================================================
 * API 14: drv8874_take_events
 * ========================================================================= */

drv8874_result_t drv8874_take_events(drv8874_t *driver, drv8874_events_t *events)
{
    drv8874_result_t result = drv8874_validate_instance(driver);

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (events == NULL) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_NULL_ARGUMENT);
    }

    /* The application serializes access; event consumption needs no internal queue. */
    *events = driver->pending_events;
    driver->pending_events = DRV8874_EVENT_NONE;
    return DRV8874_RESULT_OK;
}

/* =========================================================================
 * API 15: drv8874_get_schedule
 * ========================================================================= */

drv8874_result_t drv8874_get_schedule(const drv8874_t *driver, drv8874_schedule_t *schedule)
{
    drv8874_result_t result = drv8874_validate_instance(driver);

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (schedule == NULL) {
        return DRV8874_RESULT_NULL_ARGUMENT;
    }

    schedule->deadline_valid = driver->deadline_valid;
    schedule->next_deadline_us = driver->next_deadline_us;
    return DRV8874_RESULT_OK;
}

/* =========================================================================
 * API 16: drv8874_get_diagnostics
 * ========================================================================= */

drv8874_result_t drv8874_get_diagnostics(
    const drv8874_t *driver,
    drv8874_diagnostics_t *diagnostics
)
{
    if ((driver == NULL) || (diagnostics == NULL)) {
        return DRV8874_RESULT_NULL_ARGUMENT;
    }
    if ((driver->signature != 0U) &&
       (driver->signature != DRV8874_INSTANCE_SIGNATURE)) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }

    *diagnostics = driver->diagnostics;
    return DRV8874_RESULT_OK;
}

/* =========================================================================
 * API 17: drv8874_clear_fault_latch
 * ========================================================================= */

drv8874_result_t drv8874_clear_fault_latch(drv8874_t *driver)
{
    drv8874_result_t result = drv8874_validate_instance(driver);
    bool fault_active;
    uint32_t prior_count;

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    result = drv8874_consume_fault(driver, 0U, false);
    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (driver->runtime_state != DRV8874_STATE_SLEEPING || driver->output_uncertain) {
        return drv8874_record_runtime_error(driver, driver->fault_active ?
            DRV8874_RESULT_FAULT_ACTIVE : DRV8874_RESULT_INVALID_STATE);
    }
    if ((driver->config.port.capabilities & DRV8874_CAP_FAULT_READ) != 0U) {
        result = drv8874_read_fault_level(driver, &fault_active);
        if (result != DRV8874_RESULT_OK) {
            driver->fault_latched = true;
            return result;
        }
        prior_count = driver->diagnostics.fault_assertion_count;
        result = drv8874_handle_fault_sample(driver, fault_active, 0U);
        if (prior_count != driver->diagnostics.fault_assertion_count) {
            driver->diagnostics.last_fault_time_valid = false;
        }
        if (result != DRV8874_RESULT_OK) {
            return result;
        }
    } else if (driver->fault_active) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_FAULT_ACTIVE);
    }
    if ((driver->config.port.capabilities & DRV8874_CAP_FAULT_GUARD) != 0U) {
        result = drv8874_map_port_result(driver->config.port.rearm(driver->config.port.context));
        if (result != DRV8874_RESULT_OK) {
            driver->fault_latched = true;
            return drv8874_record_runtime_error(driver, result);
        }
    }
    driver->fault_latched = false;
    driver->guarded_assertion_reported = false;
    return DRV8874_RESULT_OK;
}

/* =========================================================================
 * API 18: drv8874_reset_diagnostics
 * ========================================================================= */

drv8874_result_t drv8874_reset_diagnostics(drv8874_t *driver)
{
    drv8874_result_t result = drv8874_validate_instance(driver);
    const drv8874_diagnostics_t cleared = {0};

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    const bool uncertain = driver->diagnostics.init_output_uncertain;
    driver->diagnostics = cleared;
    driver->diagnostics.init_output_uncertain = uncertain;
    return DRV8874_RESULT_OK;
}

/* =========================================================================
 * API 19: drv8874_get_capabilities
 * ========================================================================= */

drv8874_result_t drv8874_get_capabilities(
    const drv8874_t *driver,
    drv8874_capabilities_t *capabilities
)
{
    drv8874_result_t result = drv8874_validate_instance(driver);

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (capabilities == NULL) {
        return DRV8874_RESULT_NULL_ARGUMENT;
    }

    *capabilities = driver->config.port.capabilities;
    return DRV8874_RESULT_OK;
}

/* =========================================================================
 * API 20: drv8874_get_imode_info
 * ========================================================================= */

drv8874_result_t drv8874_get_imode_info(const drv8874_t *driver, drv8874_imode_info_t *info)
{
    drv8874_result_t result = drv8874_validate_instance(driver);

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (info == NULL) {
        return DRV8874_RESULT_NULL_ARGUMENT;
    }
    info->imode = driver->config.imode;
    info->ocp_response = drv8874_imode_is_latched(info->imode) ?
        DRV8874_OCP_LATCHED_OFF : DRV8874_OCP_AUTO_RETRY;
    if (driver->config.control_mode == DRV8874_CONTROL_INDEPENDENT) {
        info->chopping = DRV8874_CHOPPING_DISABLED;
    } else {
        info->chopping = drv8874_imode_is_cbc(info->imode) ?
            DRV8874_CHOPPING_CBC : DRV8874_CHOPPING_FIXED_OFF_TIME;
    }
    info->nfault_reports_chopping = info->chopping == DRV8874_CHOPPING_CBC;
    return DRV8874_RESULT_OK;
}

/* Translate pure conversion errors without claiming any physical fault cause. */
static drv8874_result_t drv8874_map_ipropi_status(drv8874_ipropi_status_t status)
{
    switch (status) {
        case DRV8874_IPROPI_OK:
            return DRV8874_RESULT_OK;
        case DRV8874_IPROPI_INVALID_ARGUMENT:
            return DRV8874_RESULT_INVALID_ARGUMENT;
        case DRV8874_IPROPI_INVALID_PATH:
            return DRV8874_RESULT_SAMPLE_INVALID;
        case DRV8874_IPROPI_STALE:
            return DRV8874_RESULT_SAMPLE_STALE;
        case DRV8874_IPROPI_SATURATED:
            return DRV8874_RESULT_SAMPLE_SATURATED;
        case DRV8874_IPROPI_RANGE:
            return DRV8874_RESULT_SAMPLE_RANGE;
        default:
            return DRV8874_RESULT_SAMPLE_INVALID;
    }
}

/* Check that the actual reported path is compatible with the configured bridge. */
static bool drv8874_ipropi_path_matches(
    const drv8874_t *driver,
    drv8874_ipropi_path_t path
)
{
    if (driver->config.control_mode == DRV8874_CONTROL_INDEPENDENT) {
        return driver->runtime_state == DRV8874_STATE_INDEPENDENT &&
            path == DRV8874_IPROPI_PATH_INDEPENDENT_SUM;
    }
    if (driver->runtime_state == DRV8874_STATE_IDLE_BRAKE) {
        return path == DRV8874_IPROPI_PATH_BRAKE;
    }
    return driver->runtime_state == DRV8874_STATE_DRIVING &&
        (path == DRV8874_IPROPI_PATH_DRIVE || path == DRV8874_IPROPI_PATH_BRAKE);
}

/* =========================================================================
 * API 21: drv8874_read_ipropi
 * ========================================================================= */

drv8874_result_t drv8874_read_ipropi(
    drv8874_t *driver,
    const drv8874_ipropi_calibration_t *cal,
    uint32_t now_us,
    drv8874_ipropi_sample_t *sample
)
{
    drv8874_result_t result = drv8874_validate_instance(driver);
    drv8874_ipropi_raw_t raw = {0};
    drv8874_ipropi_sample_t value;

    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (cal == NULL || sample == NULL) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_NULL_ARGUMENT);
    }
    if ((driver->config.port.capabilities & DRV8874_CAP_IPROPI_RAW) == 0U) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_UNSUPPORTED);
    }
    result = drv8874_consume_fault(driver, now_us, true);
    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (driver->fault_active || driver->fault_latched || driver->output_uncertain) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_FAULT_ACTIVE);
    }
    if (driver->runtime_state != DRV8874_STATE_DRIVING &&
        driver->runtime_state != DRV8874_STATE_IDLE_BRAKE &&
        driver->runtime_state != DRV8874_STATE_INDEPENDENT) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_SAMPLE_INVALID);
    }
    result = drv8874_map_port_result(
        driver->config.port.read_ipropi_raw(driver->config.port.context, &raw)
    );
    if (result != DRV8874_RESULT_OK) {
        return drv8874_record_runtime_error(driver, result);
    }
    result = drv8874_consume_fault(driver, now_us, true);
    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (!drv8874_ipropi_path_matches(driver, raw.path)) {
        return drv8874_record_runtime_error(driver, DRV8874_RESULT_SAMPLE_INVALID);
    }
    result = drv8874_map_ipropi_status(drv8874_ipropi_convert(cal, &raw, now_us, &value));
    if (result != DRV8874_RESULT_OK) {
        return drv8874_record_runtime_error(driver, result);
    }
    result = drv8874_consume_fault(driver, now_us, true);
    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    *sample = value;
    return DRV8874_RESULT_OK;
}

/* Validate the declared strap against the control mode and clock capabilities. */
static bool drv8874_board_digital_valid(
    const drv8874_config_t *config,
    const drv8874_board_t *board
)
{
    const drv8874_pmode_t expected[] = {
        DRV8874_PMODE_LOW, DRV8874_PMODE_HIGH, DRV8874_PMODE_HIZ
    };
    if (board->pmode != expected[config->control_mode] || board->imode != config->imode ||
        board->vm_min_mv < 4500U || board->vm_max_mv > 37000U ||
        board->vm_min_mv > board->vm_max_mv ||
        board->peak_output_ma == 0U || board->peak_output_ma > 6000U) {
        return false;
    }
    const drv8874_capabilities_t caps = config->port.capabilities;
    return board->pwm_hz[0] <= DRV8874_PWM_MAX_HZ &&
           board->pwm_hz[1] <= DRV8874_PWM_MAX_HZ &&
           ((board->pwm_hz[0] != 0U) == ((caps & DRV8874_CAP_PWM_IN1) != 0U)) &&
           ((board->pwm_hz[1] != 0U) == ((caps & DRV8874_CAP_PWM_IN2) != 0U)) &&
           ((caps & DRV8874_CAP_PWM_PAIR) == 0U ||
            (board->pwm_hz[0] != 0U && board->pwm_hz[0] == board->pwm_hz[1]));
}

/* Check declared analog envelope against TI recommended operating conditions. */
static bool drv8874_board_analog_valid(const drv8874_board_t *board)
{
    return board->current_topology > DRV8874_CURRENT_UNSPECIFIED &&
           board->current_topology < DRV8874_CURRENT_TOPOLOGY_COUNT &&
           board->vref_min_uv > 0U && board->vref_min_uv <= board->vref_max_uv &&
           board->vref_max_uv <= 3600000U && board->mirror_peak_ua > 0U &&
           board->mirror_peak_ua <= 3000U && board->sense_margin_uv <= 3600000U;
}

/* Validate the resistor circuit and compute nominal-gain trip estimates. */
static drv8874_result_t drv8874_board_resistor(
    const drv8874_config_t *config,
    const drv8874_board_t *board,
    drv8874_board_info_t *info
)
{
    if (board->resistor_min_mohm == 0U ||
        board->resistor_min_mohm > board->resistor_max_mohm ||
        board->resistor_max_mohm > 10000000U) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }
    if (board->current_topology == DRV8874_CURRENT_SENSE_ONLY) {
        /* uA*mOhm/1000 = uV; keep exact cross-products for strict headroom. */
        const uint64_t voltage = (uint64_t)board->mirror_peak_ua * board->resistor_max_mohm +
            (uint64_t)board->sense_margin_uv * 1000U;
        return voltage < (uint64_t)board->vref_min_uv * 1000U ?
            DRV8874_RESULT_OK : DRV8874_RESULT_INVALID_ARGUMENT;
    }
    if (config->control_mode == DRV8874_CONTROL_INDEPENDENT) {
        return DRV8874_RESULT_UNSUPPORTED;
    }
    /* Reject a nominal trip beyond the device/declared peak or IPROPI current rating. */
    const uint64_t lo_den = (uint64_t)board->resistor_max_mohm * DRV8874_IPROPI_NOMINAL_NA_PER_A;
    const uint64_t hi_den = (uint64_t)board->resistor_min_mohm * DRV8874_IPROPI_NOMINAL_NA_PER_A;
    const uint64_t low = (uint64_t)board->vref_min_uv * UINT64_C(1000000000) / lo_den;
    const uint64_t high = ((uint64_t)board->vref_max_uv * UINT64_C(1000000000) +
                           hi_den - 1U) / hi_den;
    if (low == 0U || high > board->peak_output_ma ||
        (uint64_t)board->vref_max_uv * 1000U >
            (uint64_t)board->mirror_peak_ua * board->resistor_min_mohm) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }
    info->regulation_requested = true;
    info->trip_low_ma = (uint32_t)low;
    info->trip_high_ma = (uint32_t)high;
    return DRV8874_RESULT_OK;
}

/* =========================================================================
 * API 22: drv8874_validate_board
 * ========================================================================= */

drv8874_result_t drv8874_validate_board(
    const drv8874_config_t *config,
    const drv8874_board_t *board,
    drv8874_board_info_t *info
)
{
    drv8874_board_info_t value = {0};
    drv8874_result_t result = drv8874_validate_config(config);
    if (result != DRV8874_RESULT_OK) {
        return result;
    }
    if (board == NULL || info == NULL) {
        return DRV8874_RESULT_NULL_ARGUMENT;
    }
    if (!drv8874_board_digital_valid(config, board) || !drv8874_board_analog_valid(board)) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }
    if (board->current_topology == DRV8874_CURRENT_GROUNDED) {
        if (board->resistor_min_mohm != 0U || board->resistor_max_mohm != 0U ||
            (config->port.capabilities & DRV8874_CAP_IPROPI_RAW) != 0U) {
            return DRV8874_RESULT_INVALID_ARGUMENT;
        }
    } else {
        result = drv8874_board_resistor(config, board, &value);
        if (result != DRV8874_RESULT_OK) {
            return result;
        }
    }
    *info = value;
    return DRV8874_RESULT_OK;
}

/* =========================================================================
 * API 23: drv8874_init_checked
 * ========================================================================= */

drv8874_result_t drv8874_init_checked(
    drv8874_t *driver,
    const drv8874_config_t *config,
    const drv8874_board_t *board
)
{
    drv8874_board_info_t info;
    if (driver == NULL) {
        return DRV8874_RESULT_NULL_ARGUMENT;
    }
    const drv8874_result_t result = drv8874_validate_board(config, board, &info);
    return result == DRV8874_RESULT_OK ? drv8874_init(driver, config) : result;
}
