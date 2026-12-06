# DRV8874 C11 Driver Library

[![C11](https://img.shields.io/badge/C-C11-blue)](https://www.open-std.org/jtc1/sc22/wg14/www/docs/n1570.pdf)
[![Host checks](https://github.com/sajjadiam/drv8874-driver/actions/workflows/host.yml/badge.svg)](https://github.com/sajjadiam/drv8874-driver/actions/workflows/host.yml)
[![STM32 checks](https://github.com/sajjadiam/drv8874-driver/actions/workflows/stm32.yml/badge.svg)](https://github.com/sajjadiam/drv8874-driver/actions/workflows/stm32.yml)
[![Static analysis](https://github.com/sajjadiam/drv8874-driver/actions/workflows/analysis.yml/badge.svg)](https://github.com/sajjadiam/drv8874-driver/actions/workflows/analysis.yml)

Portable embedded C11 driver for the Texas Instruments DRV8874 single H-bridge, with a non-blocking, MCU-independent core and a register-level STM32G030 adapter.

> **Current status — API 10.1 (2026-12-06): software-verified development baseline; hardware qualification pending.**
>
> All six CI jobs on the tested source revision passed. No physical board tests have been executed for this library baseline. All 12 final hardware/system verification groups are NOT_RUN. The project is not a hardware-validated release, a production-ready motor controller or a functional-safety component. Do not deploy it in an installed elevator or other hazardous machinery on the strength of CI alone. API 10.1 is an interface version, not a release tag or a certification.

## Verification status

Tested source revision: [`6304c1d1da5d4a44a26e3ebf1a0b9c72335456e2`](https://github.com/sajjadiam/drv8874-driver/commit/6304c1d1da5d4a44a26e3ebf1a0b9c72335456e2).

| Verification | Result | Exact-revision evidence |
| --- | --- | --- |
| Portable Core, GCC C11 + UBSan | PASS — 65/65 | [Host CI](https://github.com/sajjadiam/drv8874-driver/actions/runs/47654543015) |
| Portable Core, Clang C11 + UBSan | PASS — 65/65 | [Host CI](https://github.com/sajjadiam/drv8874-driver/actions/runs/47654543015) |
| Actual STM32 adapter + Core, GCC register mock | PASS — 17/17 groups | [STM32 CI](https://github.com/sajjadiam/drv8874-driver/actions/runs/47654543024) |
| Actual STM32 adapter + Core, Clang register mock | PASS — 17/17 groups | [STM32 CI](https://github.com/sajjadiam/drv8874-driver/actions/runs/47654543024) |
| ARM GCC Cortex-M0+, official pinned CMSIS headers | PASS — object compilation including example | [STM32 CI](https://github.com/sajjadiam/drv8874-driver/actions/runs/47654543024) |
| GCC 15.2 static analyzer (Core, IPROPI, adapter) | PASS | [Analysis CI](https://github.com/sajjadiam/drv8874-driver/actions/runs/47654543125) |
| Linked target firmware and worst-case stack | NOT_RUN | H12 |
| Real-board electrical, timing and fault behavior | NOT_RUN | H01–H11 |
| Release and license approval | PENDING | Owner decision |

82 named scenarios/groups per compiler; **164 successful scenario/group executions** across the two host compilers, not 164 independent test cases. The tests exercise the real Core and adapter C code, but the register mock does not reproduce timer shadow transfers, GPIO electrical behavior, W1C hardware, IRQ preemption or analog dynamics. Cross-compilation produces objects, not a linked board image. Static analysis and UBSan are not proofs of defect freedom. Subsequent documentation-only commits do not constitute fresh CI runs; use the pinned links above for evidence.

## Device and implemented capabilities

| Feature | Support / boundary |
| --- | --- |
| VM / output current | TI recommended 4.5–37 V; 6 A peak, not a continuous rating or OCP setting |
| PH/EN | Directional drive and brake; IN1 enable/PWM, IN2 direction |
| PWM | Drive-coast (default), optional drive-brake with coherent paired port |
| Independent half-bridge | Separate input commands; internal current regulation disabled; LOW is not Hi-Z |
| Duty | Integer 0–10000; directional drive requires nonzero duty, explicit brake/coast to stop |
| Lifecycle | Non-blocking sleep/wake/recovery, wrapping microsecond deadlines |
| Fault | Optional polling/manual latch; STM32 optional EXTI capture and software inhibit |
| IMODE | Explicit GND, 20 kOhm, 62 kOhm or Hi-Z strap; CBC full directional duty rejected |
| IPROPI | Optional timestamped ADC provider, fixed-point gain/offset conversion and validity checks |
| Board preflight | Declared PMODE/IMODE, VM, PWM, analog topology and nominal trip calculation |
| Architecture | Caller-owned storage, no dynamic allocation, serialized owner-context Core |

The maximum recommended input PWM frequency is 100 kHz. Actual frequency, usable pulse widths, logic levels, supply headroom, thermal/current limits and hardware straps are board responsibilities. Use [TI datasheet SLVSF66A Rev. A](https://www.ti.com/lit/ds/symlink/drv8874.pdf) as the device reference, including its operating conditions; typical values are not guaranteed bounds.

## Build and integrate

```text
src/
  drv8874.c / drv8874.h
  drv8874_config.h
  drv8874_port.h
  drv8874_ipropi.c / drv8874_ipropi.h
ports/stm32/
  drv8874_stm32g0.c / drv8874_stm32g0.h
  drv8874_stm32g0_pwm.h
examples/stm32g030_ph_en/
  motor_example.c / motor_example.h / README.md
tests/
  run_host_tests.sh / run_stm32_tests.sh
  unit/ / mocks/ / target/
docs/
  HARDWARE_VALIDATION.md
  HIL_RESULTS_TEMPLATE.csv
  DATASHEET_TEST_COVERAGE.md
  RELEASE_AUDIT.md
  RESOURCE_ANALYSIS.md
```

Run the reproducible host checks from the repository root (Bash, GCC/Clang with UBSan support):

```sh
CC=gcc bash tests/run_host_tests.sh
CC=clang bash tests/run_host_tests.sh
CC=gcc bash tests/run_stm32_tests.sh
CC=clang bash tests/run_stm32_tests.sh
```

For another MCU, compile both `src/drv8874.c` and `src/drv8874_ipropi.c` and implement the callbacks in `drv8874_port.h`. For STM32G030, also compile `ports/stm32/drv8874_stm32g0.c` with the actual device headers (never the host mock). CI uses pinned [ST CMSIS device v1.4.4](https://github.com/STMicroelectronics/cmsis-device-g0/tree/35e1201d4db3dbbd364b7decca957902f60bc5da) and [ARM CMSIS 5.9.0](https://github.com/ARM-software/CMSIS_5/tree/2b7495b8535bdcb306dac29b9ded4cfb679d7e5c). Rebuild all consumers against API 10.1; do not mix old binary layouts.

Start with the [PH/EN integration example](examples/stm32g030_ph_en/README.md). It is a compilable integration module, not a board firmware image. The application supplies the actual schematic-derived descriptors, peripheral setup, ADC, monotonic microsecond clock, IRQ routing and independent motion authorization.

1. Hold nSLEEP low electrically during reset and initialization. Configure actual GPIO/AF, PWM and nFAULT routing before binding. Keep adapter configuration immutable and alive.
2. Use `drv8874_init_checked()` with the correct board descriptor. This validates declared values, not physical hardware. Handle all errors; failed init may report `init_output_uncertain`.
3. With a guarded port, explicitly clear the fault latch while sleeping before the first wake. Request wake using `drv8874_wake(driver, now_us)`; ACCEPTED is not READY.
4. Call `drv8874_service()` with fresh timestamps, including after nSLEEP release. The low guard is at least 1000 us and the configured post-release wake guard is at least 1000 us; scheduling latency is additional. Wait for WAKE_COMPLETED and the correct awake state.
5. Issue a new drive request only with external motion permission. Use explicit brake/coast as supported before reversing. Handle every result, including UNSUPPORTED which may leave the previously accepted output active.
6. On fault/error revoke motion authorization and independently ensure the required safe state. Explicit recovery, successful ACK and fresh wake/drive requests are required; never implement automatic repeated ACK/restart.

## Important operational limits

- **Fault guard:** `exti_fault_guard` uses EXTI and PRIMASK-protected register operations. Inhibit via nSLEEP has nonzero latency; an edge during a masked operation can coexist with a transient output write. This is not asynchronous electrical dominance. Use a board-level independent inhibit where required, and qualify actual latency. The application must dispatch the dedicated falling-edge EXTI before any generic handler clears it.
- **Startup indication (RC10):** TI Figure 28 shows a low nFAULT transient during wake. Strict monitoring is the zero-initialized default and can reject such a wake. For a qualified full-bridge board that explicitly accepts ambiguous startup evidence, configure `exti_fault_guard = true` and `observe_wake_indications = true`. EXTI stays enabled, non-low input writes are blocked, and closure checks a fresh healthy nFAULT. Recovered indications generate WAKE_INDICATION; persistent low rejects wake. A genuine recovered fault cannot be distinguished from an expected startup pulse by nFAULT alone. This is not fault discrimination; PH/EN 00 brakes rather than isolates, and independent mode is excluded. Bound the owner service interval and independently prevent unsafe motion. Physical acceptance remains pending.
- **PWM/timers:** STM32 requires whole-timer exclusive ownership; the former EXTERNAL runtime policy is rejected. TIM1/3 support CH1–4, TIM14/16/17 CH1, subject to pin routing. Paired drive-brake requires two channels of one exclusive timer. Forced UG resets timer phase; do not use with shared timebases or other timer/IRQ/DMA/trigger consumers. Collapsed intermediate duty is rejected before writes; a one-tick pulse is not proof of effective switching.
- **Current regulation and measurement:** CBC chopping can assert nFAULT; the manual policy is conservative and may latch an ordinary CBC indication. Full directional duty is rejected in CBC. The IC handles internal current regulation; there is no software current-control loop. IPROPI estimates nonnegative low-side current, not signed motor current; coast/sleep cannot prove zero current. ADC/DMA setup, sampling aperture, actual conduction, calibration, clipping and freshness are board-owned. A fault after the last sample check is still possible.
- **Diagnostics and safe state:** guarded fault counts coalesce once per ACK epoch; they are not physical pulse counts. Check `output_uncertain`, `init_output_uncertain` and fault/inhibit events. A command or software state does not establish physical output state or mechanical standstill. Do not treat this library as a system-level safety interlock.

## Target resource measurements (API 10.1)

From the exact-revision [ARM CI log](https://github.com/sajjadiam/drv8874-driver/actions/runs/47654543024), ARM GCC 14.2.1, Cortex-M0+, Thumb, freestanding, `-Os`:

| Object | Text (B) | Data (B) | BSS (B) |
| --- | ---: | ---: | ---: |
| drv8874.o | 5139 | 0 | 0 |
| drv8874_ipropi.o | 428 | 0 | 0 |
| drv8874_stm32g0.o | 3380 | 0 | 0 |
| Total (library only) | 8947 | 0 | 0 |

| Target ABI structure | Size (B) |
| --- | ---: |
| drv8874_t | 124 |
| drv8874_stm32g0_adapter_t | 12 |
| drv8874_stm32g0_config_t | 72 |
| drv8874_config_t (embedded in core) | 60 |
| drv8874_port_t (embedded in config) | 44 |
| drv8874_board_t | 48 |
| IPROPI calibration / sample | 24 / 20 |

Core + adapter runtime instances = 136 B; with the stable adapter configuration = 208 B (configuration may reside in Flash). No double-counting embedded config/port. Largest reported single function frame = 104 B (`drv8874_validate_board`); conversion 80 B, `read_ipropi` 72 B, adapter input apply 64 B. These are not final linked Flash/RAM or maximum system stack requirements. The prior 9.0 call-path estimate is historical; recompute for linked firmware including runtime helpers, callbacks and interrupt nesting. See [resource analysis](docs/RESOURCE_ANALYSIS.md).

## Final hardware and system validation — outstanding

**No measurements are available. Every row below is NOT_RUN, not failed or passed.** The detailed [protocol](docs/HARDWARE_VALIDATION.md) defines equipment, preconditions, safe test conditions, acceptance, evidence and stop criteria. Record results in [HIL_RESULTS_TEMPLATE.csv](docs/HIL_RESULTS_TEMPLATE.csv). HIL here is a repeatable physical-board test protocol, not an automated rig.

| ID | Test | Required acceptance / evidence | Status |
| --- | --- | --- | --- |
| H01 | Power-up, reset and wiring | Correct straps/clock, nSLEEP low until authorization, no unintended drive; scope and schematic | NOT_RUN |
| H02 | ACK, wake timing and startup nFAULT (RC10) | Both guards met; no drive during wake; strict versus qualified observation, persistent low and actual Fig.28-like transient; nSLEEP/nFAULT/IN/OUT + API events | NOT_RUN |
| H03 | PH/EN, PWM and independent truth tables | Actual pin/output/current mapping correct for each applicable physical strap and load; no uncommanded direction | NOT_RUN |
| H04 | PWM duty and quantization | Frequency, CCR/duty, minimum useful pulse and boundary behavior within board limits; rejected request leaves prior command | NOT_RUN |
| H05 | Paired PWM transitions | No unintended opposite-direction state; measure UG phase reset and verify exclusive ownership | NOT_RUN |
| H06 | Operational EXTI pulse capture | All pulses at/above approved minimum captured between service calls; latch persists and no automatic restart | NOT_RUN |
| H07 | Fault latency and races | Worst allowed IRQ masking/service cadence and phase sweep; measured inhibit/disable/current-decay times plus uncertainty within approved limits; RC10 closure tested | NOT_RUN |
| H08 | Sleep/reset/manual recovery | Observe nFAULT in sleep and after wake; persistent indication blocks authorization; explicit recovery and ACK; no automatic drive | NOT_RUN |
| H09 | Supply undervoltage/recovery | Actual board brownout behavior, no unintended restart, VM/nFAULT/OUT traces | NOT_RUN |
| H10 | IPROPI and current regulation | Reference current, ADC aperture, gain/offset, clipping and invalid sample handling; trip/overshoot and error within approved limits | NOT_RUN |
| H11 | Thermal/electrical envelope | VM including regeneration, current peak/RMS, PCB temperature and load within approved design limits | NOT_RUN |
| H12 | Linked firmware resources/stack | Actual ELF/map, resolved call graph, runtime helpers and IRQ nesting; measured high-water plus approved margin within allocated stack | NOT_RUN |

Before energizing, approve the actual electrical, thermal, timing, current-decay, ADC and stack limits; use an isolated low-energy bench, rated instruments, a suitable load and an independent disconnect. No missing acceptance limit may count as PASS. Test applicable PMODE/IMODE combinations independently; NA requires an explicit excluded configuration and reason. Stop on unexpected energization, direction, current, voltage, heating or inhibit failure. Do not begin on an installed elevator.

### What TI already characterized

The [vendor evidence matrix](docs/DATASHEET_TEST_COVERAGE.md) maps all H01–H12 to TI specifications, typical waveforms and thermal simulations. Reuse device-level wake/sleep limits, truth tables, OCP/UVLO/TSD characteristics, MOSFET resistance, internal timing and mirror characteristics under the stated conditions. No need to re-characterize the semiconductor in ordinary HIL. Typical waveform examples (including Fig.28) do not guarantee a maximum transient duration, and thermal simulations do not qualify the actual PCB. Deliberate hard-short and forced-overtemperature tests are excluded from ordinary HIL; injected nFAULT verifies indication handling, not actual device protection. Vendor evidence does not convert an unexecuted board test into PASS.

## Release gate and known findings

| Finding | Current disposition |
| --- | --- |
| RC01 | Guarded startup ACK — software fix and regression verified |
| RC02 | Inhibit latency / independent electrical dominance — open, H06/H07 |
| RC03 | Fault accounting — software fix verified, coalesced semantics |
| RC04 | IPROPI guard checks — software fix verified, residual post-check race documented |
| RC05 | Initialization uncertainty — software fix verified |
| RC06 | Whole-timer ownership / NULL error propagation — software fix and analyzer verified |
| RC07 | nFAULT in sleep / recovery — open, H08/H09 |
| RC08 | Actual timer/EXTI behavior — open, H01–H07 |
| RC09 | Board electrical/thermal validation — open, H01/H10/H11 |
| RC10 | Startup nFAULT — optional software policy + end-to-end regressions verified; open physical H02/H07 |

Development and software stabilization are complete for the reviewed scope, not an exhaustive correctness proof. Remaining gates: applicable H01–H12 evidence and review, resolution of any discovered defects, owner-selected license, and an explicit release decision. No new release or hardware qualification is issued by this status update. No further features are planned in this baseline without a concrete requirement or test finding.

## Documentation

- [Lifecycle](docs/LIFECYCLE_HARDENING.md) · [Fault guard](docs/FAULT_GUARD.md) · [IMODE/recovery](docs/IMODE_RECOVERY.md)
- [PWM modulation](docs/PWM_MODULATION.md) · [IPROPI](docs/IPROPI_MEASUREMENT.md) · [Board configuration](docs/BOARD_CONFIGURATION.md)
- [STM32 verification](docs/STM32_VERIFICATION.md) · [EXTI guard](docs/STM32_EXTI_GUARD.md) · [Startup observation](docs/WAKE_OBSERVATION.md)
- [Release audit](docs/RELEASE_AUDIT.md) · [Resource analysis](docs/RESOURCE_ANALYSIS.md) · [Hardware validation](docs/HARDWARE_VALIDATION.md)
- [Coding guidelines](docs/CODING_GUIDELINES.md) · [Code review](docs/CODE_REVIEW.md) · [Datasheet audit](docs/DATASHEET_AUDIT.md)

Incremental audit documents describe their historical revisions; the current status table above supersedes old pending-CI or polling-only statements.

## References and license

[TI DRV8874 product](https://www.ti.com/product/DRV8874) · [Datasheet SLVSF66A Rev. A](https://www.ti.com/lit/ds/symlink/drv8874.pdf) · [DRV8874EVM](https://www.ti.com/tool/DRV8874EVM) · [ST RM0454](https://www.st.com/resource/en/reference_manual/rm0454-stm32g0x0-advanced-armbased-32bit-mcus-stmicroelectronics.pdf).

No project license has been selected; public visibility is not an open-source license. Obtain the owner's permission before reuse or distribution. This independent project is not affiliated with or endorsed by TI or ST.
