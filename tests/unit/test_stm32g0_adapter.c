/* Host register tests of the actual STM32G030 adapter. */
#include "drv8874_stm32g0.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

TIM_TypeDef mock_tim1, mock_tim3, mock_tim14, mock_tim16, mock_tim17;
static GPIO_TypeDef gpio;
EXTI_TypeDef mock_exti;
GPIO_TypeDef mock_gpioa, mock_gpiob, mock_gpioc, mock_gpiod, mock_gpiof;
uint32_t mock_primask;

static drv8874_stm32g0_config_t fixture(TIM_TypeDef *timer)
{
    drv8874_stm32g0_config_t cfg = {0};
    *timer = (TIM_TypeDef){0};
    gpio = (GPIO_TypeDef){0};
    timer->ARR = 999U;
    timer->CCMR1 = UINT32_C(0x6868);
    cfg.inputs[0].kind = DRV8874_STM32G0_ENDPOINT_PWM;
    cfg.inputs[0].resource.pwm = (drv8874_stm32g0_pwm_endpoint_t){
        timer, DRV8874_STM32G0_TIM_CHANNEL_1, 1000U,
        DRV8874_STM32G0_PWM_RUNTIME_GATED_EXCLUSIVE};
    cfg.inputs[1].kind = DRV8874_STM32G0_ENDPOINT_GPIO;
    cfg.inputs[1].resource.gpio = (drv8874_stm32g0_gpio_endpoint_t){&gpio, 2U};
    cfg.sleep = (drv8874_stm32g0_gpio_t){&gpio, 4U};
    cfg.fault = (drv8874_stm32g0_gpio_t){&gpio, 8U};
    return cfg;
}

/* Invalid resource configurations must not construct a port. */
static void test_binding(void)
{
    drv8874_stm32g0_adapter_t adapter = {0};
    drv8874_port_t port = {0};
    drv8874_stm32g0_config_t cfg = fixture(TIM14);
    cfg.inputs[0].resource.pwm.channel = DRV8874_STM32G0_TIM_CHANNEL_2;
    assert(drv8874_stm32g0_port_init(&adapter, &cfg, &port) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg = fixture(TIM3);
    TIM3->CCMR1 |= 1U;
    assert(drv8874_stm32g0_port_init(&adapter, &cfg, &port) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg = fixture(TIM3);
    TIM3->CR1 = TIM_CR1_UDIS;
    assert(drv8874_stm32g0_port_init(&adapter, &cfg, &port) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg = fixture(TIM3);
    TIM3->CR1 = TIM_CR1_OPM;
    assert(drv8874_stm32g0_port_init(&adapter, &cfg, &port) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg = fixture(TIM16);
    TIM16->BDTR = TIM_BDTR_MOE;
    assert(drv8874_stm32g0_port_init(&adapter, &cfg, &port) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg = fixture(TIM3);
    cfg.inputs[1].resource.gpio.pin_mask = cfg.sleep.pin_mask;
    assert(drv8874_stm32g0_port_init(&adapter, &cfg, &port) == DRV8874_RESULT_INVALID_ARGUMENT);
    assert(adapter.signature == 0U && port.apply_inputs == NULL && gpio.BSRR == 0U);
}

/* Check gate register state for each supported advanced-output timer. */
static void test_gate(TIM_TypeDef *timer)
{
    drv8874_stm32g0_config_t cfg = fixture(timer);
    drv8874_stm32g0_adapter_t adapter = {0};
    drv8874_port_t port = {0};
    const drv8874_input_command_t pwm = {DRV8874_INPUT_PWM, 3000U};
    const drv8874_input_command_t high = {DRV8874_INPUT_HIGH, 0U};
    assert(drv8874_stm32g0_port_init(&adapter, &cfg, &port) == DRV8874_RESULT_OK);
    assert(port.set_sleep(port.context, false) == DRV8874_PORT_OK);
    assert(timer->CCR1 == 0U && (timer->CR1 & TIM_CR1_CEN) != 0U);
    assert((timer->CCER & TIM_CCER_CC1E) != 0U && gpio.BSRR == 4U);
    if (timer != TIM3) {
        assert((timer->BDTR & TIM_BDTR_MOE) != 0U);
    }
    assert(port.apply_inputs(port.context, &pwm, &high) == DRV8874_PORT_OK);
    assert(timer->CCR1 == 300U && gpio.BSRR == 2U);
    assert(port.set_sleep(port.context, true) == DRV8874_PORT_OK);
    assert(timer->CCR1 == 0U && (timer->CR1 & TIM_CR1_CEN) == 0U);
    assert((timer->CCER & TIM_CCER_CC1E) == 0U && gpio.BSRR == (4U << 16U));
    assert((timer->BDTR & TIM_BDTR_MOE) == 0U);
}

/* Verify active-low fault sampling and pre-write rejection. */
static void test_rejection(void)
{
    drv8874_stm32g0_config_t cfg = fixture(TIM3);
    drv8874_stm32g0_adapter_t adapter = {0};
    drv8874_port_t port = {0};
    const drv8874_input_command_t tiny = {DRV8874_INPUT_PWM, 1U};
    const drv8874_input_command_t high = {DRV8874_INPUT_HIGH, 0U};
    bool fault = false;
    assert(drv8874_stm32g0_port_init(&adapter, &cfg, &port) == DRV8874_RESULT_OK);
    assert(port.read_fault(port.context, &fault) == DRV8874_PORT_OK && fault);
    gpio.IDR = 8U;
    assert(port.read_fault(port.context, &fault) == DRV8874_PORT_OK && !fault);
    TIM3->CCR1 = 300U;
    gpio.BSRR = 123U;
    assert(port.apply_inputs(port.context, &tiny, &high) == DRV8874_PORT_REJECTED);
    assert(TIM3->CCR1 == 300U && gpio.BSRR == 123U);
}

/* Check paired CCR values and common-update request (not actual shadow timing). */
static void test_pair(void)
{
    drv8874_stm32g0_config_t cfg = fixture(TIM1);
    drv8874_stm32g0_adapter_t adapter = {0};
    drv8874_port_t port = {0};
    cfg.inputs[1] = cfg.inputs[0];
    cfg.inputs[1].resource.pwm.channel = DRV8874_STM32G0_TIM_CHANNEL_2;
    cfg.coherent_pwm_pair = true;
    const drv8874_input_command_t high = {DRV8874_INPUT_HIGH, 0U};
    const drv8874_input_command_t pwm = {DRV8874_INPUT_PWM, 7500U};
    assert(drv8874_stm32g0_port_init(&adapter, &cfg, &port) == DRV8874_RESULT_OK);
    assert((port.capabilities & DRV8874_CAP_PWM_PAIR) != 0U);
    assert(port.set_sleep(port.context, false) == DRV8874_PORT_OK);
    TIM1->EGR = 0U;
    assert(port.apply_inputs(port.context, &high, &pwm) == DRV8874_PORT_OK);
    assert(TIM1->CCR1 == 1000U && TIM1->CCR2 == 750U);
    assert(TIM1->EGR == TIM_EGR_UG && (TIM1->CR1 & TIM_CR1_UDIS) == 0U);
    assert((port.capabilities & DRV8874_CAP_FAULT_GUARD) == 0U);
}

/* Host mock records W1C writes; the test explicitly emulates their hardware effect. */
static void test_exti_guard(void)
{
    drv8874_stm32g0_config_t cfg = fixture(TIM3);
    drv8874_stm32g0_adapter_t adapter = {0};
    drv8874_port_t port = {0};
    const drv8874_input_command_t low = {DRV8874_INPUT_LOW, 0U};
    const drv8874_input_command_t high = {DRV8874_INPUT_HIGH, 0U};
    bool pending = false;
    cfg.exti_fault_guard = true;
    cfg.fault.port = GPIOA;
    mock_gpioa = (GPIO_TypeDef){.IDR = 8U};
    mock_exti = (EXTI_TypeDef){.FTSR1 = 8U, .IMR1 = 8U};
    assert(drv8874_stm32g0_port_init(&adapter, &cfg, &port) == DRV8874_RESULT_OK);
    assert((port.capabilities & DRV8874_CAP_FAULT_GUARD) != 0U);
    assert(port.set_sleep(port.context, false) == DRV8874_PORT_INHIBITED);
    assert(port.rearm(port.context) == DRV8874_PORT_OK);
    assert(port.set_sleep(port.context, false) == DRV8874_PORT_OK);
    mock_exti.FPR1 = 8U;
    assert(drv8874_stm32g0_fault_irq(&adapter));
    assert(gpio.BSRR == (4U << 16U) && adapter.guard_inhibited);
    assert(mock_exti.FPR1 == 8U);
    mock_exti.FPR1 = 0U;
    assert(port.take_fault(port.context, &pending) == DRV8874_PORT_OK && pending);
    assert(port.take_fault(port.context, &pending) == DRV8874_PORT_OK && !pending);
    assert(port.apply_inputs(port.context, &high, &low) == DRV8874_PORT_INHIBITED);
    assert(port.apply_inputs(port.context, &low, &low) == DRV8874_PORT_OK);
    assert(port.set_sleep(port.context, true) == DRV8874_PORT_OK);
    mock_gpioa.IDR = 0U;
    assert(port.rearm(port.context) == DRV8874_PORT_INHIBITED);
    mock_gpioa.IDR = 8U;
    mock_primask = 1U;
    assert(port.rearm(port.context) == DRV8874_PORT_OK);
    assert(mock_primask == 1U);
    mock_primask = 0U;
}

/* Refuse missing falling trigger or wrong EXTI mux. */
static void test_exti_binding(void)
{
    drv8874_stm32g0_config_t cfg = fixture(TIM3);
    drv8874_stm32g0_adapter_t adapter = {0};
    drv8874_port_t port = {0};
    cfg.exti_fault_guard = true;
    cfg.fault.port = GPIOB;
    mock_exti = (EXTI_TypeDef){.IMR1 = 8U};
    assert(drv8874_stm32g0_port_init(&adapter, &cfg, &port) == DRV8874_RESULT_INVALID_ARGUMENT);
    mock_exti.FTSR1 = 8U;
    assert(drv8874_stm32g0_port_init(&adapter, &cfg, &port) == DRV8874_RESULT_INVALID_ARGUMENT);
}

/* Forced update is a timer-wide operation: shared/external bindings are rejected. */
static void test_exclusive_timer(void)
{
    drv8874_stm32g0_config_t cfg = fixture(TIM3);
    drv8874_stm32g0_adapter_t adapter = {0};
    drv8874_port_t port = {0};
    cfg.inputs[0].resource.pwm.runtime_policy = DRV8874_STM32G0_PWM_RUNTIME_EXTERNAL;
    assert(drv8874_stm32g0_port_init(&adapter, &cfg, &port) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg = fixture(TIM3);
    TIM3->CCER = TIM_CCER_CC2E;
    assert(drv8874_stm32g0_port_init(&adapter, &cfg, &port) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg = fixture(TIM3);
    TIM3->DIER = 1U;
    assert(drv8874_stm32g0_port_init(&adapter, &cfg, &port) == DRV8874_RESULT_INVALID_ARGUMENT);
    assert(gpio.BSRR == 0U && port.apply_inputs == NULL);
}

/* Deliberate violation of the immutable-binding contract exercises defensive error propagation. */
static void test_invalid_runtime_channel(void)
{
    drv8874_stm32g0_config_t cfg = fixture(TIM3);
    drv8874_stm32g0_adapter_t adapter = {0};
    drv8874_port_t port = {0};
    assert(drv8874_stm32g0_port_init(&adapter, &cfg, &port) == DRV8874_RESULT_OK);
    cfg.inputs[0].resource.pwm.channel = DRV8874_STM32G0_TIM_CHANNEL_COUNT;
    assert(port.set_sleep(port.context, false) == DRV8874_PORT_ERROR);
    assert(gpio.BSRR == (4U << 16U));
    assert(port.set_sleep(port.context, true) == DRV8874_PORT_ERROR);
    assert(gpio.BSRR == (4U << 16U));
}

int main(void)
{
    test_binding();
    test_gate(TIM1);
    test_gate(TIM3);
    test_gate(TIM16);
    test_gate(TIM17);
    test_rejection();
    test_pair();
    test_exti_guard();
    test_exti_binding();
    test_exclusive_timer();
    test_invalid_runtime_channel();
    puts("PASS: STM32 register checks (11 groups)");
    return 0;
}
