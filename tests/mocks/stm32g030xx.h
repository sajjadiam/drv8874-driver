/* Minimal register model for host-only tests; not a CMSIS replacement. */
#ifndef STM32G030XX_H
#define STM32G030XX_H
#include <stdint.h>
typedef struct {
    volatile uint32_t IDR, BSRR;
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
#endif
