/**
 * @file drv8874_stm32g0.h
 * @brief STM32G0 hardware adapter for the portable DRV8874 core.
 *
 * @details
 * Translates portable input, sleep and fault operations into STM32G0 register
 * access. CubeMX owns initial peripheral configuration. For gated-exclusive
 * PWM, this adapter owns runtime counter/channel control, CCR and TIM1/TIM16/TIM17 MOE.
 *
 * Motor Control owns the adapter instance. Configuration is borrowed; callbacks
 * execute in serialized application context, not as independent ISR services.
 */
#ifndef DRV8874_STM32G0_H
#define DRV8874_STM32G0_H

#include "drv8874.h"
#include "stm32g030xx.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Zero initializer required before the first port initialization. */
#define DRV8874_STM32G0_ADAPTER_INITIALIZER {0}
/** @brief Maximum supported ARR+1 period in timer ticks (65535). */
#define DRV8874_STM32G0_PWM_PERIOD_MAX UINT16_MAX

/** @brief Hardware endpoint kind used to implement one DRV8874 logic input. */
typedef enum {
    DRV8874_STM32G0_ENDPOINT_GPIO = 0, /**< Static GPIO endpoint. */
    DRV8874_STM32G0_ENDPOINT_PWM, /**< Timer PWM endpoint. */
    DRV8874_STM32G0_ENDPOINT_KIND_COUNT /**< Sentinel; not an endpoint kind. */
} drv8874_stm32g0_endpoint_kind_t;

/** @brief Logical timer channel selector independent of HAL channel macros. */
typedef enum {
    DRV8874_STM32G0_TIM_CHANNEL_1 = 0, /**< Select CCR1 / channel 1. */
    DRV8874_STM32G0_TIM_CHANNEL_2, /**< Select CCR2 / channel 2. */
    DRV8874_STM32G0_TIM_CHANNEL_3, /**< Select CCR3 / channel 3. */
    DRV8874_STM32G0_TIM_CHANNEL_4, /**< Select CCR4 / channel 4. */
    DRV8874_STM32G0_TIM_CHANNEL_COUNT /**< Sentinel; not a channel. */
} drv8874_stm32g0_tim_channel_t;

/** @brief Runtime ownership policy for a PWM endpoint. */
typedef enum {
    /** Reserved legacy policy; rejected because forced UG requires exclusive timer ownership. */
    DRV8874_STM32G0_PWM_RUNTIME_EXTERNAL = 0,
    /** Adapter exclusively gates the selected motor PWM timer/channel at runtime. */
    DRV8874_STM32G0_PWM_RUNTIME_GATED_EXCLUSIVE,
    DRV8874_STM32G0_PWM_RUNTIME_POLICY_COUNT /**< Sentinel; not an ownership policy. */
} drv8874_stm32g0_pwm_runtime_policy_t;

/**
 * @brief Optional GPIO resource descriptor for sleep/fault signals.
 * @note A NULL port and zero mask denote an absent resource.
 */
typedef struct {
    GPIO_TypeDef *port; /**< STM32 GPIO peripheral instance. */
    uint32_t pin_mask; /**< One set bit in the GPIO pin range 0..15. */
} drv8874_stm32g0_gpio_t;

/** @brief GPIO resource descriptor used for a DRV8874 input endpoint. */
typedef struct {
    GPIO_TypeDef *port; /**< STM32 GPIO peripheral instance. */
    uint32_t pin_mask; /**< One set bit in the GPIO pin range 0..15. */
} drv8874_stm32g0_gpio_endpoint_t;

/**
 * @brief Timer resource descriptor for a PWM input endpoint.
 * @note Requires edge-aligned up-counting, active-high PWM mode 1 and preload.
 * The configured period must match ARR+1 at binding time.
 * Only GATED_EXCLUSIVE is supported: the entire timer, all channels and update
 * events must belong to this adapter. No IRQ, DMA, trigger or other consumers.
 */
typedef struct {
    TIM_TypeDef *timer; /**< STM32 timer peripheral instance. */
    drv8874_stm32g0_tim_channel_t channel; /**< Selected timer channel. */
    uint32_t period_ticks; /**< Expected ARR+1 in 1..DRV8874_STM32G0_PWM_PERIOD_MAX. */
    drv8874_stm32g0_pwm_runtime_policy_t runtime_policy; /**< Runtime ownership/gating policy. */
} drv8874_stm32g0_pwm_endpoint_t;

/** @brief Union descriptor selecting either GPIO or PWM implementation. */
typedef struct {
    drv8874_stm32g0_endpoint_kind_t kind; /**< Active member of resource union. */
    /** @brief Mutually exclusive endpoint resources selected by kind. */
    union {
        drv8874_stm32g0_gpio_endpoint_t gpio; /**< Valid when kind is GPIO. */
        drv8874_stm32g0_pwm_endpoint_t pwm;   /**< Valid when kind is PWM. */
    } resource;
} drv8874_stm32g0_input_endpoint_t;

/**
 * @brief Optional project callback for supplying calibrated motor current.
 *
 * @param[in,out] context Borrowed source context; may be NULL if supported.
 * @param[out] current_ma Current in milliamps on success.
 * @return Portable port result: OK, UNSUPPORTED or ERROR.
 * @note Called in application context; the provider must be bounded.
 * Sampling freshness and validity are the responsibility of the provider.
 */
typedef drv8874_port_result_t (*drv8874_stm32g0_read_current_fn)(
    void *context,
    uint32_t *current_ma
);

/** @brief Optional calibrated-current source descriptor. */
typedef struct {
    void *context; /**< Borrowed context passed to read_current_ma. */
    /** @brief Optional legacy callback; context must be NULL if both providers are absent. */
    drv8874_stm32g0_read_current_fn read_current_ma;
    drv8874_read_ipropi_raw_fn read_ipropi_raw; /**< Optional coherent ADC record callback. */
} drv8874_stm32g0_current_source_t;

/**
 * @brief Immutable hardware binding configuration borrowed by the adapter.
 *
 * @details
 * The adapter stores a pointer to this object instead of copying it. Therefore
 * the configuration must remain alive at a stable address for the complete
 * adapter lifetime. Project usage should prefer static const storage so the
 * descriptors can reside in read-only Flash rather than runtime RAM.
 * GPIO and timer resources must remain valid and under their declared owners.
 */
typedef struct {
    /** @brief Logical IN1/IN2 hardware mappings. */
    drv8874_stm32g0_input_endpoint_t inputs[DRV8874_INPUT_COUNT];
    drv8874_stm32g0_gpio_t sleep; /**< Optional active-low nSLEEP output. */
    drv8874_stm32g0_gpio_t fault; /**< Optional active-low nFAULT input. */
    drv8874_stm32g0_current_source_t current; /**< Optional calibrated-current provider. */
    bool coherent_pwm_pair; /**< Opt in to common-timer paired updates. */
    bool exti_fault_guard; /**< Opt in to bounded-latency EXTI software inhibition. */
    bool observe_wake_indications; /**< Explicit board-qualified full-bridge startup policy; default strict. */
} drv8874_stm32g0_config_t;

/**
 * @brief Minimal runtime adapter: signature and borrowed configuration pointer.
 * @note Caller owns storage; keep its address stable for the bound port lifetime.
 * Treat fields as private after initialization.
 */
typedef struct {
    uint32_t signature; /**< Initialization signature used to reject invalid use. */
    const drv8874_stm32g0_config_t *config; /**< Borrowed stable configuration pointer. */
    volatile bool guard_inhibited; /**< Protected by PRIMASK on the single core. */
    volatile bool fault_pending; /**< Coalesced EXTI assertion mailbox. */
    volatile bool wake_observing; /**< Startup interval with non-low writes blocked. */
    volatile bool wake_indication; /**< Sticky ambiguous startup assertion. */
} drv8874_stm32g0_adapter_t;

/**
 * @brief Validate STM32G0 resources and build a portable DRV8874 port binding.
 *
 * @param[in,out] adapter Caller-owned, zero-initialized adapter object.
 * @param[in] config Borrowed immutable configuration with stable lifetime.
 * @param[out] port Portable binding written on success; context points to adapter.
 * @retval DRV8874_RESULT_OK Resources validated and binding constructed.
 * @retval DRV8874_RESULT_NULL_ARGUMENT A required pointer is NULL.
 * @retval DRV8874_RESULT_ALREADY_INITIALIZED Adapter is already initialized.
 * @retval DRV8874_RESULT_INVALID_ARGUMENT Invalid signature or resource configuration.
 * @pre CubeMX peripheral setup is complete; call in application context.
 * @note For gated-exclusive PWM, CEN and selected CCxE must be clear and CCR zero;
 * MOE must also be clear on TIM1/16/17. Only G030 timer/channel mappings are supported.
 * @note Coherent pair requires two PWM channels on one gated-exclusive timer, nSLEEP,
 * no update IRQ/DMA/trigger consumers or other writers, and UDIS clear. Each pair commit
 * generates UG (resets timer phase); do not use with shared timebases.
 * @note EXTI guard requires dedicated fault line, falling trigger, rising disabled,
 * matching GPIO mux, IMR1 unmasked, sleep output latch low, and board IRQ routing.
 * Start inhibited; explicit core latch clear/ACK is required before first wake.
 * observe_wake_indications requires EXTI, full-bridge PMODE and board qualification.
 * The low input pair must be appropriate for the actual load. Independent motion
 * protection is required; startup indication cause is not identifiable from nFAULT.
 * @warning Binding validates and reads registers only; it does not start PWM,
 * release nSLEEP, verify physical output safety, or grant motion permission.
 */
drv8874_result_t drv8874_stm32g0_port_init(
    drv8874_stm32g0_adapter_t *adapter,
    const drv8874_stm32g0_config_t *config,
    drv8874_port_t *port
);

/**
 * @brief Dispatch the board-owned falling-edge EXTI IRQ for this adapter.
 * @param[in,out] adapter Bound guarded instance.
 * @return true if this instance's falling flag was captured and acknowledged.
 * @note Call before any generic HAL clearing of the fault line. Other shared IRQ
 * sources remain board-owned. No core calls or timer RMW occur in this handler.
 * @warning Bounded software response only; not an asynchronous hardware shutdown.
 */
bool drv8874_stm32g0_fault_irq(drv8874_stm32g0_adapter_t *adapter);

#ifdef __cplusplus
}
#endif

#endif /* DRV8874_STM32G0_H */
