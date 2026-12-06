# DRV8874 C11 Driver Library

[![Standard](https://img.shields.io/badge/C-C11-blue)](https://www.open-std.org/jtc1/sc22/wg14/www/docs/n1570.pdf)

Portable embedded C driver for the Texas Instruments DRV8874 single H-bridge motor driver.

**Status: development baseline (core API 10.1). Not a validated release.**

The project targets all three DRV8874 hardware control modes with an MCU-independent, non-blocking core and separate platform adapters.

## Device overview

| Feature | DRV8874 |
| --- | --- |
| Operating supply | 4.5–37 V |
| Peak output current | 6 A (not a continuous-current rating) |
| Control modes | PH/EN, PWM, independent half-bridge |
| Current feedback | IPROPI |
| Current regulation | Hardware current regulation using VREF and RIPROPI |
| Power and fault signals | nSLEEP, nFAULT |

The PMODE and IMODE hardware configuration must match the selected control mode and current-regulation configuration. Internal current regulation is disabled in independent half-bridge mode. Consult the datasheet for wiring, timing, truth tables, thermal constraints and protection behavior.

## Baseline capabilities

- Caller-owned driver instances and callback-based hardware access.
- Non-blocking wake and recovery scheduling with wrapping microsecond timestamps.
- PH/EN, PWM and independent half-bridge command paths.
- Normalized integer PWM duty (0–10000), capability validation and direction-change guards.
- Sleep control, fault sampling, manual fault-latch recovery, events and diagnostics.
- Optional platform-provided current measurement in milliamps.
- STM32G030 register-level adapter with GPIO/PWM endpoint configuration and timer ownership policies.
- Standalone host unit-test source with a fake hardware port.

The baseline was imported from an existing internal driver implementation; the source organization and documentation now follow the DRV8701 library conventions followed by documented functional and verification increments. Some policies and comments reflect that implementation's original integration constraints. Hardware current regulation is not implemented by software PWM, and the optional current-read callback is not a complete IPROPI acquisition or calibration implementation.

## Repository layout

```text
src/
  drv8874.h
  drv8874_config.h
  drv8874_port.h
  drv8874.c
ports/stm32/
  drv8874_stm32g0.h
  drv8874_stm32g0.c
tests/unit/
  test_drv8874_core.c
docs/
  CODING_GUIDELINES.md
README.md
```

The core headers and implementation reside together in `src/`. See [coding guidelines](docs/CODING_GUIDELINES.md).

## Host C11 checks

Run the same strict-warning and undefined-behavior checks used by GitHub Actions:

```sh
CC=gcc bash tests/run_host_tests.sh
CC=clang bash tests/run_host_tests.sh
```

Each named scenario is executed in a fresh process. Core headers are also compiled independently. See [coding review](docs/CODE_REVIEW.md) for baseline exceptions.

## Host test build

A proposed standalone GCC command, from the repository root:

```sh
gcc -std=c11 -Wall -Wextra -Werror -Wpedantic -Isrc \
    src/drv8874.c src/drv8874_ipropi.c tests/unit/test_drv8874_core.c -o test_drv8874_core
./test_drv8874_core --list
for scenario in $(./test_drv8874_core --list); do
    ./test_drv8874_core "$scenario" || exit 1
done
```

The STM32 adapter requires matching STM32G030 CMSIS device headers and board peripheral configuration; it is not included in the host build. Use the test program's listed scenario names to execute individual tests. The workflow reports actual host build and test results. Hardware validation and the STM32 target build remain separate.

## Development roadmap

- [ ] Rebuild and run all imported host tests in this repository.
- [ ] Add a reproducible build and CI.
- [ ] Audit every command and transition against the TI truth tables and timing limits.
- [ ] Separate generic device behavior from original application-specific fault policy.
- [ ] Validate IPROPI acquisition, current calibration and current-regulation configuration.
- [ ] Validate PWM endpoints, transitions, safe startup and fault recovery on target hardware.
- [ ] Add portable examples and integration documentation.
- [ ] Publish a versioned release after verification.

## Integration and safety

The core assumes serialized application-context access and bounded, non-reentrant callbacks. The application owns motion authorization, mechanical safety, and system-level fault handling. A software state or accepted command does not prove physical output state or mechanical standstill.

No target build, hardware verification, safety certification or production-readiness claim is made for this repository baseline.

## References

- [TI DRV8874 product page](https://www.ti.com/product/DRV8874)
- [TI DRV8874 datasheet](https://www.ti.com/lit/ds/symlink/drv8874.pdf)
- [TI DRV8874EVM](https://www.ti.com/tool/DRV8874EVM)

## License

A project license has not yet been selected. Public repository visibility does not grant an open-source license.

This independent project is not affiliated with or endorsed by Texas Instruments.

## API 3.0 lifecycle migration

`drv8874_wake(driver, now_us)` now accepts a request without immediately releasing nSLEEP. Service the exposed deadline (at least 1000 us later), then service again with a fresh timestamp to anchor the high guard after the release callback. Continue servicing until `DRV8874_EVENT_WAKE_COMPLETED`. A wake request therefore has two guards plus owner scheduling latency. `wake_delay_us` must be at least 1000 us on ports with sleep control. With manual monitoring, the wake-completion sample must be healthy. `drv8874_clear_fault_latch()` samples nFAULT anew when available. Boards that omit nSLEEP cannot call sleep successfully. Existing public signatures are unchanged; enum count and lifecycle semantics changed, so rebuild all consumers. See [A01–A03 implementation notes](docs/LIFECYCLE_HARDENING.md).

## API 4.0 fault guard

Optional `DRV8874_CAP_FAULT_GUARD` ports own a sticky assertion mailbox and dominant output gate. See [fault guard contract](docs/FAULT_GUARD.md). Existing STM32G0 adapter remains polling-only; guarded hardware is not yet qualified. Command output errors latch and request safe action; snapshot `output_uncertain` and `DRV8874_EVENT_INHIBIT_ERROR` report failed safe transactions. Rebuild consumers for the new port/instance layout.

## API 5.0 IMODE and recovery

Declare the physical strap in `config.imode` (`DRV8874_IMODE_GND`, `_20K`, `_62K`, `_HIZ`); unspecified is rejected. `drv8874_get_imode_info()` reports configured behavior. CBC directional full duty is unsupported; manual nFAULT monitoring is conservative because CBC chopping and faults share the signal. Latched-off recovery now starts a timed sleep reset without requiring an initially healthy nFAULT; success retains the software latch, and a separate ACK and wake remain necessary. See [IMODE and recovery](docs/IMODE_RECOVERY.md). Hardware behavior and guarded STM32 capture remain unverified.

## API 6.0 PWM modulation

PWM mode defaults to drive/coast. Select `config.pwm_mode = DRV8874_PWM_DRIVE_BRAKE` only on a port advertising `DRV8874_CAP_PWM_PAIR`. PH/EN inherently uses brake decay. Logical duty is not the physical duty of the complemented input. Zero requires explicit brake/coast. STM32G0 has an opt-in coherent common-timer pair path and rejects sub-tick intermediate pulses before writes. See [PWM modulation](docs/PWM_MODULATION.md) for timer ownership and validation limits. Rebuild consumers; configuration and port contract have changed.

## API 7.0 current measurement

The optional `DRV8874_CAP_IPROPI_RAW` provider publishes timestamped, coherent ADC records. `drv8874_read_ipropi()` validates the path, age, settling and saturation, then converts to milliamps using board calibration. Compile `src/drv8874_ipropi.c` with the core. Legacy `drv8874_read_current_ma()` remains available with provider-defined quality. See [IPROPI measurement](docs/IPROPI_MEASUREMENT.md). The STM32 adapter forwards an acquisition callback; it does not configure ADC/DMA or establish physical sampling validity. Rebuild consumers for the new port/adapter layout.

## API 7.1 board preflight

Optional `drv8874_validate_board()` and `drv8874_init_checked()` validate a declared hardware envelope before accessing the port. They do not measure actual straps, supply, clock or analog voltages. See [board configuration](docs/BOARD_CONFIGURATION.md).

## STM32G030 verification

Run `CC=gcc bash tests/run_stm32_tests.sh` or use Clang. The STM32G030 checks workflow compiles the actual adapter against register mocks and separately cross-compiles all driver translation units against pinned official CMSIS headers for Cortex-M0+. See [STM32 verification](docs/STM32_VERIFICATION.md). These checks do not qualify physical outputs or provide EXTI fault capture.

## Optional STM32 EXTI guard

Enable `exti_fault_guard` only after configuring the dedicated falling-edge EXTI line and board IRQ dispatch. Start with nSLEEP low; explicit latch clear is required before first wake. See [EXTI guard](docs/STM32_EXTI_GUARD.md). This is bounded-latency software inhibition, not asynchronous hardware protection. Rebuild consumers for the adapter layout change.

## Stabilization / release gate

Guarded startup requires explicit ACK before the core accepts wake, even when init returns OK. The initialization transaction requests inhibit first. See [release audit](docs/RELEASE_AUDIT.md). Release remains blocked pending verification and hardware integration evidence. No safety certification is claimed.

## API 9.0 stabilization

Guarded fault counts are coalesced per successful ACK epoch, not physical pulse counts. Qualified IPROPI reads check guard evidence before acquisition, after successful acquisition and before publication; an event may still occur immediately after the final check. Initialization diagnostics expose sticky `init_output_uncertain`. STM32 PWM requires whole-timer exclusive ownership; the former EXTERNAL runtime policy is rejected. Rebuild consumers for the new instance/diagnostic fields and migrate timer bindings. See [release audit](docs/RELEASE_AUDIT.md). No release tag or hardware qualification.

## Integration and release evidence

See [STM32G030 PH/EN example](examples/stm32g030_ph_en/README.md) for explicit startup, ACK, wake, owner service and manual recovery. The example uses board-supplied descriptors and does not configure or assume actual pins. [Resource and stack analysis](docs/RESOURCE_ANALYSIS.md) records measured API 9.0 target resources and conditional source-call-path estimates. Release remains blocked on hardware evidence and license selection.

## Hardware validation

[Hardware validation protocol](docs/HARDWARE_VALIDATION.md) and [results template](docs/HIL_RESULTS_TEMPLATE.csv) define real-board test prerequisites, acceptance and evidence. No physical tests have been executed. All software workflows passed on ce15795708aa7489d1f72f2a694f0d800e04b34a (65 core scenarios and 12 register/integration groups per compiler, ARM object compile and GCC analyzer).

Optional board-qualified wake observation: see [RC10 policy](docs/WAKE_OBSERVATION.md). Strict default unchanged. Rebuild consumers for changed port/adapter layouts.

For a qualified full-bridge design, the [PH/EN integration example](examples/stm32g030_ph_en/README.md) recommends explicitly enabling startup observation. Generic zero-initialized bindings remain strict. API 10.1 adds end-to-end test coverage, not a change to the executable startup policy.
