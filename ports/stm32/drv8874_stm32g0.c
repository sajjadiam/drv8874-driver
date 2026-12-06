/**
 * @file drv8874_stm32g0.c
 * @brief STM32G0 register-level adapter for the portable DRV8874 core.
 *
 * @details
 * CubeMX owns initial peripheral configuration. This adapter owns runtime
 * register access for its bound inputs and exclusively managed PWM timers.
 * Motor Control serializes calls in application context. Binding validates
 * resources without enabling the motor; callbacks preserve the configured
 * sleep/wake and low-before-high output ordering.
 */
#include "drv8874_stm32g0.h"
#include "drv8874_stm32g0_pwm.h"

#include <stddef.h>

/* Signature distinguishes a bound adapter from zero-initialized storage. */
#define DRV8874_STM32G0_SIGNATURE UINT32_C(0x53383834)
/* GPIO BSRR/IDR pin positions occupy the lower 16 bits. */
#define DRV8874_STM32G0_GPIO_MASK UINT32_C(0x0000FFFF)

/* Temporary effects are prepared for both inputs before any register write. */
typedef struct {
    bool electrical_low; /**< Prepared effect commands a low input level. */
    bool gpio_high; /**< GPIO output level when the endpoint is GPIO. */
    uint32_t compare; /**< PWM compare in timer ticks when the endpoint is PWM. */
} drv8874_stm32g0_input_effect_t;

/* Accept exactly one GPIO pin in the 16-bit STM32 port mask. */
static bool drv8874_stm32g0_pin_mask_valid(uint32_t pin_mask)
{
    return (pin_mask != 0U) &&
           ((pin_mask & (pin_mask - 1U)) == 0U) &&
           ((pin_mask & ~DRV8874_STM32G0_GPIO_MASK) == 0U);
}

/* Recognize the explicit absent-resource descriptor. */
static bool drv8874_stm32g0_gpio_absent(const drv8874_stm32g0_gpio_t *gpio)
{
    return (gpio->port == NULL) && (gpio->pin_mask == 0U);
}

/* Accept an absent resource or a valid single-pin GPIO binding. */
static bool drv8874_stm32g0_optional_gpio_valid(const drv8874_stm32g0_gpio_t *gpio)
{
    if (drv8874_stm32g0_gpio_absent(gpio)) {
        return true;
    }
    return (gpio->port != NULL) && drv8874_stm32g0_pin_mask_valid(gpio->pin_mask);
}

/* Detect two descriptors that refer to the same physical GPIO pin. */
static bool drv8874_stm32g0_same_gpio(
    const GPIO_TypeDef *first_port,
    uint32_t first_mask,
    const GPIO_TypeDef *second_port,
    uint32_t second_mask
)
{
    return (first_port == second_port) && (first_mask == second_mask);
}

/* Map a logical channel to its CMSIS CCxE bit. */
static uint32_t drv8874_stm32g0_channel_enable_mask(drv8874_stm32g0_tim_channel_t channel)
{
    switch (channel) {
        case DRV8874_STM32G0_TIM_CHANNEL_1:
            return TIM_CCER_CC1E;
        case DRV8874_STM32G0_TIM_CHANNEL_2:
            return TIM_CCER_CC2E;
        case DRV8874_STM32G0_TIM_CHANNEL_3:
            return TIM_CCER_CC3E;
        case DRV8874_STM32G0_TIM_CHANNEL_4:
            return TIM_CCER_CC4E;
        case DRV8874_STM32G0_TIM_CHANNEL_COUNT:
        default:
            return 0U;
    }
}

/* Map a logical channel to its CMSIS CCxP bit or an invalid sentinel. */
static uint32_t drv8874_stm32g0_channel_polarity_mask(drv8874_stm32g0_tim_channel_t channel)
{
    switch (channel) {
        case DRV8874_STM32G0_TIM_CHANNEL_1:
            return TIM_CCER_CC1P;
        case DRV8874_STM32G0_TIM_CHANNEL_2:
            return TIM_CCER_CC2P;
        case DRV8874_STM32G0_TIM_CHANNEL_3:
            return TIM_CCER_CC3P;
        case DRV8874_STM32G0_TIM_CHANNEL_4:
            return TIM_CCER_CC4P;
        case DRV8874_STM32G0_TIM_CHANNEL_COUNT:
        default:
            return UINT32_MAX;
    }
}

/* Resolve the selected CCR without assuming register-array pointer arithmetic. */
static volatile uint32_t *drv8874_stm32g0_compare_register(
    const drv8874_stm32g0_input_endpoint_t *endpoint
)
{
    TIM_TypeDef *timer = endpoint->resource.pwm.timer;

    switch (endpoint->resource.pwm.channel) {
        case DRV8874_STM32G0_TIM_CHANNEL_1:
            return &timer->CCR1;
        case DRV8874_STM32G0_TIM_CHANNEL_2:
            return &timer->CCR2;
        case DRV8874_STM32G0_TIM_CHANNEL_3:
            return &timer->CCR3;
        case DRV8874_STM32G0_TIM_CHANNEL_4:
            return &timer->CCR4;
        case DRV8874_STM32G0_TIM_CHANNEL_COUNT:
        default:
            return NULL;
    }
}

/* G030 supports four channels on TIM1/TIM3 and CH1 on TIM14/16/17. */
static bool drv8874_stm32g0_timer_channel_valid(
    const drv8874_stm32g0_pwm_endpoint_t *pwm
)
{
    if (pwm->timer == TIM1 || pwm->timer == TIM3) {
        return (unsigned int)pwm->channel < (unsigned int)DRV8874_STM32G0_TIM_CHANNEL_COUNT;
    }
    return (pwm->timer == TIM14 || pwm->timer == TIM16 || pwm->timer == TIM17) &&
           pwm->channel == DRV8874_STM32G0_TIM_CHANNEL_1;
}

/* TIM1, TIM16 and TIM17 have a main output gate. */
static bool drv8874_stm32g0_has_moe(const TIM_TypeDef *timer)
{
    return timer == TIM1 || timer == TIM16 || timer == TIM17;
}

/* Check edge-aligned up-counting, active-high PWM mode 1 and preload. */
static bool drv8874_stm32g0_pwm_mode_valid(const drv8874_stm32g0_pwm_endpoint_t *pwm)
{
    uint32_t ccmr;
    uint32_t mode;
    uint32_t preload;
    uint32_t mode_extension;
    uint32_t selection;
    uint32_t polarity_mask;

    if (!drv8874_stm32g0_timer_channel_valid(pwm) ||
        (pwm->timer->CR1 & (TIM_CR1_DIR | TIM_CR1_CMS | TIM_CR1_UDIS | TIM_CR1_OPM)) != 0U) {
        return false;
    }

    polarity_mask = drv8874_stm32g0_channel_polarity_mask(pwm->channel);
    if ((polarity_mask == UINT32_MAX) ||
       ((pwm->timer->CCER & polarity_mask) != 0U)) {
        return false;
    }

    /* RM0454 TIMx_CCMR1/2 output mode: OCxM[3] is separate from OCxM[2:0]. */
    switch (pwm->channel) {
        case DRV8874_STM32G0_TIM_CHANNEL_1:
            ccmr = pwm->timer->CCMR1;
            selection = (ccmr >> 0U) & 0x3U;
            mode = (ccmr >> 4U) & 0x7U;
            preload = (ccmr >> 3U) & 0x1U;
            mode_extension = (ccmr >> 16U) & 0x1U;
            break;
        case DRV8874_STM32G0_TIM_CHANNEL_2:
            ccmr = pwm->timer->CCMR1;
            selection = (ccmr >> 8U) & 0x3U;
            mode = (ccmr >> 12U) & 0x7U;
            preload = (ccmr >> 11U) & 0x1U;
            mode_extension = (ccmr >> 24U) & 0x1U;
            break;
        case DRV8874_STM32G0_TIM_CHANNEL_3:
            ccmr = pwm->timer->CCMR2;
            selection = (ccmr >> 0U) & 0x3U;
            mode = (ccmr >> 4U) & 0x7U;
            preload = (ccmr >> 3U) & 0x1U;
            mode_extension = (ccmr >> 16U) & 0x1U;
            break;
        case DRV8874_STM32G0_TIM_CHANNEL_4:
            ccmr = pwm->timer->CCMR2;
            selection = (ccmr >> 8U) & 0x3U;
            mode = (ccmr >> 12U) & 0x7U;
            preload = (ccmr >> 11U) & 0x1U;
            mode_extension = (ccmr >> 24U) & 0x1U;
            break;
        case DRV8874_STM32G0_TIM_CHANNEL_COUNT:
        default:
            return false;
    }

    /* OCxM = 0b0110 selects PWM mode 1; OCxPE enables compare preload. */
    return (selection == 0U) && (mode == 6U) && (mode_extension == 0U) && (preload == 1U);
}

/* Validate GPIO or PWM resources before using their register addresses. */
static bool drv8874_stm32g0_endpoint_valid(const drv8874_stm32g0_input_endpoint_t *endpoint)
{
    switch (endpoint->kind) {
        case DRV8874_STM32G0_ENDPOINT_GPIO:
            return (endpoint->resource.gpio.port != NULL) &&
                   drv8874_stm32g0_pin_mask_valid(endpoint->resource.gpio.pin_mask);

        case DRV8874_STM32G0_ENDPOINT_PWM:
            if ((endpoint->resource.pwm.timer == NULL) ||
               ((unsigned int)endpoint->resource.pwm.channel >=
                (unsigned int)DRV8874_STM32G0_TIM_CHANNEL_COUNT) ||
               (endpoint->resource.pwm.period_ticks == 0U) ||
               (endpoint->resource.pwm.period_ticks > DRV8874_STM32G0_PWM_PERIOD_MAX) ||
               (endpoint->resource.pwm.runtime_policy !=
                DRV8874_STM32G0_PWM_RUNTIME_GATED_EXCLUSIVE)) {
                return false;
            }

            if ((endpoint->resource.pwm.timer->ARR + 1U) !=
               endpoint->resource.pwm.period_ticks) {
                return false;
            }

            if (!drv8874_stm32g0_pwm_mode_valid(&endpoint->resource.pwm)) {
                return false;
            }

            return true;

        case DRV8874_STM32G0_ENDPOINT_KIND_COUNT:
        default:
            return false;
    }
}

/* Require a stopped counter, disabled channel and zero CCR before binding. */
static bool drv8874_stm32g0_gated_endpoint_safe_at_bind(
    const drv8874_stm32g0_input_endpoint_t *endpoint
)
{
    volatile uint32_t *compare_register;
    uint32_t channel_mask;

    if ((endpoint->kind != DRV8874_STM32G0_ENDPOINT_PWM) ||
       (endpoint->resource.pwm.runtime_policy !=
        DRV8874_STM32G0_PWM_RUNTIME_GATED_EXCLUSIVE)) {
        return true;
    }

    channel_mask = drv8874_stm32g0_channel_enable_mask(
        endpoint->resource.pwm.channel
    );
    compare_register = drv8874_stm32g0_compare_register(endpoint);

    return (!drv8874_stm32g0_has_moe(endpoint->resource.pwm.timer) ||
            (endpoint->resource.pwm.timer->BDTR & TIM_BDTR_MOE) == 0U) &&
           (channel_mask != 0U) &&
           (compare_register != NULL) &&
           ((endpoint->resource.pwm.timer->CR1 & TIM_CR1_CEN) == 0U) &&
           ((endpoint->resource.pwm.timer->CCER & UINT32_C(0x5555)) == 0U) &&
           (endpoint->resource.pwm.timer->DIER == 0U) &&
           (*compare_register == 0U);
}

/* Reject GPIO input endpoints that alias the sleep or fault signal. */
static drv8874_result_t drv8874_stm32g0_validate_signal_aliases(
    const drv8874_stm32g0_config_t *config
)
{
    unsigned int index;

    for (index = 0U; index < (unsigned int)DRV8874_INPUT_COUNT; index++) {
        const drv8874_stm32g0_input_endpoint_t *endpoint = &config->inputs[index];

        if (endpoint->kind == DRV8874_STM32G0_ENDPOINT_GPIO) {
            if ((!drv8874_stm32g0_gpio_absent(&config->sleep) &&
                drv8874_stm32g0_same_gpio(
                    endpoint->resource.gpio.port,
                    endpoint->resource.gpio.pin_mask,
                    config->sleep.port,
                    config->sleep.pin_mask
                )) ||
               (!drv8874_stm32g0_gpio_absent(&config->fault) &&
                drv8874_stm32g0_same_gpio(
                    endpoint->resource.gpio.port,
                    endpoint->resource.gpio.pin_mask,
                    config->fault.port,
                    config->fault.pin_mask
                ))) {
                return DRV8874_RESULT_INVALID_ARGUMENT;
            }
        }
    }

    return DRV8874_RESULT_OK;
}

/* Paired CCR transfers require sole ownership of a common update event. */
static bool drv8874_stm32g0_pair_valid(const drv8874_stm32g0_config_t *config)
{
    const drv8874_stm32g0_input_endpoint_t *a = &config->inputs[DRV8874_INPUT_1];
    const drv8874_stm32g0_input_endpoint_t *b = &config->inputs[DRV8874_INPUT_2];

    if (a->kind != DRV8874_STM32G0_ENDPOINT_PWM ||
        b->kind != DRV8874_STM32G0_ENDPOINT_PWM ||
        a->resource.pwm.timer != b->resource.pwm.timer ||
        a->resource.pwm.runtime_policy != DRV8874_STM32G0_PWM_RUNTIME_GATED_EXCLUSIVE ||
        b->resource.pwm.runtime_policy != DRV8874_STM32G0_PWM_RUNTIME_GATED_EXCLUSIVE ||
        drv8874_stm32g0_gpio_absent(&config->sleep)) {
        return false;
    }
    return (a->resource.pwm.timer->CR1 & TIM_CR1_UDIS) == 0U &&
           a->resource.pwm.timer->DIER == 0U;
}

/* Map the GPIO peripheral to the EXTI_EXTICR port selector (RM0454 12.5.6). */
static uint32_t drv8874_stm32g0_exti_selector(const GPIO_TypeDef *gpio)
{
    if (gpio == GPIOA) { return 0U; }
    if (gpio == GPIOB) { return 1U; }
    if (gpio == GPIOC) { return 2U; }
    if (gpio == GPIOD) { return 3U; }
    if (gpio == GPIOF) { return 5U; }
    return UINT32_MAX;
}

/* Validate already-configured EXTI routing; do not modify board IRQ configuration. */
static bool drv8874_stm32g0_guard_valid(const drv8874_stm32g0_config_t *config)
{
    const uint32_t mask = config->fault.pin_mask;
    if (drv8874_stm32g0_gpio_absent(&config->fault) ||
        drv8874_stm32g0_gpio_absent(&config->sleep) ||
        (config->sleep.port->ODR & config->sleep.pin_mask) != 0U) {
        return false;
    }
    uint32_t index = 0U;
    while ((mask >> index) != 1U) {
        ++index;
    }
    const uint32_t selector = drv8874_stm32g0_exti_selector(config->fault.port);
    const uint32_t mux = (EXTI->EXTICR[index / 4U] >> ((index % 4U) * 8U)) & 0xFFU;
    return selector == mux && (EXTI->FTSR1 & mask) != 0U &&
        (EXTI->RTSR1 & mask) == 0U && (EXTI->IMR1 & mask) != 0U;
}

/* Reject conflicting resources and inconsistent optional callbacks before binding. */
static drv8874_result_t drv8874_stm32g0_validate_config(const drv8874_stm32g0_config_t *config)
{
    if (config == NULL) {
        return DRV8874_RESULT_NULL_ARGUMENT;
    }

    if (!drv8874_stm32g0_endpoint_valid(&config->inputs[DRV8874_INPUT_1]) ||
       !drv8874_stm32g0_endpoint_valid(&config->inputs[DRV8874_INPUT_2]) ||
       !drv8874_stm32g0_optional_gpio_valid(&config->sleep) ||
       !drv8874_stm32g0_optional_gpio_valid(&config->fault) ||
       !drv8874_stm32g0_gated_endpoint_safe_at_bind(&config->inputs[DRV8874_INPUT_1]) ||
       !drv8874_stm32g0_gated_endpoint_safe_at_bind(&config->inputs[DRV8874_INPUT_2])) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }

    if ((config->inputs[DRV8874_INPUT_1].kind == DRV8874_STM32G0_ENDPOINT_GPIO) &&
       (config->inputs[DRV8874_INPUT_2].kind == DRV8874_STM32G0_ENDPOINT_GPIO) &&
       drv8874_stm32g0_same_gpio(
           config->inputs[DRV8874_INPUT_1].resource.gpio.port,
           config->inputs[DRV8874_INPUT_1].resource.gpio.pin_mask,
           config->inputs[DRV8874_INPUT_2].resource.gpio.port,
           config->inputs[DRV8874_INPUT_2].resource.gpio.pin_mask
       )) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }

    if ((config->inputs[DRV8874_INPUT_1].kind == DRV8874_STM32G0_ENDPOINT_PWM) &&
       (config->inputs[DRV8874_INPUT_2].kind == DRV8874_STM32G0_ENDPOINT_PWM) &&
       (config->inputs[DRV8874_INPUT_1].resource.pwm.timer ==
        config->inputs[DRV8874_INPUT_2].resource.pwm.timer)) {
        if ((config->inputs[DRV8874_INPUT_1].resource.pwm.channel ==
            config->inputs[DRV8874_INPUT_2].resource.pwm.channel) ||
           (config->inputs[DRV8874_INPUT_1].resource.pwm.period_ticks !=
            config->inputs[DRV8874_INPUT_2].resource.pwm.period_ticks) ||
           (config->inputs[DRV8874_INPUT_1].resource.pwm.runtime_policy !=
            config->inputs[DRV8874_INPUT_2].resource.pwm.runtime_policy)) {
            return DRV8874_RESULT_INVALID_ARGUMENT;
        }
    }

    if (!drv8874_stm32g0_gpio_absent(&config->sleep) &&
       !drv8874_stm32g0_gpio_absent(&config->fault) &&
       drv8874_stm32g0_same_gpio(
           config->sleep.port,
           config->sleep.pin_mask,
           config->fault.port,
           config->fault.pin_mask
       )) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }

    if (drv8874_stm32g0_validate_signal_aliases(config) != DRV8874_RESULT_OK) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }

    if (config->observe_wake_indications && !config->exti_fault_guard) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }

    if (config->exti_fault_guard && !drv8874_stm32g0_guard_valid(config)) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }

    if (config->coherent_pwm_pair && !drv8874_stm32g0_pair_valid(config)) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }

    if ((config->current.read_current_ma == NULL) &&
       (config->current.read_ipropi_raw == NULL) &&
       (config->current.context != NULL)) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }

    return DRV8874_RESULT_OK;
}

/* Recover a bound adapter from the opaque portable port context. */
static drv8874_stm32g0_adapter_t *drv8874_stm32g0_from_context(void *context)
{
    drv8874_stm32g0_adapter_t *adapter = (drv8874_stm32g0_adapter_t *)context;

    if ((adapter == NULL) ||
       (adapter->signature != DRV8874_STM32G0_SIGNATURE) ||
       (adapter->config == NULL)) {
        return NULL;
    }
    return adapter;
}


/* Save and restore the caller's interrupt mask; never unconditionally enable IRQs. */
static uint32_t drv8874_stm32g0_guard_lock(void)
{
    const uint32_t saved = __get_PRIMASK();
    __disable_irq();
    return saved;
}

/* Finish peripheral writes before restoring interrupt delivery. */
static void drv8874_stm32g0_guard_unlock(uint32_t saved)
{
    __DSB();
    __set_PRIMASK(saved);
}

/* Inhibit through the independent nSLEEP GPIO; no timer RMW in ISR. */
static void drv8874_stm32g0_guard_assert(drv8874_stm32g0_adapter_t *adapter)
{
    /* Aborting an observation must not silently discard its evidence. */
    if (adapter->wake_observing && adapter->wake_indication) {
        adapter->fault_pending = true;
    }
    adapter->wake_observing = false;
    adapter->wake_indication = false;
    adapter->guard_inhibited = true;
    const drv8874_stm32g0_gpio_t *sleep = &adapter->config->sleep;
    sleep->port->BSRR = sleep->pin_mask << 16U;
}

/* Called with PRIMASK set. Capture hardware pending even if pin has recovered. */
static bool drv8874_stm32g0_guard_capture(drv8874_stm32g0_adapter_t *adapter)
{
    const uint32_t mask = adapter->config->fault.pin_mask;
    const bool edge = (EXTI->FPR1 & mask) != 0U;
    const bool active = (adapter->config->fault.port->IDR & mask) == 0U;
    if (adapter->wake_observing) {
        if (edge || active) {
            adapter->wake_indication = true;
        }
    } else if (edge || (active && !adapter->guard_inhibited)) {
        drv8874_stm32g0_guard_assert(adapter);
        adapter->fault_pending = true;
    }
    if (edge) {
        EXTI->FPR1 = mask; /* W1C only this line; never RMW a shared pending register. */
        __DSB();
    }
    return edge;
}

/* Core safe-action hook; does not manufacture an nFAULT edge. */
static drv8874_port_result_t drv8874_stm32g0_force_inhibit(void *context)
{
    drv8874_stm32g0_adapter_t *adapter = drv8874_stm32g0_from_context(context);
    if (adapter == NULL || !adapter->config->exti_fault_guard) {
        return DRV8874_PORT_ERROR;
    }
    const uint32_t saved = drv8874_stm32g0_guard_lock();
    drv8874_stm32g0_guard_assert(adapter);
    drv8874_stm32g0_guard_unlock(saved);
    return DRV8874_PORT_OK;
}

/* Consume only the mailbox, not the inhibition. */
static drv8874_port_result_t drv8874_stm32g0_take_fault(void *context, bool *pending)
{
    drv8874_stm32g0_adapter_t *adapter = drv8874_stm32g0_from_context(context);
    if (adapter == NULL || pending == NULL || !adapter->config->exti_fault_guard) {
        return DRV8874_PORT_ERROR;
    }
    const uint32_t saved = drv8874_stm32g0_guard_lock();
    (void)drv8874_stm32g0_guard_capture(adapter);
    *pending = adapter->fault_pending;
    adapter->fault_pending = false;
    drv8874_stm32g0_guard_unlock(saved);
    return DRV8874_PORT_OK;
}

/* Explicit ACK while sleep remains asserted. A captured or active fault wins. */
static drv8874_port_result_t drv8874_stm32g0_rearm(void *context)
{
    drv8874_stm32g0_adapter_t *adapter = drv8874_stm32g0_from_context(context);
    if (adapter == NULL || !adapter->config->exti_fault_guard) {
        return DRV8874_PORT_ERROR;
    }
    const uint32_t saved = drv8874_stm32g0_guard_lock();
    const drv8874_stm32g0_config_t *config = adapter->config;
    (void)drv8874_stm32g0_guard_capture(adapter);
    if (!adapter->wake_observing && !adapter->fault_pending && drv8874_stm32g0_guard_valid(config) &&
        (config->fault.port->IDR & config->fault.pin_mask) != 0U) {
        adapter->guard_inhibited = false;
        (void)drv8874_stm32g0_guard_capture(adapter);
    } else {
        drv8874_stm32g0_guard_assert(adapter);
    }
    const bool inhibited = adapter->guard_inhibited;
    drv8874_stm32g0_guard_unlock(saved);
    return inhibited ? DRV8874_PORT_INHIBITED : DRV8874_PORT_OK;
}

/* Validate an input command and compute its register effect without writes. */
static drv8874_port_result_t drv8874_stm32g0_prepare_input(
    const drv8874_stm32g0_input_endpoint_t *endpoint,
    const drv8874_input_command_t *command,
    drv8874_stm32g0_input_effect_t *effect
)
{
    if (!drv8874_stm32g0_endpoint_valid(endpoint) ||
       (command == NULL) ||
       ((unsigned int)command->kind >= (unsigned int)DRV8874_INPUT_KIND_COUNT) ||
       (command->duty > DRV8874_DUTY_MAX) ||
       ((command->kind != DRV8874_INPUT_PWM) && (command->duty != 0U))) {
        return DRV8874_PORT_ERROR;
    }

    effect->electrical_low = false;
    effect->gpio_high = false;
    effect->compare = 0U;

    if (endpoint->kind == DRV8874_STM32G0_ENDPOINT_GPIO) {
        if (command->kind == DRV8874_INPUT_PWM) {
            return DRV8874_PORT_UNSUPPORTED;
        }
        effect->gpio_high = command->kind == DRV8874_INPUT_HIGH;
        effect->electrical_low = !effect->gpio_high;
        return DRV8874_PORT_OK;
    }

    switch (command->kind) {
        case DRV8874_INPUT_LOW:
            effect->compare = 0U;
            break;
        case DRV8874_INPUT_HIGH:
            effect->compare = endpoint->resource.pwm.period_ticks;
            break;
        case DRV8874_INPUT_PWM:
            if (!drv8874_stm32g0_pwm_compare(
                    endpoint->resource.pwm.period_ticks, command->duty, &effect->compare)) {
                return DRV8874_PORT_REJECTED;
            }
            break;
        case DRV8874_INPUT_KIND_COUNT:
        default:
            return DRV8874_PORT_ERROR;
    }

    effect->electrical_low = effect->compare == 0U;
    return DRV8874_PORT_OK;
}

/* Apply a prepared GPIO or PWM effect through the owning peripheral. */
static void drv8874_stm32g0_write_input(
    const drv8874_stm32g0_input_endpoint_t *endpoint,
    const drv8874_stm32g0_input_effect_t *effect
)
{
    if (endpoint->kind == DRV8874_STM32G0_ENDPOINT_GPIO) {
        /* BSRR sets or resets the selected pin without an ODR read-modify-write. */
        endpoint->resource.gpio.port->BSRR = effect->gpio_high
            ? endpoint->resource.gpio.pin_mask
            : (endpoint->resource.gpio.pin_mask << 16U);
    } else {
        volatile uint32_t *compare_register = drv8874_stm32g0_compare_register(endpoint);
        *compare_register = effect->compare;
    }
}

/* Request a timer update to transfer preloaded compare values. */
static void drv8874_stm32g0_force_timer_update(TIM_TypeDef *timer)
{
    /* UIF is rc_w0: write zero only to UIF; do not RMW other pending flags. */
    timer->EGR = TIM_EGR_UG;
    timer->SR = (uint32_t)~(uint32_t)TIM_SR_UIF;
}

/* Transfer zero compares before applying nonzero input effects. */
static void drv8874_stm32g0_latch_low_pwm_effects(
    const drv8874_stm32g0_config_t *config,
    const drv8874_stm32g0_input_effect_t effects[DRV8874_INPUT_COUNT]
)
{
    unsigned int index;
    TIM_TypeDef *first_timer = NULL;

    for (index = 0U; index < (unsigned int)DRV8874_INPUT_COUNT; index++) {
        if ((config->inputs[index].kind == DRV8874_STM32G0_ENDPOINT_PWM) &&
           effects[index].electrical_low) {
            TIM_TypeDef *timer = config->inputs[index].resource.pwm.timer;

            if (timer != first_timer) {
                drv8874_stm32g0_force_timer_update(timer);
                if (first_timer == NULL) {
                    first_timer = timer;
                }
            }
        }
    }
}

/* Suppress update transfers while writing both preloaded CCRs; commit with UG. */
static drv8874_port_result_t drv8874_stm32g0_commit_pair(
    const drv8874_stm32g0_config_t *config,
    const drv8874_stm32g0_input_effect_t effects[DRV8874_INPUT_COUNT]
)
{
    if (!drv8874_stm32g0_pair_valid(config)) {
        return DRV8874_PORT_ERROR;
    }
    TIM_TypeDef *timer = config->inputs[DRV8874_INPUT_1].resource.pwm.timer;
    timer->CR1 |= TIM_CR1_UDIS;
    drv8874_stm32g0_write_input(&config->inputs[DRV8874_INPUT_1], &effects[DRV8874_INPUT_1]);
    drv8874_stm32g0_write_input(&config->inputs[DRV8874_INPUT_2], &effects[DRV8874_INPUT_2]);
    timer->CR1 &= ~TIM_CR1_UDIS;
    drv8874_stm32g0_force_timer_update(timer);
    return DRV8874_PORT_OK;
}

/* Validate both commands before writing outputs in the required order. */
static drv8874_port_result_t drv8874_stm32g0_apply_inputs(
    void *context,
    const drv8874_input_command_t *input1,
    const drv8874_input_command_t *input2
)
{
    drv8874_stm32g0_adapter_t *adapter = drv8874_stm32g0_from_context(context);
    const drv8874_input_command_t *commands[DRV8874_INPUT_COUNT] = {input1, input2};
    drv8874_stm32g0_input_effect_t effects[DRV8874_INPUT_COUNT];
    drv8874_port_result_t result;
    unsigned int index;

    if (adapter == NULL) {
        return DRV8874_PORT_ERROR;
    }

    /* Reject either invalid command before touching the first output. */
    for (index = 0U; index < (unsigned int)DRV8874_INPUT_COUNT; index++) {
        result = drv8874_stm32g0_prepare_input(
            &adapter->config->inputs[index],
            commands[index],
            &effects[index]
        );
        if (result != DRV8874_PORT_OK) {
            return result;
        }
    }

    if (adapter->config->coherent_pwm_pair) {
        return drv8874_stm32g0_commit_pair(adapter->config, effects);
    }

    /* Phase 1: force low outputs and latch zero PWM before any high output. */
    for (index = 0U; index < (unsigned int)DRV8874_INPUT_COUNT; index++) {
        if (effects[index].electrical_low) {
            drv8874_stm32g0_write_input(&adapter->config->inputs[index], &effects[index]);
        }
    }

    drv8874_stm32g0_latch_low_pwm_effects(adapter->config, effects);

    /* Phase 2: apply non-low GPIO levels before nonzero PWM. */
    for (index = 0U; index < (unsigned int)DRV8874_INPUT_COUNT; index++) {
        if (!effects[index].electrical_low &&
           (adapter->config->inputs[index].kind == DRV8874_STM32G0_ENDPOINT_GPIO)) {
            drv8874_stm32g0_write_input(&adapter->config->inputs[index], &effects[index]);
        }
    }

    for (index = 0U; index < (unsigned int)DRV8874_INPUT_COUNT; index++) {
        if (!effects[index].electrical_low &&
           (adapter->config->inputs[index].kind == DRV8874_STM32G0_ENDPOINT_PWM)) {
            drv8874_stm32g0_write_input(&adapter->config->inputs[index], &effects[index]);
        }
    }

    return DRV8874_PORT_OK;
}

/* Avoid gating the same managed timer twice for two endpoints. */
static bool drv8874_stm32g0_timer_already_handled(
    const drv8874_stm32g0_config_t *config,
    unsigned int current_index,
    TIM_TypeDef *timer
)
{
    unsigned int index;

    for (index = 0U; index < current_index; index++) {
        if ((config->inputs[index].kind == DRV8874_STM32G0_ENDPOINT_PWM) &&
           (config->inputs[index].resource.pwm.runtime_policy ==
            DRV8874_STM32G0_PWM_RUNTIME_GATED_EXCLUSIVE) &&
           (config->inputs[index].resource.pwm.timer == timer)) {
            return true;
        }
    }
    return false;
}

/* Start or stop an exclusively owned PWM timer with zero compare. */
static bool drv8874_stm32g0_set_managed_timer_runtime(
    const drv8874_stm32g0_config_t *config,
    TIM_TypeDef *timer,
    bool enable
)
{
    uint32_t channel_mask = 0U;
    unsigned int index;

    for (index = 0U; index < (unsigned int)DRV8874_INPUT_COUNT; index++) {
        const drv8874_stm32g0_input_endpoint_t *endpoint = &config->inputs[index];
        if ((endpoint->kind == DRV8874_STM32G0_ENDPOINT_PWM) &&
           (endpoint->resource.pwm.runtime_policy ==
            DRV8874_STM32G0_PWM_RUNTIME_GATED_EXCLUSIVE) &&
           (endpoint->resource.pwm.timer == timer)) {
            volatile uint32_t *compare_register = drv8874_stm32g0_compare_register(endpoint);
            if (compare_register == NULL) {
                return false;
            }
            *compare_register = 0U;
            channel_mask |= drv8874_stm32g0_channel_enable_mask(endpoint->resource.pwm.channel);
        }
    }

    if (enable) {
        /* Transfer zero CCR before enabling channel, MOE and counter. */
        timer->CR1 &= ~TIM_CR1_CEN;
        timer->CNT = 0U;
        drv8874_stm32g0_force_timer_update(timer);
        timer->CCER |= channel_mask;
        if (drv8874_stm32g0_has_moe(timer)) {
            timer->BDTR |= TIM_BDTR_MOE;
        }
        timer->CR1 |= TIM_CR1_CEN;
    } else {
        timer->CCER &= ~channel_mask;
        if (drv8874_stm32g0_has_moe(timer)) {
            timer->BDTR &= ~TIM_BDTR_MOE;
        }
        timer->CR1 &= ~TIM_CR1_CEN;
        timer->CNT = 0U;
    }
    return true;
}

/* Gate each distinct adapter-owned PWM timer once. */
static bool drv8874_stm32g0_set_all_managed_pwm_runtime(
    const drv8874_stm32g0_config_t *config,
    bool enable
)
{
    unsigned int index;

    for (index = 0U; index < (unsigned int)DRV8874_INPUT_COUNT; index++) {
        const drv8874_stm32g0_input_endpoint_t *endpoint = &config->inputs[index];
        if ((endpoint->kind == DRV8874_STM32G0_ENDPOINT_PWM) &&
           (endpoint->resource.pwm.runtime_policy ==
            DRV8874_STM32G0_PWM_RUNTIME_GATED_EXCLUSIVE) &&
           !drv8874_stm32g0_timer_already_handled(config, index, endpoint->resource.pwm.timer)) {
            if (!drv8874_stm32g0_set_managed_timer_runtime(
                    config, endpoint->resource.pwm.timer, enable)) {
                return false;
            }
        }
    }
    return true;
}

/* Sequence active-low nSLEEP and the managed PWM runtime gate. */
static drv8874_port_result_t drv8874_stm32g0_set_sleep(void *context, bool sleep_requested)
{
    drv8874_stm32g0_adapter_t *adapter = drv8874_stm32g0_from_context(context);
    const drv8874_stm32g0_gpio_t *sleep;

    if (adapter == NULL) {
        return DRV8874_PORT_ERROR;
    }

    sleep = &adapter->config->sleep;
    if (!drv8874_stm32g0_optional_gpio_valid(sleep)) {
        return DRV8874_PORT_ERROR;
    }
    if (drv8874_stm32g0_gpio_absent(sleep)) {
        return DRV8874_PORT_UNSUPPORTED;
    }

    if (sleep_requested) {
        /* Assert nSLEEP before stopping the managed PWM resource. */
        sleep->port->BSRR = sleep->pin_mask << 16U;
        if (!drv8874_stm32g0_set_all_managed_pwm_runtime(adapter->config, false)) {
            return DRV8874_PORT_ERROR;
        }
    } else {
        /* Start with zero PWM before releasing nSLEEP. */
        if (!drv8874_stm32g0_set_all_managed_pwm_runtime(adapter->config, true)) {
            sleep->port->BSRR = sleep->pin_mask << 16U;
            return DRV8874_PORT_ERROR;
        }
        sleep->port->BSRR = sleep->pin_mask;
    }

    return DRV8874_PORT_OK;
}

/* Serialize guarded output writes; reject energizing commands while inhibited. */
static drv8874_port_result_t drv8874_stm32g0_guarded_apply(
    void *context,
    const drv8874_input_command_t *input1,
    const drv8874_input_command_t *input2
)
{
    drv8874_stm32g0_adapter_t *adapter = drv8874_stm32g0_from_context(context);
    if (adapter == NULL || input1 == NULL || input2 == NULL) {
        return DRV8874_PORT_ERROR;
    }
    const uint32_t saved = drv8874_stm32g0_guard_lock();
    (void)drv8874_stm32g0_guard_capture(adapter);
    const bool safe_low = input1->kind == DRV8874_INPUT_LOW && input2->kind == DRV8874_INPUT_LOW;
    drv8874_port_result_t result = DRV8874_PORT_INHIBITED;
    if ((!adapter->guard_inhibited && !adapter->wake_observing) || safe_low) {
        result = drv8874_stm32g0_apply_inputs(context, input1, input2);
        (void)drv8874_stm32g0_guard_capture(adapter);
        if (!safe_low && adapter->guard_inhibited) {
            result = DRV8874_PORT_INHIBITED;
        }
    }
    drv8874_stm32g0_guard_unlock(saved);
    return result;
}

/* Never release nSLEEP while the logical gate is latched. */
static drv8874_port_result_t drv8874_stm32g0_guarded_sleep(void *context, bool sleep)
{
    drv8874_stm32g0_adapter_t *adapter = drv8874_stm32g0_from_context(context);
    if (adapter == NULL) {
        return DRV8874_PORT_ERROR;
    }
    const uint32_t saved = drv8874_stm32g0_guard_lock();
    (void)drv8874_stm32g0_guard_capture(adapter);
    drv8874_port_result_t result = DRV8874_PORT_INHIBITED;
    if (sleep) {
        if (adapter->wake_observing && adapter->wake_indication) {
            drv8874_stm32g0_guard_assert(adapter);
        }
        adapter->wake_observing = false;
        adapter->wake_indication = false;
        result = drv8874_stm32g0_set_sleep(context, true);
        (void)drv8874_stm32g0_guard_capture(adapter);
    } else if (!adapter->guard_inhibited && !adapter->wake_observing) {
        if (adapter->config->observe_wake_indications) {
            /* Explicitly commit 00 before opening observation. A prior edge stays strict. */
            const drv8874_input_command_t low = {DRV8874_INPUT_LOW, 0U};
            result = drv8874_stm32g0_apply_inputs(context, &low, &low);
            (void)drv8874_stm32g0_guard_capture(adapter);
            if (result != DRV8874_PORT_OK || adapter->guard_inhibited) {
                drv8874_stm32g0_guard_assert(adapter);
                drv8874_stm32g0_guard_unlock(saved);
                return result == DRV8874_PORT_OK ? DRV8874_PORT_INHIBITED : result;
            }
            adapter->wake_indication = false;
            adapter->wake_observing = true;
        }
        result = drv8874_stm32g0_set_sleep(context, false);
        (void)drv8874_stm32g0_guard_capture(adapter);
        if (result != DRV8874_PORT_OK) {
            drv8874_stm32g0_guard_assert(adapter);
        } else if (adapter->guard_inhibited) {
            result = DRV8874_PORT_INHIBITED;
        }
    }
    drv8874_stm32g0_guard_unlock(saved);
    return result;
}

/* Close observation under the same mask as capture; a persistent low is never accepted. */
static drv8874_port_result_t drv8874_stm32g0_finish_wake(void *context, bool *observed)
{
    drv8874_stm32g0_adapter_t *adapter = drv8874_stm32g0_from_context(context);
    if (adapter == NULL || observed == NULL || !adapter->config->observe_wake_indications) {
        return DRV8874_PORT_ERROR;
    }
    const uint32_t saved = drv8874_stm32g0_guard_lock();
    if (!adapter->wake_observing || adapter->guard_inhibited) {
        drv8874_stm32g0_guard_assert(adapter);
        drv8874_stm32g0_guard_unlock(saved);
        return DRV8874_PORT_INHIBITED;
    }
    (void)drv8874_stm32g0_guard_capture(adapter);
    const bool seen = adapter->wake_indication;
    const uint32_t mask = adapter->config->fault.pin_mask;
    if ((adapter->config->fault.port->IDR & mask) == 0U || adapter->fault_pending) {
        adapter->fault_pending = true;
        drv8874_stm32g0_guard_assert(adapter);
        drv8874_stm32g0_guard_unlock(saved);
        return DRV8874_PORT_INHIBITED;
    }
    adapter->wake_observing = false;
    adapter->wake_indication = false;
    /* New hardware pending or low level after closing belongs to strict monitoring. */
    (void)drv8874_stm32g0_guard_capture(adapter);
    if (adapter->guard_inhibited || adapter->fault_pending) {
        drv8874_stm32g0_guard_assert(adapter);
        drv8874_stm32g0_guard_unlock(saved);
        return DRV8874_PORT_INHIBITED;
    }
    *observed = seen;
    drv8874_stm32g0_guard_unlock(saved);
    return DRV8874_PORT_OK;
}

/* Sample active-low nFAULT through the configured GPIO input. */
static drv8874_port_result_t drv8874_stm32g0_read_fault(void *context, bool *fault_active)
{
    drv8874_stm32g0_adapter_t *adapter = drv8874_stm32g0_from_context(context);
    const drv8874_stm32g0_gpio_t *fault;

    if ((adapter == NULL) || (fault_active == NULL)) {
        return DRV8874_PORT_ERROR;
    }

    fault = &adapter->config->fault;
    if (!drv8874_stm32g0_optional_gpio_valid(fault)) {
        return DRV8874_PORT_ERROR;
    }
    if (drv8874_stm32g0_gpio_absent(fault)) {
        return DRV8874_PORT_UNSUPPORTED;
    }

    *fault_active = (fault->port->IDR & fault->pin_mask) == 0U;
    return DRV8874_PORT_OK;
}

/* Forward the optional current request to its configured provider. */
static drv8874_port_result_t drv8874_stm32g0_read_current_ma(void *context, uint32_t *current_ma)
{
    drv8874_stm32g0_adapter_t *adapter = drv8874_stm32g0_from_context(context);

    if ((adapter == NULL) || (current_ma == NULL)) {
        return DRV8874_PORT_ERROR;
    }
    if (adapter->config->current.read_current_ma == NULL) {
        return DRV8874_PORT_UNSUPPORTED;
    }

    return adapter->config->current.read_current_ma(
        adapter->config->current.context,
        current_ma
    );
}

/* Forward a coherent ADC record from the board-owned acquisition provider. */
static drv8874_port_result_t drv8874_stm32g0_read_ipropi_raw(
    void *context,
    drv8874_ipropi_raw_t *raw
)
{
    drv8874_stm32g0_adapter_t *adapter = drv8874_stm32g0_from_context(context);

    if (adapter == NULL || raw == NULL) {
        return DRV8874_PORT_ERROR;
    }
    if (adapter->config->current.read_ipropi_raw == NULL) {
        return DRV8874_PORT_UNSUPPORTED;
    }
    return adapter->config->current.read_ipropi_raw(adapter->config->current.context, raw);
}

/* =========================================================================
 * API 01: drv8874_stm32g0_port_init
 * ========================================================================= */

drv8874_result_t drv8874_stm32g0_port_init(
    drv8874_stm32g0_adapter_t *adapter,
    const drv8874_stm32g0_config_t *config,
    drv8874_port_t *port
)
{
    drv8874_result_t result;
    drv8874_port_t constructed_port = {0};

    if ((adapter == NULL) || (port == NULL)) {
        return DRV8874_RESULT_NULL_ARGUMENT;
    }
    if (adapter->signature == DRV8874_STM32G0_SIGNATURE) {
        return DRV8874_RESULT_ALREADY_INITIALIZED;
    }
    if (adapter->signature != 0U) {
        return DRV8874_RESULT_INVALID_ARGUMENT;
    }

    result = drv8874_stm32g0_validate_config(config);
    if (result != DRV8874_RESULT_OK) {
        return result;
    }

    /* Borrow immutable configuration; no runtime copy or peripheral writes. */
    adapter->config = config;
    adapter->guard_inhibited = config->exti_fault_guard;
    adapter->fault_pending = false;
    adapter->wake_observing = false;
    adapter->wake_indication = false;
    adapter->signature = DRV8874_STM32G0_SIGNATURE;

    constructed_port.context = adapter;
    constructed_port.apply_inputs = drv8874_stm32g0_apply_inputs;

    if (config->inputs[DRV8874_INPUT_1].kind == DRV8874_STM32G0_ENDPOINT_PWM) {
        constructed_port.capabilities |= DRV8874_CAP_PWM_IN1;
    }
    if (config->inputs[DRV8874_INPUT_2].kind == DRV8874_STM32G0_ENDPOINT_PWM) {
        constructed_port.capabilities |= DRV8874_CAP_PWM_IN2;
    }
    if (!drv8874_stm32g0_gpio_absent(&config->sleep)) {
        constructed_port.capabilities |= DRV8874_CAP_SLEEP_CONTROL;
        constructed_port.set_sleep = drv8874_stm32g0_set_sleep;
    }
    if (!drv8874_stm32g0_gpio_absent(&config->fault)) {
        constructed_port.capabilities |= DRV8874_CAP_FAULT_READ;
        constructed_port.read_fault = drv8874_stm32g0_read_fault;
    }
    if (config->current.read_current_ma != NULL) {
        constructed_port.capabilities |= DRV8874_CAP_CURRENT_READ;
        constructed_port.read_current_ma = drv8874_stm32g0_read_current_ma;
    }

    if (config->current.read_ipropi_raw != NULL) {
        constructed_port.capabilities |= DRV8874_CAP_IPROPI_RAW;
        constructed_port.read_ipropi_raw = drv8874_stm32g0_read_ipropi_raw;
    }

    if (config->coherent_pwm_pair) {
        constructed_port.capabilities |= DRV8874_CAP_PWM_PAIR;
    }

    if (config->exti_fault_guard) {
        constructed_port.capabilities |= DRV8874_CAP_FAULT_GUARD;
        constructed_port.apply_inputs = drv8874_stm32g0_guarded_apply;
        constructed_port.set_sleep = drv8874_stm32g0_guarded_sleep;
        constructed_port.force_inhibit = drv8874_stm32g0_force_inhibit;
        constructed_port.take_fault = drv8874_stm32g0_take_fault;
        constructed_port.rearm = drv8874_stm32g0_rearm;
        if (config->observe_wake_indications) {
            constructed_port.capabilities |= DRV8874_CAP_WAKE_OBSERVATION;
            constructed_port.finish_wake = drv8874_stm32g0_finish_wake;
        }
    }

    *port = constructed_port;
    return DRV8874_RESULT_OK;
}

/* =========================================================================
 * API 02: drv8874_stm32g0_fault_irq
 * ========================================================================= */

bool drv8874_stm32g0_fault_irq(drv8874_stm32g0_adapter_t *adapter)
{
    if (drv8874_stm32g0_from_context(adapter) == NULL ||
        !adapter->config->exti_fault_guard) {
        return false;
    }
    const uint32_t saved = drv8874_stm32g0_guard_lock();
    const bool captured = drv8874_stm32g0_guard_capture(adapter);
    drv8874_stm32g0_guard_unlock(saved);
    return captured;
}
