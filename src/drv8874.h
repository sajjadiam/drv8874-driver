/**
 * @file drv8874.h
 * @brief Portable, non-blocking DRV8874 motor-driver core interface.
 *
 * @details
 * Owns device-level state, command validation, fault latching, deadlines and
 * diagnostics. Hardware access is delegated to port callbacks; system motion
 * authority remains with the application.
 *
 * Instances and port contexts are caller-owned. All API calls and callbacks
 * run in serialized application context; no internal ISR synchronization is
 * provided. Callbacks must be bounded and must not re-enter the core. A guarded port
 * may independently capture nFAULT and inhibit its own hardware from ISR; it must
 * synchronize its own shared state and output transactions.
 *
 * The baseline intentionally excludes automatic fault recovery. A cleared
 * nFAULT level does not authorize motion until explicit system recovery and
 * latch-clear policy has completed. Software state and accepted commands do
 * not establish mechanical standstill or independently verify motor outputs.
 */
#ifndef DRV8874_H
#define DRV8874_H

#include <stdbool.h>
#include <stdint.h>
#include "drv8874_config.h"
#include "drv8874_port.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Bitmask type for driver-generated pending events. */
typedef uint32_t drv8874_events_t;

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
/** @brief An attempted fail-closed output action also failed; physical state uncertain. */
#define DRV8874_EVENT_INHIBIT_ERROR      (1UL << 7)
/** @brief Ambiguous nFAULT assertion observed during an explicitly enabled wake window. */
#define DRV8874_EVENT_WAKE_INDICATION   (1UL << 8)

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
    DRV8874_RESULT_FAULT_ACTIVE, /**< Driver fault is active or blocks requested action. */
    DRV8874_RESULT_SAMPLE_INVALID, /**< No qualified current sample or incompatible sensing path. */
    DRV8874_RESULT_SAMPLE_STALE, /**< Acquisition age exceeds configured limit. */
    DRV8874_RESULT_SAMPLE_SATURATED, /**< ADC/front-end clipping or outside linear voltage range. */
    DRV8874_RESULT_SAMPLE_RANGE /**< Converted estimate exceeds representable range. */
} drv8874_result_t;

/** @brief DRV8874 input-control mode selected for portable command mapping. */
typedef enum {
    DRV8874_CONTROL_PH_EN = 0, /**< PH/EN mode: one direction GPIO plus one enable/PWM input. */
    DRV8874_CONTROL_PWM, /**< PWM mode using driver input truth-table semantics. */
    DRV8874_CONTROL_INDEPENDENT, /**< Independent half-bridge control mode. */
    DRV8874_CONTROL_MODE_COUNT /**< Number of control modes; not a runtime mode. */
} drv8874_control_mode_t;

/** @brief Inactive interval of directional PWM when PMODE is high. */
typedef enum {
    DRV8874_PWM_DRIVE_COAST = 0, /**< IN1/IN2 inactive interval is 00 (default). */
    DRV8874_PWM_DRIVE_BRAKE, /**< IN1/IN2 inactive interval is 11; requires coherent pair port. */
    DRV8874_PWM_MODE_COUNT /**< Sentinel. */
} drv8874_pwm_mode_t;

/** @brief Physical IMODE strap, fixed by the board (TI SLVSF66A Table 6). */
typedef enum {
    DRV8874_IMODE_UNSPECIFIED = 0, /**< Invalid configuration; strap must be declared. */
    DRV8874_IMODE_GND, /**< Fixed off-time chopping; OCP auto-retry. */
    DRV8874_IMODE_20K, /**< Cycle-by-cycle chopping; OCP auto-retry. */
    DRV8874_IMODE_62K, /**< Cycle-by-cycle chopping; OCP latched-off. */
    DRV8874_IMODE_HIZ, /**< Fixed off-time chopping; OCP latched-off. */
    DRV8874_IMODE_COUNT /**< Sentinel. */
} drv8874_imode_t;

/** @brief Effective internal current-regulation scheme. */
typedef enum {
    DRV8874_CHOPPING_DISABLED, /**< Independent half-bridge control. */
    DRV8874_CHOPPING_FIXED_OFF_TIME, /**< Fixed off-time scheme selected. */
    DRV8874_CHOPPING_CBC /**< Cycle-by-cycle scheme selected. */
} drv8874_chopping_t;

/** @brief Hardware overcurrent recovery selected by IMODE. */
typedef enum {
    DRV8874_OCP_AUTO_RETRY,
    DRV8874_OCP_LATCHED_OFF
} drv8874_ocp_response_t;

/** @brief Configured IC behavior, not a measurement of the actual straps or current. */
typedef struct {
    drv8874_imode_t imode; /**< Declared physical strap. */
    drv8874_chopping_t chopping; /**< Scheme implied by PMODE and IMODE. */
    drv8874_ocp_response_t ocp_response; /**< Hardware overcurrent recovery behavior. */
    bool nfault_reports_chopping; /**< nFAULT may also indicate ITRIP in CBC. */
} drv8874_imode_info_t;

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
    DRV8874_STATE_WAKE_GUARD, /**< nSLEEP held low until the sleep-entry guard expires. */
    DRV8874_STATE_WAKE_ANCHOR, /**< nSLEEP released; next service anchors the wake guard. */
    DRV8874_STATE_RESET_ANCHOR, /**< Sleep reset commanded; next service anchors low guard. */
    DRV8874_STATE_COUNT /**< Number of states; not a runtime state. */
} drv8874_state_t;

/** @brief Electrical directional command. */
typedef enum {
    DRV8874_DIRECTION_FORWARD = 0, /**< Forward electrical direction. */
    DRV8874_DIRECTION_REVERSE, /**< Reverse electrical direction. */
    DRV8874_DIRECTION_COUNT /**< Number of directions; not a command. */
} drv8874_direction_t;

/** @brief Driver-side action used at initialization and on observed fault. */
typedef enum {
    DRV8874_SAFE_SLEEP = 0, /**< Assert nSLEEP and remove drive. */
    DRV8874_SAFE_BRAKE, /**< Request brake truth-table state. */
    DRV8874_SAFE_COAST, /**< Request coast truth-table state. */
    DRV8874_SAFE_INPUTS_LOW, /**< Force both logical inputs low. */
    DRV8874_SAFE_ACTION_COUNT /**< Sentinel; not a safe action. */
} drv8874_safe_action_t;

/**
 * @brief Fault-monitor policy supported by the portable driver.
 *
 * @details Automatic retry is intentionally absent. The baseline uses explicit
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
 * @brief Configuration copied into a driver instance at initialization.
 * @note Both delays must be less than 2^31 microseconds for wrap-safe comparisons.
 * If nSLEEP control is available, wake_delay_us must be at least DRV8874_WAKE_MIN_US.
 * With sleep-control capability, both safe actions must be DRV8874_SAFE_SLEEP.
 * pwm_mode defaults to drive/coast and is only selectable in PWM control mode.
 * Drive/brake requires DRV8874_CAP_PWM_PAIR. PH/EN always uses drive/brake.
 * WAKE_OBSERVATION is opt-in through the port and incompatible with independent mode.
 * It records ambiguous startup indications separately; it does not identify their cause.
 * IMODE must match the hardware strap. Manual monitoring treats CBC indications as
 * ambiguous and conservatively latches them; disabled monitoring needs external protection.
 */
typedef struct {
    drv8874_port_t port; /**< Platform hardware abstraction. */
    drv8874_control_mode_t control_mode; /**< Selected DRV8874 control mode. */
    drv8874_imode_t imode; /**< Required board IMODE strap; not a software register. */
    drv8874_pwm_mode_t pwm_mode; /**< PWM control mode only; PH/EN always uses brake decay. */
    drv8874_safe_action_t initial_action; /**< Action executed during initialization. */
    drv8874_safe_action_t fault_action; /**< Action executed when fault becomes active. */
    drv8874_fault_policy_t fault_policy; /**< Disabled or manual-latched fault monitoring. */
    uint32_t wake_delay_us; /**< Wake delay after releasing nSLEEP, in microseconds. */
    uint32_t recovery_delay_us; /**< Explicit recovery delay, in microseconds. */
} drv8874_config_t;

/** @brief Physical PMODE strap as declared by the board designer. */
typedef enum {
    DRV8874_PMODE_UNSPECIFIED = 0,
    DRV8874_PMODE_LOW,
    DRV8874_PMODE_HIGH,
    DRV8874_PMODE_HIZ,
    DRV8874_PMODE_COUNT
} drv8874_pmode_t;

/** @brief Intended current-sense circuit topology. */
typedef enum {
    DRV8874_CURRENT_UNSPECIFIED = 0,
    DRV8874_CURRENT_GROUNDED, /**< IPROPI tied to GND; no IPROPI feedback. */
    DRV8874_CURRENT_SENSE_ONLY, /**< Resistor with headroom below VREF over declared range. */
    DRV8874_CURRENT_REGULATE, /**< Resistor and VREF used for internal chopping. */
    DRV8874_CURRENT_TOPOLOGY_COUNT
} drv8874_current_topology_t;

/** @brief Declared board design envelope; values are not hardware readback. */
typedef struct {
    drv8874_pmode_t pmode; /**< Physical fixed strap. */
    drv8874_imode_t imode; /**< Physical fixed strap. */
    drv8874_current_topology_t current_topology; /**< Intended analog topology. */
    uint32_t vm_min_mv; /**< Minimum operating VM, including supply tolerance. */
    uint32_t vm_max_mv; /**< Maximum operating VM, including regenerative rise. */
    uint32_t pwm_hz[DRV8874_INPUT_COUNT]; /**< Actual frequency per PWM-capable input, else zero. */
    uint32_t peak_output_ma; /**< Declared maximum per-output peak, not continuous rating. */
    uint32_t vref_min_uv; /**< Minimum VREF including tolerance, strictly positive by policy. */
    uint32_t vref_max_uv; /**< Maximum VREF including tolerance. */
    uint32_t resistor_min_mohm; /**< Minimum effective RIPROPI; zero only if grounded. */
    uint32_t resistor_max_mohm; /**< Maximum effective RIPROPI; zero only if grounded. */
    uint32_t mirror_peak_ua; /**< Board-bounded maximum IPROPI current, including errors and sums. */
    uint32_t sense_margin_uv; /**< Additional headroom for sense-only, including transients/errors. */
} drv8874_board_t;

/** @brief Derived design checks; nominal-gain estimates, not guaranteed electrical limits. */
typedef struct {
    bool regulation_requested; /**< Internal chopping intended by topology. */
    uint32_t trip_low_ma; /**< Floor estimate at VREF min/R max with typical mirror gain. */
    uint32_t trip_high_ma; /**< Ceiling estimate at VREF max/R min with typical mirror gain. */
} drv8874_board_info_t;

/** @brief Accumulated diagnostics; counters saturate at UINT32_MAX. */
typedef struct {
    drv8874_result_t last_error; /**< Most recently recorded driver error/result of interest. */
    uint32_t init_failure_count; /**< Number of failed initialization attempts. */
    uint32_t io_error_count; /**< Number of lower-level port I/O failures. */
    uint32_t fault_assertion_count; /**< Polling edges; guarded mode counts at most one observed assertion per ACK epoch. */
    uint32_t recovery_attempt_count; /**< Number of explicit recovery attempts started. */
    uint32_t recovery_success_count; /**< Number of explicit recoveries completed successfully. */
    uint32_t last_fault_time_us; /**< Timestamp of latest observed fault assertion. */
    bool last_fault_time_valid; /**< true when last_fault_time_us contains valid data. */
    bool init_output_uncertain; /**< Failed init fallback/inhibit; cleared only by successful init. */
} drv8874_diagnostics_t;

/** @brief Software snapshot of accepted commands and sampled fault state. */
typedef struct {
    drv8874_state_t state; /**< Current portable runtime state. */
    drv8874_direction_t direction; /**< Current/last electrical direction. */
    drv8874_duty_t commanded_duty; /**< Last accepted normalized directional duty. */
    bool fault_active; /**< Latest sampled physical fault is active. */
    bool fault_latched; /**< Historical fault still blocks motion/restart. */
    bool output_uncertain; /**< A failed output/inhibit transaction has not been resolved. */
} drv8874_snapshot_t;

/** @brief Next service deadline in the wrapping uint32_t microsecond timebase. */
typedef struct {
    bool deadline_valid; /**< true when next_deadline_us must be serviced. */
    uint32_t next_deadline_us; /**< Monotonic microsecond deadline for sleep/wake/recovery. */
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
    bool output_uncertain; /**< Safe output transaction has not completed successfully. */
    bool guarded_assertion_reported; /**< Coalesces fault evidence until successful ACK. */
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
 * A guarded port starts inhibited and requires explicit clear_fault_latch before first wake,
 * even when initialization returns OK. This startup authorization is not a physical fault event.
 * @note The port context is borrowed, not deep-copied.
 */
drv8874_result_t drv8874_init(drv8874_t *driver, const drv8874_config_t *config);

/**
 * @brief Start the non-blocking wake transition from SLEEPING.
 * @param[in,out] driver Initialized driver instance.
 * @param[in] now_us Current monotonic microsecond tick.
 * @return ACCEPTED when started, or a validation, state, fault or port error.
 * @pre Sleep control is available and neither fault flag is set.
 * @note Acceptance starts the sleep-entry guard; nSLEEP remains low until service releases it.
 * Service then anchors the wake guard on a fresh timestamp after that release. Continue servicing
 * exposed deadlines until WAKE_COMPLETED. Acceptance is not drive authorization.
 */
drv8874_result_t drv8874_wake(drv8874_t *driver, uint32_t now_us);

/**
 * @brief Advance pending wake or recovery without waiting.
 * @param[in,out] driver Initialized driver instance.
 * @param[in] now_us Current monotonic microsecond tick, modulo 2^32.
 * @return OK, IN_PROGRESS, FAULT_ACTIVE, or a validation/port error.
 * @note Supply a fresh monotonic timestamp on every invocation, sampled after the previous
 * callback has returned. Use sufficient clock accuracy/resolution or board timing margin.
 * Guarded ports consume captured assertions in service before lifecycle work.
 * Manual fault monitoring samples nFAULT at wake completion and recovery; this is not continuous
 * monitoring. The caller must still deliver runtime fault samples.
 * @note The caller must service deadlines within the wrap-safe half-range.
 */
drv8874_result_t drv8874_service(drv8874_t *driver, uint32_t now_us);

/**
 * @brief Apply sleep-safe action and cancel a pending deadline on success.
 * @param[in,out] driver Initialized driver instance.
 * @return OK if sleep was commanded, or a validation, capability or port error.
 * @note OK is not proof of completed physical sleep; the next wake enforces the sleep guard.
 * @note Does not clear the historical fault latch.
 */
drv8874_result_t drv8874_sleep(drv8874_t *driver);

/**
 * @brief Apply a nonzero directional drive command in PH/EN or PWM mode.
 * @param[in,out] driver Initialized driver instance.
 * @param[in] direction Electrical direction, not a door OPEN/CLOSE designation.
 * @param[in] duty Logical drive fraction in 1..DRV8874_DUTY_MAX, not physical pin duty.
 * @note Zero is invalid; request explicit brake or coast instead. A clean port rejection
 * leaves the previously accepted output unchanged and returns UNSUPPORTED.
 * @return OK or a validation, state, fault, capability or port error.
 * @pre Awake in a directional idle or driving state, with no blocking fault.
 * @warning Reversal while driving with nonzero duty is rejected.
 * @note Full duty is unsupported for directional CBC modulation (a control edge is required).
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
 * @note Auto-retry requires a fresh inactive nFAULT sample before accepting recovery.
 * Latched-off IMODE instead commands sleep first and anchors a fresh low reset guard
 * on the next service call; nFAULT must be healthy at its end. Both require nSLEEP control.
 * Completion means safe sleep was accepted, not that powered-up fault health is proven.
 * @warning Recovery does not clear the historical latch or authorize motion.
 */
drv8874_result_t drv8874_request_recovery(drv8874_t *driver, uint32_t now_us);

/**
 * @brief Read current through the optional calibrated-current port callback.
 * @param[in,out] driver Initialized driver instance.
 * @param[out] current_ma Current in milliamps on success.
 * @return OK, UNSUPPORTED when absent, or a validation/port error.
 * @note Legacy provider-defined current; sampling validity and freshness depend on the provider.
 * Prefer drv8874_read_ipropi for explicit acquisition metadata and quality validation.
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
 * init_output_uncertain is sticky across failed retries; use independent board inhibit
 * if true. A successful init clears it, not evidence of physical shutdown.
 */
drv8874_result_t drv8874_get_diagnostics(
    const drv8874_t *driver,
    drv8874_diagnostics_t *diagnostics
);

/**
 * @brief Clear the historical latch only in SLEEPING with fault inactive.
 * @param[in,out] driver Initialized driver instance.
 * @return OK or a validation, state or fault error.
 * @note Guarded ports consume pending assertions and rearm atomically, leaving nSLEEP low.
 * Resamples nFAULT when a fault-read capability is available. A read failure preserves
 * inhibition. A fresh asserted sample without a supplied timestamp has no valid fault timestamp.
 * @warning A healthy sample during sleep does not establish health after wake or authorize motion.
 */
drv8874_result_t drv8874_clear_fault_latch(drv8874_t *driver);

/**
 * @brief Clear diagnostic counters without altering runtime state, events or initialization uncertainty.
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

/**
 * @brief Derive current-chopping and OCP behavior from configured hardware straps.
 * @param[in] driver Initialized driver instance.
 * @param[out] info Caller-owned destination, written only on success.
 * @return OK or a validation error.
 * @note Reports the selected scheme, not actual VREF/IPROPI threshold, current or pin state.
 */
drv8874_result_t drv8874_get_imode_info(const drv8874_t *driver, drv8874_imode_info_t *info);

/**
 * @brief Retrieve and convert a qualified, timestamped IPROPI sample.
 * @param[in,out] driver Initialized instance in a compatible awake state.
 * @param[in] cal Board calibration for the actual ADC acquisition chain.
 * @param[in] now_us Current owner timestamp, same clock as ADC acquisition.
 * @param[out] sample Written on success only.
 * @return OK, UNSUPPORTED, SAMPLE_* or validation/port/fault error.
 * @note This API neither requests motion nor alters PWM. A provider record newer than
 * now_us is rejected as stale; refresh the caller timestamp and retry. Provider must
 * invalidate old records on electrical changes, including internal protection/chopping
 * when path qualification becomes uncertain. Snapshot state alone cannot establish
 * physical conduction. No current sample constitutes a stop or safety proof.
 */
drv8874_result_t drv8874_read_ipropi(
    drv8874_t *driver,
    const drv8874_ipropi_calibration_t *cal,
    uint32_t now_us,
    drv8874_ipropi_sample_t *sample
);

/**
 * @brief Validate declared board envelope and portable configuration without hardware access.
 * @param[in] config Portable driver configuration.
 * @param[in] board Board design envelope matching schematic and measured clock.
 * @param[out] info Derived estimates, written only on success.
 * @return OK or validation/capability error.
 * @note Checks nominal design consistency only; not a substitute for electrical qualification.
 */
drv8874_result_t drv8874_validate_board(
    const drv8874_config_t *config,
    const drv8874_board_t *board,
    drv8874_board_info_t *info
);

/**
 * @brief Validate board design before invoking the existing initialization transaction.
 * @param[in,out] driver Caller-owned instance.
 * @param[in] config Portable configuration.
 * @param[in] board Board design envelope; not retained after validation.
 * @return Board validation error or drv8874_init result.
 * @note Preflight failures do not touch the instance or hardware. Legacy init remains available.
 */
drv8874_result_t drv8874_init_checked(
    drv8874_t *driver,
    const drv8874_config_t *config,
    const drv8874_board_t *board
);

#ifdef __cplusplus
}
#endif

#endif /* DRV8874_H */
