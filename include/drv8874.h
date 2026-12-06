/**
 * @file drv8874.h
 * @brief Portable, non-blocking DRV8874 motor-driver core interface.
 *
 * @details
 * Owns device-level state, command validation, fault latching, deadlines and
 * diagnostics. Hardware access is delegated to port callbacks; system motion
 * authority remains with Motor Control and Fault Manager.
 *
 * Instances and port contexts are caller-owned. All API calls and callbacks
 * run in serialized application context; no internal ISR synchronization is
 * provided. Callbacks must be bounded and must not re-enter the core.
 *
 * Project policy intentionally excludes automatic fault recovery. A cleared
 * nFAULT level does not authorize motion until explicit system recovery and
 * latch-clear policy has completed. Software state and accepted commands do
 * not establish mechanical standstill or independently verify motor outputs.
 */
#ifndef DRV8874_H_
#define DRV8874_H_

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Portable driver API major version. */
#define DRV8874_API_VERSION_MAJOR (2U)
/** @brief Portable driver API minor version. */
#define DRV8874_API_VERSION_MINOR (0U)
/** @brief Maximum normalized duty representing 100.00 percent. */
#define DRV8874_DUTY_MAX           (10000U)
/** @brief Zero initializer for a portable driver instance. */
#define DRV8874_INSTANCE_INITIALIZER {0}

/** @brief Normalized PWM duty type in the range 0..DRV8874_DUTY_MAX. */
typedef uint16_t drv8874_duty_t;
/** @brief Bitmask type describing hardware-port capabilities. */
typedef uint32_t drv8874_capabilities_t;
/** @brief Bitmask type for driver-generated pending events. */
typedef uint32_t drv8874_events_t;

/** @brief Port can generate PWM on DRV8874 IN1. */
#define DRV8874_CAP_PWM_IN1       (1UL << 0)
/** @brief Port can generate PWM on DRV8874 IN2. */
#define DRV8874_CAP_PWM_IN2       (1UL << 1)
/** @brief Port can actively control nSLEEP. */
#define DRV8874_CAP_SLEEP_CONTROL (1UL << 2)
/** @brief Port can read active-low nFAULT state. */
#define DRV8874_CAP_FAULT_READ    (1UL << 3)
/** @brief Port can provide calibrated motor current in milliamps. */
#define DRV8874_CAP_CURRENT_READ  (1UL << 4)

/** @brief No pending events. */
#define DRV8874_EVENT_NONE               (0UL)
/** @brief Portable runtime state changed. */
#define DRV8874_EVENT_STATE_CHANGED      (1UL << 0)
/** @brief Non-blocking wake delay completed successfully. */
#define DRV8874_EVENT_WAKE_COMPLETED     (1UL << 1)
/** @brief A new active nFAULT sample was observed. */
#define DRV8874_EVENT_FAULT_ASSERTED     (1UL << 2)
/** @brief nFAULT physical level was observed cleared. */
#define DRV8874_EVENT_FAULT_CLEARED      (1UL << 3)
/** @brief Explicit manual recovery was started. */
#define DRV8874_EVENT_RECOVERY_STARTED   (1UL << 4)
/** @brief Manual recovery completed; the historical latch remains. */
#define DRV8874_EVENT_RECOVERY_SUCCEEDED (1UL << 5)
/** @brief A hardware-port operation returned an I/O error. */
#define DRV8874_EVENT_IO_ERROR           (1UL << 6)

/** @brief Result codes returned by portable driver operations. */
typedef enum {
    DRV8874_RESULT_OK = 0, /**< Operation completed successfully. */
    DRV8874_RESULT_ACCEPTED, /**< Non-blocking request was accepted. */
    DRV8874_RESULT_IN_PROGRESS, /**< Operation/deadline is still progressing. */
    DRV8874_RESULT_NULL_ARGUMENT, /**< Required pointer argument was NULL. */
    DRV8874_RESULT_INVALID_ARGUMENT, /**< Argument/configuration value is invalid. */
    DRV8874_RESULT_ALREADY_INITIALIZED, /**< Instance has already been initialized. */
    DRV8874_RESULT_NOT_INITIALIZED, /**< Instance has not completed initialization. */
    DRV8874_RESULT_INVALID_STATE, /**< Request is not legal in current runtime state. */
    DRV8874_RESULT_UNSUPPORTED, /**< Required hardware-port capability is absent. */
    DRV8874_RESULT_IO_ERROR, /**< Hardware-port operation failed. */
    DRV8874_RESULT_TIMEOUT, /**< Bounded driver deadline failed/expired. */
    DRV8874_RESULT_FAULT_ACTIVE /**< Driver fault is active or blocks requested action. */
} drv8874_result_t;

/** @brief Result contract implemented by platform-port callbacks. */
typedef enum {
    DRV8874_PORT_OK = 0, /**< Port operation completed successfully. */
    DRV8874_PORT_UNSUPPORTED, /**< Requested hardware operation is unavailable. */
    DRV8874_PORT_ERROR /**< Platform hardware/I/O operation failed. */
} drv8874_port_result_t;

/** @brief DRV8874 input-control mode selected for portable command mapping. */
typedef enum {
    DRV8874_CONTROL_PH_EN = 0, /**< PH/EN mode: one direction GPIO plus one enable/PWM input. */
    DRV8874_CONTROL_PWM, /**< PWM mode using driver input truth-table semantics. */
    DRV8874_CONTROL_INDEPENDENT, /**< Independent half-bridge control mode. */
    DRV8874_CONTROL_MODE_COUNT /**< Number of control modes; not a runtime mode. */
} drv8874_control_mode_t;

/** @brief Internal portable driver runtime state. */
typedef enum {
    DRV8874_STATE_UNINITIALIZED = 0, /**< drv8874_init() not successfully completed. */
    DRV8874_STATE_SLEEPING, /**< Driver held in sleep-safe state. */
    DRV8874_STATE_WAKING, /**< Wake delay deadline is pending. */
    DRV8874_STATE_IDLE_BRAKE, /**< Awake with brake command; no drive duty. */
    DRV8874_STATE_IDLE_COAST, /**< Awake with coast command; no drive duty. */
    DRV8874_STATE_DRIVING, /**< Normal directional nonzero drive active. */
    DRV8874_STATE_INDEPENDENT, /**< Independent half-bridge command active. */
    DRV8874_STATE_FAULT, /**< Fault-safe state with historical latch retained. */
    DRV8874_STATE_RECOVERING, /**< Explicit manual recovery deadline is active. */
    DRV8874_STATE_COUNT /**< Number of states; not a runtime state. */
} drv8874_state_t;

/** @brief Electrical directional command. */
typedef enum {
    DRV8874_DIRECTION_FORWARD = 0, /**< Forward electrical direction. */
    DRV8874_DIRECTION_REVERSE, /**< Reverse electrical direction. */
    DRV8874_DIRECTION_COUNT /**< Number of directions; not a command. */
} drv8874_direction_t;

/** @brief Logical DRV8874 input index. */
typedef enum {
    DRV8874_INPUT_1 = 0, /**< IN1 input. */
    DRV8874_INPUT_2, /**< IN2 input. */
    DRV8874_INPUT_COUNT /**< Number of logical inputs. */
} drv8874_input_t;

/** @brief Low-level command kind assigned to one logical driver input. */
typedef enum {
    DRV8874_INPUT_LOW = 0, /**< Force static logic low. */
    DRV8874_INPUT_HIGH, /**< Force static logic high. */
    DRV8874_INPUT_PWM, /**< Apply normalized PWM duty. */
    DRV8874_INPUT_KIND_COUNT /**< Sentinel; not an input command. */
} drv8874_input_kind_t;

/** @brief Portable command for a single DRV8874 input. */
typedef struct {
    drv8874_input_kind_t kind; /**< Static-low, static-high, or PWM command kind. */
    drv8874_duty_t duty; /**< PWM duty when kind is DRV8874_INPUT_PWM; otherwise zero. */
} drv8874_input_command_t;

/** @brief Driver-side action used at initialization and on observed fault. */
typedef enum {
    DRV8874_SAFE_SLEEP = 0, /**< Assert nSLEEP and remove drive. */
    DRV8874_SAFE_BRAKE, /**< Request brake truth-table state. */
    DRV8874_SAFE_COAST, /**< Request coast truth-table state. */
    DRV8874_SAFE_INPUTS_LOW, /**< Force both logical inputs low. */
    DRV8874_SAFE_ACTION_COUNT /**< Sentinel; not a safe action. */
} drv8874_safe_action_t;

/**
 * @brief Fault-monitor policy supported by the project-specific internal copy.
 *
 * @details Automatic retry is intentionally absent. Version 0 uses explicit
 * manual recovery so a physical nFAULT clear cannot restart motion by itself.
 */
typedef enum {
    DRV8874_FAULT_MONITOR_DISABLED = 0, /**< Portable core does not use nFAULT monitoring. */
    DRV8874_FAULT_LATCH_MANUAL, /**< Faults latch and require explicit recovery/clear. */
    DRV8874_FAULT_POLICY_COUNT /**< Sentinel; not a fault policy. */
} drv8874_fault_policy_t;

/** @brief Half-bridge selector used in independent-control mode. */
typedef enum {
    DRV8874_HALF_BRIDGE_1 = 0, /**< Select half bridge 1 (IN1). */
    DRV8874_HALF_BRIDGE_2, /**< Select half bridge 2 (IN2). */
    DRV8874_HALF_BRIDGE_COUNT /**< Sentinel; not a half-bridge selector. */
} drv8874_half_bridge_t;

/** @brief Independent half-bridge command kind. */
typedef enum {
    DRV8874_HALF_BRIDGE_LOW_SIDE_ON = 0, /**< Hold selected half bridge low-side on. */
    DRV8874_HALF_BRIDGE_HIGH_SIDE_ON, /**< Hold selected half bridge high-side on. */
    DRV8874_HALF_BRIDGE_PWM, /**< Apply PWM command to selected half bridge. */
    DRV8874_HALF_BRIDGE_COMMAND_KIND_COUNT /**< Sentinel; not a command. */
} drv8874_half_bridge_command_kind_t;

/** @brief Independent-control command for one half bridge. */
typedef struct {
    drv8874_half_bridge_command_kind_t kind; /**< Requested half-bridge behavior. */
    drv8874_duty_t duty; /**< PWM duty when kind is DRV8874_HALF_BRIDGE_PWM. */
} drv8874_half_bridge_command_t;

/**
 * @brief Apply both logical input commands in a hardware-safe order.
 * @note One callback is not a guarantee of simultaneous hardware writes.
 * @param[in,out] context Opaque port context; may reference mutable hardware state.
 * @param[in] input1 Command for IN1.
 * @param[in] input2 Command for IN2.
 * @return Platform result.
 */
typedef drv8874_port_result_t (*drv8874_apply_inputs_fn)(
    void *context,
    const drv8874_input_command_t *input1,
    const drv8874_input_command_t *input2
);

/**
 * @brief Platform callback controlling nSLEEP.
 * @param[in,out] context Opaque port context.
 * @param[in] sleep_requested true to assert sleep, false to release sleep.
 * @return Platform result.
 */
typedef drv8874_port_result_t (*drv8874_set_sleep_fn)(void *context, bool sleep_requested);

/**
 * @brief Platform callback sampling physical driver fault state.
 * @param[in,out] context Opaque port context.
 * @param[out] fault_active On success, true if the active-low nFAULT is asserted.
 * @return Platform result.
 */
typedef drv8874_port_result_t (*drv8874_read_fault_fn)(void *context, bool *fault_active);

/**
 * @brief Optional platform callback supplying calibrated motor current.
 * @param[in,out] context Opaque port context.
 * @param[out] current_ma Current in milliamps on success.
 * @return Platform result.
 */
typedef drv8874_port_result_t (*drv8874_read_current_ma_fn)(void *context, uint32_t *current_ma);

/**
 * @brief Hardware abstraction supplied to the portable driver core.
 * @note The borrowed context must remain valid for the instance lifetime.
 * Optional callback presence must match its capability bit.
 */
typedef struct {
    void *context; /**< Opaque context forwarded to all callbacks. */
    drv8874_capabilities_t capabilities; /**< Bitmask of supported hardware operations. */
    drv8874_apply_inputs_fn apply_inputs; /**< Required input-application callback. */
    drv8874_set_sleep_fn set_sleep; /**< Optional nSLEEP callback when capability is present. */
    /** @brief Optional nFAULT read callback when capability is present. */
    drv8874_read_fault_fn read_fault;
    drv8874_read_current_ma_fn read_current_ma; /**< Optional calibrated-current callback. */
} drv8874_port_t;

/**
 * @brief Configuration copied into a driver instance at initialization.
 * @note Both delays must be less than 2^31 microseconds for wrap-safe comparisons.
 * With sleep-control capability, both safe actions must be DRV8874_SAFE_SLEEP.
 */
typedef struct {
    drv8874_port_t port; /**< Platform hardware abstraction. */
    drv8874_control_mode_t control_mode; /**< Selected DRV8874 control mode. */
    drv8874_safe_action_t initial_action; /**< Action executed during initialization. */
    drv8874_safe_action_t fault_action; /**< Action executed when fault becomes active. */
    drv8874_fault_policy_t fault_policy; /**< Disabled or manual-latched fault monitoring. */
    uint32_t wake_delay_us; /**< Wake delay after releasing nSLEEP, in microseconds. */
    uint32_t recovery_delay_us; /**< Explicit recovery delay, in microseconds. */
} drv8874_config_t;

/** @brief Accumulated diagnostics; counters saturate at UINT32_MAX. */
typedef struct {
    drv8874_result_t last_error; /**< Most recently recorded driver error/result of interest. */
    uint32_t init_failure_count; /**< Number of failed initialization attempts. */
    uint32_t io_error_count; /**< Number of lower-level port I/O failures. */
    uint32_t fault_assertion_count; /**< Number of observed physical fault assertions. */
    uint32_t recovery_attempt_count; /**< Number of explicit recovery attempts started. */
    uint32_t recovery_success_count; /**< Number of explicit recoveries completed successfully. */
    uint32_t last_fault_time_us; /**< Timestamp of latest observed fault assertion. */
    bool last_fault_time_valid; /**< true when last_fault_time_us contains valid data. */
} drv8874_diagnostics_t;

/** @brief Software snapshot of accepted commands and sampled fault state. */
typedef struct {
    drv8874_state_t state; /**< Current portable runtime state. */
    drv8874_direction_t direction; /**< Current/last electrical direction. */
    drv8874_duty_t commanded_duty; /**< Last accepted normalized directional duty. */
    bool fault_active; /**< Latest sampled physical fault is active. */
    bool fault_latched; /**< Historical fault still blocks motion/restart. */
} drv8874_snapshot_t;

/** @brief Next service deadline in the wrapping uint32_t microsecond timebase. */
typedef struct {
    bool deadline_valid; /**< true when next_deadline_us must be serviced. */
    uint32_t next_deadline_us; /**< Monotonic microsecond deadline for wake/recovery. */
} drv8874_schedule_t;

/**
 * @brief Complete portable driver runtime object.
 *
 * @details
 * Callers should treat fields as private implementation state and interact via
 * API functions. The structure is public only to allow deterministic static
 * allocation without malloc. Zero-initialize with DRV8874_INSTANCE_INITIALIZER
 * before first initialization. Do not modify fields directly after initialization.
 */
typedef struct {
    uint32_t signature; /**< Initialization signature guarding invalid instance use. */
    drv8874_config_t config; /**< Private copy of validated initialization configuration. */
    drv8874_state_t runtime_state; /**< Current internal state-machine state. */
    drv8874_direction_t direction; /**< Current/last electrical direction. */
    drv8874_duty_t commanded_duty; /**< Current normalized command. */
    /** @brief Last accepted logical input commands. */
    drv8874_input_command_t input_commands[DRV8874_INPUT_COUNT];
    bool fault_active; /**< Latest sampled physical fault condition. */
    bool fault_latched; /**< Historical latch blocking wake/drive until explicit clear. */
    drv8874_events_t pending_events; /**< Event bitmask waiting for caller consumption. */
    uint32_t next_deadline_us; /**< Wake/recovery deadline in common monotonic time domain. */
    bool deadline_valid; /**< true when next_deadline_us is active. */
    drv8874_diagnostics_t diagnostics; /**< Accumulated diagnostic counters/state. */
} drv8874_t;

/**
 * @brief Initialize an instance and apply its configured safe action.
 * @param[in,out] driver Caller-owned, zero-initialized driver object.
 * @param[in] config Configuration to validate and copy.
 * @return OK, FAULT_ACTIVE, or an argument, capability or port error.
 * @note FAULT_ACTIVE may indicate successful initialization with a latched fault.
 * @note The port context is borrowed, not deep-copied.
 */
drv8874_result_t drv8874_init(drv8874_t *driver, const drv8874_config_t *config);

/**
 * @brief Advance pending wake or recovery without waiting.
 * @param[in,out] driver Initialized driver instance.
 * @param[in] now_us Current monotonic microsecond tick, modulo 2^32.
 * @return OK, IN_PROGRESS, FAULT_ACTIVE, or a validation/port error.
 * @note This does not continuously sample nFAULT; recovery samples it at its deadline.
 * @note The caller must service deadlines within the wrap-safe half-range.
 */
drv8874_result_t drv8874_service(drv8874_t *driver, uint32_t now_us);

/**
 * @brief Start the non-blocking wake transition from SLEEPING.
 * @param[in,out] driver Initialized driver instance.
 * @param[in] now_us Current monotonic microsecond tick.
 * @return ACCEPTED when started, or a validation, state, fault or port error.
 * @pre Sleep control is available and neither fault flag is set.
 * @note Completion is reported by service; acceptance is not drive authorization.
 */
drv8874_result_t drv8874_wake(drv8874_t *driver, uint32_t now_us);

/**
 * @brief Apply sleep-safe action and cancel a pending deadline on success.
 * @param[in,out] driver Initialized driver instance.
 * @return OK if sleeping, or a validation, capability or port error.
 * @note Does not clear the historical fault latch.
 */
drv8874_result_t drv8874_sleep(drv8874_t *driver);

/**
 * @brief Apply a nonzero directional drive command in PH/EN or PWM mode.
 * @param[in,out] driver Initialized driver instance.
 * @param[in] direction Electrical direction, not a door OPEN/CLOSE designation.
 * @param[in] duty Normalized duty in 1..DRV8874_DUTY_MAX.
 * @return OK or a validation, state, fault, capability or port error.
 * @pre Awake in a directional idle or driving state, with no blocking fault.
 * @warning Reversal while driving with nonzero duty is rejected.
 */
drv8874_result_t drv8874_drive(
    drv8874_t *driver,
    drv8874_direction_t direction,
    drv8874_duty_t duty
);

/**
 * @brief Apply the mode-specific brake command and clear directional duty on success.
 * @param[in,out] driver Initialized driver instance.
 * @return OK or a validation, state, fault, capability or port error.
 * @pre Awake in a directional idle or driving state, with no blocking fault.
 * @warning Brake acceptance does not prove mechanical standstill.
 */
drv8874_result_t drv8874_brake(drv8874_t *driver);
/**
 * @brief Apply the PWM-mode coast command and clear directional duty on success.
 * @param[in,out] driver Initialized driver instance.
 * @return OK or a validation, state, fault, capability or port error.
 * @pre PWM mode, awake in a directional idle or driving state, with no blocking fault.
 * @warning Coast is not an active brake or proof of standstill.
 */
drv8874_result_t drv8874_coast(drv8874_t *driver);

/**
 * @brief Apply one independent half-bridge command, retaining the other input.
 * @param[in,out] driver Initialized driver instance.
 * @param[in] half_bridge Target half bridge.
 * @param[in] command Requested command; PWM duty is 0..DRV8874_DUTY_MAX.
 * @return OK or a validation, state, fault, capability or port error.
 * @pre Independent mode and INDEPENDENT state, with no blocking fault.
 */
drv8874_result_t drv8874_set_half_bridge(
    drv8874_t *driver,
    drv8874_half_bridge_t half_bridge,
    const drv8874_half_bridge_command_t *command
);

/**
 * @brief Sample nFAULT and update device-level active/latch state.
 * @param[in,out] driver Initialized driver instance.
 * @param[in] now_us Current monotonic microsecond tick for fault diagnostics.
 * @return FAULT_ACTIVE when asserted, OK when inactive, or a validation/port error.
 * @note A new fault can apply the configured fault action and cancel deadlines.
 * @warning An inactive sample does not clear the historical latch.
 */
drv8874_result_t drv8874_poll_fault(drv8874_t *driver, uint32_t now_us);

/**
 * @brief Begin explicit non-blocking fault recovery.
 * @param[in,out] driver Initialized instance in FAULT state.
 * @param[in] now_us Current monotonic microsecond tick.
 * @return ACCEPTED when started, or a validation, state, fault or port error.
 * @note A fresh inactive nFAULT sample is required; service completes recovery.
 * @warning Recovery does not clear the historical latch or authorize motion.
 */
drv8874_result_t drv8874_request_recovery(drv8874_t *driver, uint32_t now_us);

/**
 * @brief Read current through the optional calibrated-current port callback.
 * @param[in,out] driver Initialized driver instance.
 * @param[out] current_ma Current in milliamps on success.
 * @return OK, UNSUPPORTED when absent, or a validation/port error.
 * @note Sampling validity and freshness depend on the current provider.
 */
drv8874_result_t drv8874_read_current_ma(drv8874_t *driver, uint32_t *current_ma);

/**
 * @brief Copy the current software state and fault flags.
 * @param[in] driver Initialized driver instance.
 * @param[out] snapshot Caller-owned destination, written on success.
 * @return OK or a validation error.
 */
drv8874_result_t drv8874_get_snapshot(const drv8874_t *driver, drv8874_snapshot_t *snapshot);
/**
 * @brief Read pending event bits without consuming them.
 * @param[in] driver Initialized driver instance.
 * @param[out] events Caller-owned destination, written on success.
 * @return OK or a validation error.
 * @note Repeated occurrences of a bit are coalesced.
 */
drv8874_result_t drv8874_peek_events(const drv8874_t *driver, drv8874_events_t *events);
/**
 * @brief Copy and clear all pending event bits on success.
 * @param[in,out] driver Initialized driver instance.
 * @param[out] events Caller-owned destination, written on success.
 * @return OK or a validation error.
 * @note Serialized access is required; events are coalesced, not queued.
 */
drv8874_result_t drv8874_take_events(drv8874_t *driver, drv8874_events_t *events);
/**
 * @brief Copy the next wake/recovery service deadline and validity flag.
 * @param[in] driver Initialized driver instance.
 * @param[out] schedule Caller-owned destination, written on success.
 * @return OK or a validation error.
 * @note Ignore next_deadline_us when deadline_valid is false.
 */
drv8874_result_t drv8874_get_schedule(const drv8874_t *driver, drv8874_schedule_t *schedule);
/**
 * @brief Copy accumulated diagnostics without clearing them.
 * @param[in] driver Zero-signature or initialized driver object.
 * @param[out] diagnostics Caller-owned destination, written on success.
 * @return OK, NULL_ARGUMENT or INVALID_ARGUMENT.
 * @note May be called after a failed initialization to inspect its diagnostics.
 */
drv8874_result_t drv8874_get_diagnostics(
    const drv8874_t *driver,
    drv8874_diagnostics_t *diagnostics
);

/**
 * @brief Clear the historical latch only in SLEEPING with fault inactive.
 * @param[in,out] driver Initialized driver instance.
 * @return OK or a validation, state or fault error.
 * @warning Uses the cached fault sample; does not resample nFAULT or authorize motion.
 */
drv8874_result_t drv8874_clear_fault_latch(drv8874_t *driver);

/**
 * @brief Clear accumulated diagnostics without altering runtime state or events.
 * @param[in,out] driver Initialized driver instance.
 * @return OK or a validation error.
 */
drv8874_result_t drv8874_reset_diagnostics(drv8874_t *driver);

/**
 * @brief Copy the validated port capability bitmask.
 * @param[in] driver Initialized driver instance.
 * @param[out] capabilities Caller-owned destination, written on success.
 * @return OK or a validation error.
 */
drv8874_result_t drv8874_get_capabilities(
    const drv8874_t *driver,
    drv8874_capabilities_t *capabilities
);

#ifdef __cplusplus
}
#endif

#endif /* DRV8874_H_ */
