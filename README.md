# DRV8847 Driver

Portable embedded C driver for the Texas Instruments DRV8847 dual H-bridge motor driver.

**Status: early development — documentation and design only.** No driver API, platform port, or hardware validation is available yet.

## Overview

The project aims to expose every supported DRV8847 control interface through a consistent, hardware-aware API without binding the core library to a particular microcontroller, vendor HAL, or RTOS.

The target applications are brushed DC motors, bipolar stepper motors, relays, and solenoids. Motor-control algorithms and board-specific electrical design remain separate from the device driver.

## Hardware overview

| Parameter | DRV8847 |
| --- | --- |
| Recommended motor supply | 2.7–18 V |
| Output topology | Two H-bridges or four half-bridges |
| Nominal RMS current at 25 °C | 1 A per H-bridge; 2 A with paralleled outputs and adequate thermal design |
| Internal current limiting | Sense-resistor-based, fixed 20 µs off-time |
| Control signals | IN1–IN4, MODE, TRQ, nSLEEP, nFAULT |

Current ratings are conditional on the PCB, package, supply and thermal limits. They are not guaranteed continuous ratings for every implementation.

## Planned interface coverage

| Interface | MODE | IN3 | Available drive commands |
| --- | --- | --- | --- |
| 4-pin | Low | Control input | Forward, reverse, coast, brake on each H-bridge |
| 2-pin | High | Low | Forward and reverse on each H-bridge |
| Parallel bridge | High | High | Forward, reverse, coast, brake; synchronized bridges |
| Independent bridge | Floating | Control input | Individual half-bridge high/low; paired outputs can drive, reverse or brake |

MODE and, where applicable, IN3 are treated as board-level configuration. TI discourages runtime manipulation of MODE because it is not latched. The driver must reject commands that the selected wiring cannot implement.

In the 2-pin interface, entering sleep is required to disable all output stages. This affects both bridges and is not an independent motor coast command. In independent mode, per-output Hi-Z is not a normal active-state command.

### Planned load support

| Load | Applicable interfaces |
| --- | --- |
| Single or dual brushed DC motor | 4-pin, 2-pin, independent (with mode-specific limitations) |
| Higher-current brushed DC motor | Parallel bridge with correctly wired outputs and sense network |
| Two synchronized DC motors | Parallel interface with separate loads |
| Bipolar stepper, full-step | 4-pin, 2-pin, independent |
| Bipolar stepper, half-step | 4-pin (coast or brake), independent (brake) |
| Relays and solenoids | Independent half-bridges, with appropriate load wiring and protection |

## Design goals

- Portable C99 core with explicit, fixed-width types and no dynamic allocation.
- Caller-owned device context; support multiple driver instances.
- Platform callbacks for GPIO, PWM and timing; support bare-metal and RTOS integration.
- Validate interface capabilities before touching outputs.
- Distinguish external PWM commands from the IC's internal current chopping; duty cycle is not a direct measurement of speed or current.
- Handle TRQ, sense-resistor configuration, sleep/wake timing, and fault reporting.
- Provide deterministic initialization, safe output transitions, and explicit error returns.
- Document concurrency and timing requirements; avoid hidden delays in timing-critical paths.

## Proposed architecture

```text
Application / motor-control policy
             |
    DRV8847 public API
             |
    Device core / mode logic
             |
    GPIO / PWM / time callbacks
             |
    MCU HAL or bare-metal port
```

Motion planning, acceleration profiles, speed/position feedback and mechanical limits are application responsibilities. Electrical protection, PCB layout, sense resistors, decoupling, regenerative energy handling and thermal design are board responsibilities.

## Proposed repository layout

```text
drv8847-driver/
├── include/       # Public API and configuration types
├── src/           # Device logic and interface implementations
├── ports/         # MCU-specific adapters
├── examples/      # Motor and actuator examples
├── tests/         # Host-side and hardware integration tests
├── docs/          # Design notes and hardware integration
├── CMakeLists.txt # Planned host build and test configuration
└── README.md
```

Only the initial documentation is provided at this stage; the layout above is a proposal, not a list of existing files.

## Fault and power management

The DRV8847 hardware variant exposes a shared active-low nFAULT signal. Firmware cannot reliably identify individual fault causes from this signal alone.

| Hardware condition | Planned software handling |
| --- | --- |
| Supply undervoltage (UVLO) | Report fault indication; prevent uncommanded restart |
| Overcurrent (OCP) | Account for device auto-retry and enforce application recovery policy |
| Open-load detection (OLD) | Report indication; do not assume outputs are disabled |
| Thermal shutdown (TSD) | Inhibit commanded motion until recovery is permitted |
| Sleep / wake | Enforce datasheet timing and account for startup fault indication |

The core must distinguish observed fault-pin state from application fault policy and must not imply diagnostic information unavailable from the hardware. Startup and fault recovery must be validated on the actual board.

## Development roadmap

- [ ] Define requirements and mode/capability matrix against the datasheet.
- [ ] Specify the public API, context, port contract and error model.
- [ ] Implement initialization, sleep/wake and fault-pin handling.
- [ ] Implement all four interface modes and valid state transitions.
- [ ] Add PWM control and torque/current-limit configuration.
- [ ] Add brushed DC, stepper, relay and solenoid examples.
- [ ] Add host unit tests, mocked GPIO/PWM/timing and CI.
- [ ] Validate waveforms, timing, current regulation and fault recovery on hardware.
- [ ] Publish integration documentation and a versioned release.

## Validation strategy

Host-side tests will cover input/output truth tables, invalid command rejection, initialization and transitions, PWM boundary values and fault policy. Hardware tests will verify actual pin waveforms, supply and load behavior, sleep/wake timing, current chopping and protection recovery. No safety certification or production-readiness claim is made.

## Device variants

The initial target is the GPIO-controlled DRV8847. DRV8847S (I2C register interface and additional diagnostics) and DRV88471 (fixed 4-pin configuration) are outside the initial implementation scope. They may be supported separately after the base device is validated.

## References

- [Texas Instruments DRV8847 datasheet, SLVSE65C, Rev. C (December 2023)](https://www.ti.com/lit/ds/symlink/drv8847.pdf) — Sections 6, 7.3, 7.4 and 8; Tables 7-2 through 7-6 and 7-12 through 7-14.
- [Texas Instruments DRV8847 product page](https://www.ti.com/product/DRV8847)

## License

A project license has not yet been selected. No open-source license is implied by public repository access.

This is an independent project and is not affiliated with or endorsed by Texas Instruments.
