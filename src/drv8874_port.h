/**
 * @file drv8874_port.h
 * @brief MCU-independent hardware abstraction for the DRV8874 core.
 * @note All callbacks execute in serialized application context and must be bounded and non-reentrant.
 * @see drv8874.h, drv8874_config.h
 */
#ifndef DRV8874_PORT_H
#define DRV8874_PORT_H

#include <stdbool.h>
#include <stdint.h>
#include "drv8874_config.h"
#include "drv8874_ipropi.h"

/** @brief Normalized PWM duty type in the range 0..DRV8874_DUTY_MAX. */
typedef uint16_t drv8874_duty_t;
/** @brief Bitmask type describing hardware-port capabilities. */
typedef uint32_t drv8874_capabilities_t;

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
/** @brief Port owns a sticky edge mailbox and a dominant, race-safe output inhibit. */
#define DRV8874_CAP_FAULT_GUARD   (1UL << 5)
/** @brief Both PWM inputs can be updated coherently for drive/brake transitions. */
#define DRV8874_CAP_PWM_PAIR      (1UL << 6)
/** @brief Port can publish a coherent, path-qualified raw IPROPI ADC sample. */
#define DRV8874_CAP_IPROPI_RAW    (1UL << 7)
/** @brief Explicit opt-in startup observation; guard captures while inputs stay low. */
#define DRV8874_CAP_WAKE_OBSERVATION (1UL << 8)

/** @brief Result contract implemented by platform-port callbacks. */
typedef enum {
    DRV8874_PORT_OK = 0, /**< Port operation completed successfully. */
    DRV8874_PORT_UNSUPPORTED, /**< Requested hardware operation is unavailable. */
    DRV8874_PORT_ERROR, /**< Platform hardware/I/O operation failed. */
    DRV8874_PORT_INHIBITED, /**< Guard refused an operation; no authorization was granted. */
    DRV8874_PORT_REJECTED, /**< Rejected before writes; previous output remains unchanged. */
    DRV8874_PORT_NO_SAMPLE /**< No coherent current acquisition is available. */
} drv8874_port_result_t;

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

/**
 * @brief Apply both logical input commands in a hardware-safe order.
 * @note One callback is not a guarantee of simultaneous hardware writes.
 * PWM_PAIR requires coherent activation of both inputs at a common update boundary,
 * without an unintended opposite-direction intermediate state. Static brake/coast
 * must be committed before reporting success. PWM 0/MAX denote constant levels;
 * intermediate duty must preserve both levels or return REJECTED before any write.
 * REJECTED must not conceal I/O failures or guard assertions; previous output may drive.
 * The port must validate actual clock, frequency and minimum usable pulse widths.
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
 * @brief Copy the latest coherent IPROPI ADC record without waiting for conversion.
 * @param[in,out] context Opaque provider context.
 * @param[out] raw Complete raw sample on success only.
 * @return OK, NO_SAMPLE, UNSUPPORTED or ERROR.
 * @note Provider owns ADC triggering, actual conduction/path and settling qualification,
 * cache invalidation after output/sleep/fault changes, and ISR/DMA publication synchronization.
 * Use the same monotonic timebase as the caller; never manufacture a timestamp on read.
 * Return NO_SAMPLE if qualification is not possible. Do not start a new PWM pulse to sample.
 */
typedef drv8874_port_result_t (*drv8874_read_ipropi_raw_fn)(
    void *context,
    drv8874_ipropi_raw_t *raw
);

/**
 * @brief Assert the port-owned dominant inhibit without clearing pending edges.
 * @param[in,out] context Opaque port context.
 * @return OK only when the port's inhibit action succeeds.
 * @note Does not itself create an nFAULT edge. Must be idempotent.
 */
typedef drv8874_port_result_t (*drv8874_force_inhibit_fn)(void *context);

/**
 * @brief Atomically consume a coalesced captured nFAULT assertion.
 * @param[in,out] context Opaque port context.
 * @param[out] pending True if one or more assertions were captured.
 * @return Platform result; failure must not discard an edge.
 * @note This operation must never release the dominant inhibit.
 */
typedef drv8874_port_result_t (*drv8874_take_fault_fn)(void *context, bool *pending);

/**
 * @brief Explicitly rearm the port while nSLEEP is held low.
 * @param[in,out] context Opaque port context.
 * @return OK on success; INHIBITED if an unconsumed edge or active nFAULT exists.
 * @warning Atomically check pending edge and live fault; leave nSLEEP low.
 * A concurrent/new assertion must win over rearm and inhibit subsequent output writes.
 */
typedef drv8874_port_result_t (*drv8874_rearm_fn)(void *context);

/**
 * @brief Close the optional startup observation interval and arm normal fault capture.
 * @param[in,out] context Opaque port context.
 * @param[out] observed True on success if nFAULT asserted during startup observation.
 * @return OK only after fresh healthy nFAULT, no operational pending fault, and normal guard armed.
 * @warning Only for full-bridge boards that explicitly accept ambiguous startup indications
 * while both inputs remain low and independently prevent unsafe motion. A recovered fault
 * cannot be distinguished from an expected startup pulse by nFAULT alone.
 * The port opens observation at sleep release, preserves all observed evidence, blocks
 * non-low input writes until closure, and converts evidence to pending fault on cancellation.
 * An edge after closure must be handled by the normal guard.
 */
typedef drv8874_port_result_t (*drv8874_finish_wake_fn)(void *context, bool *observed);

/**
 * @brief Hardware abstraction supplied to the portable driver core.
 * @note The borrowed context must remain valid for the instance lifetime.
 * Optional callback presence must match its capability bit.
 * FAULT_GUARD requires all three guard callbacks, sleep control and fault read.
 * Port ISR/hardware must independently capture edges and inhibit; all output writes and
 * sleep release must be serialized against that inhibit. Safe low writes and sleep assertion
 * remain legal while inhibited. The core is not called from ISR.
 */
typedef struct {
    void *context; /**< Opaque context forwarded to all callbacks. */
    drv8874_capabilities_t capabilities; /**< Bitmask of supported hardware operations. */
    drv8874_apply_inputs_fn apply_inputs; /**< Required input-application callback. */
    drv8874_set_sleep_fn set_sleep; /**< Optional nSLEEP callback when capability is present. */
    /** @brief Optional nFAULT read callback when capability is present. */
    drv8874_read_fault_fn read_fault;
    drv8874_read_current_ma_fn read_current_ma; /**< Optional calibrated-current callback. */
    drv8874_force_inhibit_fn force_inhibit; /**< Optional dominant disable operation. */
    drv8874_take_fault_fn take_fault; /**< Optional sticky assertion mailbox. */
    drv8874_rearm_fn rearm; /**< Optional atomic guard acknowledgement. */
    drv8874_read_ipropi_raw_fn read_ipropi_raw; /**< Optional qualified ADC record provider. */
    drv8874_finish_wake_fn finish_wake; /**< Optional startup observation closure. */
} drv8874_port_t;

#endif /* DRV8874_PORT_H */
