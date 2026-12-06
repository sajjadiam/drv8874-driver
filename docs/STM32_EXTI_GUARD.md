# STM32G030 EXTI guard

Reference: ST RM0454 EXTI chapter, falling pending register FPR1 (W1C), EXTICR GPIO selection, and ARM Cortex-M0+ PRIMASK.

Board configures the fault pin as input, matching EXTI mux, falling trigger only, IMR1 and NVIC. Sleep output is held low before binding. Dispatch drv8874_stm32g0_fault_irq before any HAL handler clears the same line. Do not clear other shared IRQ sources in this driver. Configuration and IRQ ownership must remain stable.

Opt in with exti_fault_guard. The adapter starts inhibited; after core initialization explicitly clear the latch while sleeping before wake. The ISR asserts nSLEEP using BSRR and publishes a sticky coalesced mailbox. Owner operations check FPR1 and live nFAULT before and after writes, preserve PRIMASK, and never rearm with a pending edge or low fault. Core runs only in owner context. The handler does not manipulate PWM registers.

This is software-only inhibition with nonzero latency. An edge during a masked register transaction may briefly coexist with an output write before post-check/ISR disables it. It is not asynchronous electrical dominance. Do not enable this mode where such latency is unacceptable; independently gate the hardware and qualify the complete system. Measure worst-case IRQ masking, higher-priority interrupts, GPIO propagation and DRV8874 sleep delay. CBC nFAULT remains ambiguous. Mock tests do not emulate IRQ preemption, W1C hardware, GPIO propagation or shadow timing. Target and physical verification remain distinct.

API 8.0 changes adapter layout; rebuild all consumers.
