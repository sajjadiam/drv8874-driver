# STM32G030 PH/EN integration example

This is a compilable driver integration module, not a standalone board firmware or a safety controller. The board supplies immutable hardware and board descriptors, timebase, IRQ routing and independent motion authorization. No automatic ACK, wake, drive or recovery. Use fixed-off-time IMODE (GND or Hi-Z), PMODE low. Compile motor_example.c with all three driver sources and the official CMSIS headers.

## Board prerequisites

Hold nSLEEP low electrically during reset and initialization. Set up IN1 as active-high PWM1 with preload, stopped exclusive timer, zero CCR, all outputs disabled, DIER zero, and correct pin AF. IN2 is a direction GPIO. Configure nFAULT open-drain pull-up, falling-only EXTI with correct mux and IRQ dispatch. Verify supply, current regulation, clock, and actual board descriptors. Keep descriptor storage alive. Provide a monotonic wrapping microsecond clock and bounded service latency. IRQ handler dispatches motor_example_fault_irq before any clearing of this EXTI line; service other shared sources separately.

## Recommended full-bridge wake configuration

For a board that has qualified the 00 input pair and independently prevents unsafe motion during startup, use the following fields in the immutable board-owned hardware descriptor:

```c
.exti_fault_guard = true,
.observe_wake_indications = true,
```

This is the recommended full-bridge integration path for the startup transient illustrated by TI Figure 28. It does not identify a fault cause. A genuine recovered transient may also be accepted; use strict observation-disabled configuration if every assertion must abort. Zero initialization does not silently opt into the relaxed policy. Independent half-bridge must not use it. PH/EN 00 is brake, not electrical isolation. Maintain an independent motion interlock and bounded owner service latency; if the scheduler stalls the observation interval can extend, but the port continues blocking non-low inputs. No physical qualification is implied.

## Owner sequence

1. Call motor_example_init; check result. FAULT_ACTIVE means initialized with a fault; all other errors require diagnosis, no drive. Do not zero a bound object to retry.
2. With explicit external authorization and verified conditions, call drv8874_clear_fault_latch on the core; require OK. Call drv8874_wake with fresh timestamp; require ACCEPTED.
3. Call motor_example_service regularly, with fresh timestamps even at the post-release anchor. Inspect schedule and snapshot. Wait for WAKE_COMPLETED and awake state, not just OK from service. Log WAKE_INDICATION separately as ambiguous startup evidence; never infer that it was necessarily CPUV or a harmless pulse. No motion is authorized by the driver.
4. Only on a new explicit motion request call drv8874_drive with validated direction/duty; handle every non-OK result, including UNSUPPORTED which can leave the prior command active.
5. On fault/error revoke motion authorization and use independently verified board stop; no repeated automatic ACK or wake. In FAULT, an explicit recovery request can be issued only after diagnosis; service until RECOVERY_SUCCEEDED, then verify SLEEPING and separately ACK. If persistent fault or uncertain outputs, do not proceed. Sleep and brake commands do not establish mechanical standstill.

The CI mock exercises startup, wake, drive and captured fault. Real pin timing, current sense, IRQ latency and physical stopping are unverified. For an elevator mechanism, independent system safety and motion interlocks are outside this module.

The integration tests exercise a recovered startup indication, strict rejection, persistent low and operational fault after successful wake. Results for this new test revision must be verified separately.
