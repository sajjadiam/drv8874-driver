# DRV8874 datasheet compliance audit — first pass

Reviewed baseline: 8886dbcd7e1c662b4a5d4faf5ae61bab1e95324d.
Reference: [TI SLVSF66A, Rev. A, December 2019](https://www.ti.com/lit/ds/symlink/drv8874.pdf), sections 6.5, 7.3.2–7.3.4 and 7.4.
Scope: core command encoding, timing, protection, current-sense contract and selected STM32 adapter behavior. Static review, not hardware qualification.

## Verification evidence

[Host CI run 47630637980](https://github.com/sajjadiam/drv8874-driver/actions/runs/47630637980) completed successfully. Both GCC and Clang job logs report 25 passing scenarios, strict C11 warnings and UBSan. No adapter target or hardware test is implied.

## Control modes

The core's static command mapping agrees with TI tables 2–5:

| PMODE | Mode | Forward | Reverse | Brake | Coast |
| --- | --- | --- | --- | --- | --- |
| Low | PH/EN (EN, PH) | 11 | 10 | 0X | Unsupported awake |
| High | PWM (IN1, IN2) | 10 | 01 | 11 | 00 |
| Hi-Z | Independent | Each output follows its input | — | Not a dedicated command | No per-output awake Hi-Z |

With nSLEEP low the outputs are disabled after the applicable transition. In PH/EN the core modulates EN for drive/brake; in PWM it modulates one input with the other low for drive/coast. PWM drive/brake is not yet implemented. Independent-mode high/low/PWM commands are present; low means actively driving the low-side switch, not disabling that output.

PMODE and IMODE are latched at activation. Current software mode is configuration metadata only; matching physical straps are an integration prerequisite.

## Findings and remediation

Priority P0 = fix before claiming safe general-purpose operation; P1 = functional coverage/contract gap; P2 = enhancement or verification.

| ID | Priority | Evidence and consequence | Required correction / acceptance test |
| --- | --- | --- | --- |
| A01 | P0 | drv8874_sleep calls apply_safe_action(SAFE_SLEEP), which dereferences set_sleep without checking capability. validate_config permits boards without this callback when other safe actions are selected. | Return UNSUPPORTED without output writes; test a valid no-sleep configuration. |
| A02 | P0 | wake_delay_us is checked only against the half-range, allowing zero or sub-1-ms delays. TI 6.5 specifies a 1-ms maximum turn-on and turn-off time. No sleep-entry deadline is tracked; immediate wake after sleep is possible. | Enforce wake guard and sleep-entry guard with monotonic time, including wraparound; test boundary times, callback failure and rapid sleep/wake. |
| A03 | P0 | service transitions WAKING to awake after the deadline without sampling nFAULT. clear_fault_latch checks cached fault_active only. | Sample when supported at authorization boundaries; fail closed on read errors and retain latch until explicit recovery. Test assertion during wake and stale healthy sample. |
| A04 | P0 | Fault observation relies on poll_fault. Short pulses can be lost; auto-retry OCP and other automatic recovery mechanisms may re-enable outputs before polling. A software latch alone is not a dominant inhibit. | Specify bounded fault capture/inhibit and port guarantees; test transient assertion and delayed owner service. Hardware protection remains essential. |
| A05 | P0 | apply_input_commands records a port error without guaranteed inhibition; partial hardware writes cannot be excluded by generic callback contract. apply_safe_action also allows a sleep failure followed by input writes. | Define fail-closed output error contract and independent inhibit where supported; inject partial application and failed inhibit. |
| A06 | P1 | IMODE is absent from configuration. CBC current chopping itself asserts nFAULT; current code treats every observed assertion as a latched fault. CBC also requires an input edge to resume after chopping, unlike fixed-off-time mode. | Model all four hardware strap choices and explicit conservative/compatible fault policy; do not infer OCP cause from nFAULT alone. Reject or document 100% duty for CBC regulation. |
| A07 | P1 | request_recovery requires nFAULT already released, but latched OCP can require a sleep reset. Existing fault action often asserts sleep; a complete reset/wake sequence with minimum guards is not explicitly represented. | Specify manual recovery by hardware mode, safe inputs, sleep/reset and wake guards, fresh fault check, no automatic drive. Verify on hardware. |
| A08 | P1 | PWM mode offers drive/coast only. | Add explicit drive/brake option, preserve existing default, test both directions and boundary duties. |
| A09 | P1 | read_current_ma simply forwards an optional provider, without freshness, validity, saturation or topology context. IPROPI senses qualifying low-side current, not signed winding current in all states. | Define sample validity and units; use board-calibrated scaling, ADC timing and clamp handling. Independent loads cannot be separately reconstructed from summed IPROPI alone. |
| A10 | P1 | PMODE/IMODE are not controllable or verifiable via the core. | Record board configuration and validate combinations; optional dynamic mode changes require explicit sleep-entry/re-latch sequencing and fitted circuitry. |
| A11 | P2 | STM32 adapter validates selected timer configuration and orders zero PWM before direction changes, but host CI does not compile or exercise this adapter. | Add CMSIS register mocks and target build; verify 0/100% duty, preload, timer sharing, output timing and nFAULT on hardware. |

## Hardware configuration implications

IMODE selections (TI Table 6):

| Strap | Chopping | OCP response |
| --- | --- | --- |
| GND | Fixed off-time | Auto retry |
| 20 kOhm | Cycle-by-cycle | Auto retry |
| 62 kOhm | Cycle-by-cycle | Latched off |
| Hi-Z | Fixed off-time | Latched off |

CBC also reports chopping on nFAULT. Independent half-bridge mode disables internal chopping regulation; a fault can disable only the affected half bridge for OCP. UVLO, CPUV and thermal protection are distinct but share the indication pin. Never assume nFAULT uniquely identifies a cause.

Nominal IPROPI mirror ratio for DRV8874 is 450 uA/A (TI 6.5); fixed off-time 25 us and sense delay 1.6 us are typical values, not guaranteed maximum timing limits. For a valid unsaturated sample, I_out = V_IPROPI / (R_IPROPI * A_IPROPI), with A_IPROPI expressed in A/A. Calibration, current path, ADC error and VREF clamp must be considered.

## Implementation order

1. A01–A03: safe API/capability handling and lifecycle timing; add failing regression tests first.
2. A04–A07: fault capture, safe output contract, IMODE-aware manual recovery.
3. A08–A10: modulation, current sense and board configuration.
4. A11: adapter and physical waveform verification.

This audit does not change driver source or claim that all findings are confirmed on physical hardware. Keep application motion authorization and mechanical safety outside the device driver.

## Implementation follow-up

A01–A03 changes are documented in [LIFECYCLE_HARDENING.md](LIFECYCLE_HARDENING.md). Source-level fixes and regression tests are implemented; verification is tracked by CI. A04–A11 remain open.

## A04/A05 portable increment

[Fault guard contract](FAULT_GUARD.md) implemented in core and fake port. A04/A05 are partially addressed: actual STM32 capture/gate and hardware verification remain open; legacy ports are best effort only. A06–A11 remain open.

## A06/A07 increment

[IMODE and recovery](IMODE_RECOVERY.md) implements explicit strap configuration, derived mode information, conservative CBC duty and fault handling, and timed latched-off sleep reset. Host verification is pending. Actual CBC fault discrimination, board recovery and PWM quantization remain open. A08–A11 remain open.

## A08 increment

[Modulation and quantization](PWM_MODULATION.md) adds drive/brake, logical duty mapping, an opt-in coherent STM32G0 paired update and host-tested pure compare calculation. Host CI for this increment and target waveform verification remain pending. A09–A11 remain open.

## A09 increment

[IPROPI measurement](IPROPI_MEASUREMENT.md) adds a pure fixed-point converter, calibrated direct ADC transfer, optional coherent raw record provider, freshness/path/clipping checks and seven regression scenarios. Host verification is pending. Actual ADC/PWM synchronization, current mirror calibration, clamp margins and analog validation remain board work. A10/A11 remain open.

## A10 increment

[Board configuration](BOARD_CONFIGURATION.md) adds declared strap, supply, PWM and analog topology preflight with nominal trip estimates. Physical qualification remains open; five additional host scenarios pending CI. A11 remains open.

## A11 verification increment

[STM32 verification](STM32_VERIFICATION.md) adds real adapter host register checks, pinned CMSIS cross-compilation and validation/gating corrections. CI results for this increment are pending. EXTI capture, physical dominant inhibit and waveform verification remain open.

## STM32 EXTI increment

Optional EXTI capture and software inhibition added; host register and target CI pending. Physical response latency and external hardware dominance remain unverified.
