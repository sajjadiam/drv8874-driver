/* Minimal register model for host-only tests; not a CMSIS replacement. */
#ifndef STM32G030XX_H
#define STM32G030XX_H
#include <stdint.h>
typedef struct {
    volatile uint32_t IDR, BSRR, ODR;
} GPIO_TypeDef;
typedef struct {
    volatile uint32_t CR1, DIER, SR, EGR, CCMR1, CCMR2, CCER, CNT, ARR;
    volatile uint32_t CCR1, CCR2, CCR3, CCR4, BDTR;
} TIM_TypeDef;
extern TIM_TypeDef mock_tim1, mock_tim3, mock_tim14, mock_tim16, mock_tim17;
#define TIM1 (&mock_tim1)
#define TIM3 (&mock_tim3)
#define TIM14 (&mock_tim14)
#define TIM16 (&mock_tim16)
#define TIM17 (&mock_tim17)
#define TIM_CR1_CEN UINT32_C(1)
#define TIM_CR1_UDIS UINT32_C(2)
#define TIM_CR1_OPM UINT32_C(8)
#define TIM_CR1_DIR UINT32_C(16)
#define TIM_CR1_CMS UINT32_C(96)
#define TIM_CCER_CC1E UINT32_C(1)
#define TIM_CCER_CC1P UINT32_C(2)
#define TIM_CCER_CC2E UINT32_C(16)
#define TIM_CCER_CC2P UINT32_C(32)
#define TIM_CCER_CC3E UINT32_C(256)
#define TIM_CCER_CC3P UINT32_C(512)
#define TIM_CCER_CC4E UINT32_C(4096)
#define TIM_CCER_CC4P UINT32_C(8192)
#define TIM_EGR_UG UINT32_C(1)
#define TIM_SR_UIF UINT32_C(1)
#define TIM_BDTR_MOE UINT32_C(32768)
typedef struct {
    volatile uint32_t FTSR1, RTSR1, IMR1, FPR1, EXTICR[4];
} EXTI_TypeDef;
extern EXTI_TypeDef mock_exti;
extern GPIO_TypeDef mock_gpioa, mock_gpiob, mock_gpioc, mock_gpiod, mock_gpiof;
extern uint32_t mock_primask;
#define EXTI (&mock_exti)
#define GPIOA (&mock_gpioa)
#define GPIOB (&mock_gpiob)
#define GPIOC (&mock_gpioc)
#define GPIOD (&mock_gpiod)
#define GPIOF (&mock_gpiof)
static inline uint32_t __get_PRIMASK(void) { return mock_primask; }
static inline void __disable_irq(void) { mock_primask = 1U; }
static inline void __set_PRIMASK(uint32_t value) { mock_primask = value; }
static inline void __DSB(void) {}
#endif
