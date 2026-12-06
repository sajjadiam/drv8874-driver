# Vendor evidence review — DRV8874

Source: [TI SLVSF66A Rev. A, December 2019](https://www.ti.com/lit/ds/symlink/drv8874.pdf). Review of API 9.0 baseline f0a0e606cc14a04e987cb836b0b288f190af06b0. No physical tests performed.

Distinguish specified limits (under stated conditions), typical oscilloscope examples, thermal simulations and board/firmware-specific verification. Use the vendor evidence for intrinsic IC properties rather than duplicating semiconductor characterization. Do not mark any HIL row PASS from datasheet evidence alone.

| HIL | Vendor evidence | Remaining integration test |
| --- | --- | --- |
| H01 | Fig. 27–28, p.26: supply and sleep-release startup | Actual board power/reset sequencing, output safety and pin straps |
| H02 | §6.5 p.5, §7.4, Fig.28 | Software guard timing, authorization, startup nFAULT transient (RC10) |
| H03 | Tables 3–5 p.11; Figs.29,34–35 | Correct firmware encoding, actual wiring and safe load topology |
| H04 | §6.3, §6.5; Fig.29,31–32 | Actual timer clock, quantization and minimum usable pulse |
| H05 | Tables 3–5 | STM32 paired CCR/UG transitions; not covered by TI |
| H06/H07 | §7.3.4/Table 7; Fig.15 shows CBC indication | MCU edge capture, race, latency and independent electrical gate |
| H08 | §7.3.4/Table 7, §7.4.2 | Actual reset sequence, nFAULT during sleep, software ACK and no auto-restart |
| H09 | §6.5 p.6 UVLO thresholds; §7.3.4.1 | Board brownout and no automatic restart, not independent threshold characterization |
| H10 | §6.5, Fig.1, §6.6, Figs.30–32 | ADC calibration, sampling aperture and board trip/current overshoot |
| H11 | §6.4, §6.6, Figs.21–26 (thermal model), §9–10 | Actual PCB thermal/supply/load envelope |
| H12 | None | Linked firmware resource/stack evidence |

Intrinsic OCP, TSD, CPUV, internal dead time, on-resistance and propagation delay characterization is out of ordinary driver HIL. Typical values are not guaranteed bounds. The table specifies tWAKE <=1 ms with nSLEEP = 5 V and VM above UVLO; actual 3.3 V board wake remains an integration check. UVLO rising max 4.6 V, so a nominal 4.5 V cold start is not guaranteed by the recommended operating range alone. OCP trip min 6 A, typ 10 A with no listed max; not a 6 A current limit. Thermal curves 25–26 are explicitly simulated. No claim of safety qualification or independent protection testing.

## RC10 — startup nFAULT transient versus EXTI guard (release blocker)

TI Fig.28 (p.26) visibly shows a brief low nFAULT interval at nSLEEP rising before normal output activation. Fig.27 shows nFAULT activity during VM ramp. This is example evidence, not a guaranteed pulse duration or proof of its exact internal cause. In API 9.0, drv8874_stm32g0_guard_capture() inhibits on any falling pending flag or active level while armed. drv8874_stm32g0_guarded_sleep() checks before/after release; the IRQ also invokes capture. Core service consumes the captured edge before progressing WAKE_ANCHOR/WAKING. Thus a genuine startup indication matching Fig.28 can abort otherwise healthy wake and potentially repeat after explicit ACK. Existing integration mock keeps nFAULT high through wake, so it does not exercise this case.

Add regression with a Fig.28-like transient during release/early wake and persistent/new fault cases; characterize on actual board. Any revised startup policy must keep outputs in a verified non-energizing state (00 is not universally non-energizing in independent mode, see Fig.33), prevent motion authorization, distinguish startup diagnostics from normal-operation fault capture, check fresh nFAULT after the bounded wake guard, and fail closed for persistent/unexpected indication. Do not globally disable EXTI or silently discard arbitrary faults during wake. If the startup indication cannot be distinguished safely with available signals, retain conservative rejection and document incompatibility until board-level inhibit/qualification exists. No source fix is included in this review.

Fig.15 also confirms that CBC nFAULT may remain asserted beyond a drive interval if current remains above trip; a simple filter based only on requested PWM phase is not sufficient. Current conservative CBC policy is retained.
