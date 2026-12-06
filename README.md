# DRV8874 Driver

Portable embedded C driver for the Texas Instruments DRV8874 single H-bridge motor driver.

**Status: imported development baseline (core API 2.0). Not a validated release.**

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

The source files are imported unchanged from an existing internal driver implementation. Some policies and comments reflect that implementation's original integration constraints. Hardware current regulation is not implemented by software PWM, and the optional current-read callback is not a complete IPROPI acquisition or calibration implementation.

## Repository layout

```text
include/
  drv8874.h
src/
  drv8874.c
ports/stm32g0/
  drv8874_stm32g0.h
  drv8874_stm32g0.c
tests/unit/
  test_drv8874_core.c
README.md
```

## Host test build

A proposed standalone GCC command, from the repository root:

```sh
gcc -std=c99 -Wall -Wextra -Werror -pedantic -Iinclude \
    src/drv8874.c tests/unit/test_drv8874_core.c -o test_drv8874_core
./test_drv8874_core --list
for scenario in $(./test_drv8874_core --list); do
    ./test_drv8874_core "$scenario" || exit 1
done
```

The STM32 adapter requires matching STM32G030 CMSIS device headers and board peripheral configuration; it is not included in the host build. Use the test program's listed scenario names to execute individual tests. The imported baseline has not been built or tested again in this repository.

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
