# STM32G030 adapter verification — A11

References: [ST RM0454](https://www.st.com/resource/en/reference_manual/rm0454-stm32g0x0-advanced-armbased-32bit-mcus-stmicroelectronics.pdf), STM32G030 datasheet, [ST CMSIS device G0](https://github.com/STMicroelectronics/cmsis-device-g0), [ARM CMSIS_5](https://github.com/ARM-software/CMSIS_5).

## Corrections

- Restrict timer/channel bindings to TIM1/TIM3 channels 1–4 and TIM14/TIM16/TIM17 channel 1, subject to board pin routing.
- Reject non-output CCxS, one-pulse mode and disabled update events; preserve PWM1, preload and polarity checks.
- Handle MOE on TIM1, TIM16 and TIM17, including the disabled-at-bind requirement.
- Clear UIF using rc_w0 write semantics, rather than a status register read-modify-write.

## Verification levels

Host register tests compile the actual adapter using a small mock header. Seven groups check invalid bindings, runtime gate state on TIM1/3/16/17, fault level and clean rejection, and paired compare/update values. The mock does not emulate shadow registers, BSRR effects, timing, rc_w0 semantics or actual interrupt concurrency. No waveform or physical safety assertion follows from these tests.

The target job compiles three translation units for Cortex-M0+ with GCC, strict C11 warnings and official headers pinned to ST device v1.4.4 (35e1201d4db3dbbd364b7decca957902f60bc5da) and ARM CMSIS 5.9.0 (2b7495b8535bdcb306dac29b9ded4cfb679d7e5c). This is object compilation, not a linked board firmware image. CI results must be checked for the exact revision.

## Fault guard remaining work

The current adapter remains polling-only and does not advertise FAULT_GUARD. For an EXTI implementation, board integration must own the correct falling-edge line, IRQ routing and pending-bit handling; shared IRQs must not discard other sources. A sticky edge mailbox and output inhibit must win over any concurrent release or PWM write. An ISR-only design has bounded but nonzero latency and cannot guarantee asynchronous hardware dominance; critical sections and higher-priority interrupts extend response time. A board-level hardware gate or suitably routed timer break plus nSLEEP control may be needed. Break alone may not disable GPIO-driven bridge inputs. Do not claim the core guard contract until the chosen implementation and electrical disable are verified.

## Bench acceptance

With a nonhazardous load and current-limited supply, measure nSLEEP, IN1, IN2, nFAULT and current. Verify startup, shutdown, brake/coast, reversal transitions, PWM boundary and paired update behavior, clock/AF routing, and fault response latency including worst-case IRQ masking. Validate IPROPI aperture, clamp and calibration separately. No physical tests were performed in this increment.
