# DRV8874 C11 Coding and Documentation Guidelines

Adapted from [DRV8701_lib — CODING_GUIDELINES.md](https://github.com/sajjadiam/DRV8701_lib/blob/775890200f39c6e2e252e9f33f4f86b8ce29d312/docs/CODING_GUIDELINES.md). These are the target conventions for new and revised code, not a declaration that all imported baseline code already complies.

## Language and portability

- ISO C11; fixed-width integers, explicit units, no heap allocation or blocking waits.
- Core independent of MCU, HAL, RTOS and scheduler. Caller-owned instances; no hidden mutable singleton.
- Use GCC/Clang with `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion`, and warnings as errors where supported. Document any necessary suppressions.
- Preserve explicit error results, bounded work and wrap-safe unsigned timestamp arithmetic.

## Naming and formatting

| Kind | Convention |
| --- | --- |
| Public function | `drv8874_<operation>()` |
| Private core function | `static drv8874_<operation>()` |
| Type | `drv8874_<name>_t` (existing callback typedef names retained for compatibility) |
| Enum / macro | `DRV8874_<NAME>` |
| Field / local | `snake_case`, include units where applicable |
| Header guard | `DRV8874_<FILE>_H` (main header: `DRV8874_H`) |

- Four spaces, no tabs or trailing whitespace; final newline.
- Prefer signatures within 100 columns; otherwise one parameter per line. At most four parameters.
- Function opening brace on a separate line; control-flow braces on the same line.
- Prefer early returns and at most three nesting levels. Aim for fewer than 40 logical lines; review functions exceeding 60 lines.
- Do not refactor long functions solely for formatting when doing so would change a safety-sensitive baseline.

## Documentation and organization

- Doxygen above public types, macros, functions and callback declarations in headers; document units, ranges, state preconditions, errors, side effects and execution context.
- One concise purpose comment above each static function. Avoid duplicating public API documentation in source files.
- Public APIs in the core source use stable numbered separators matching the public header order:

```c
/* =========================================================================
 * API 01: drv8874_init
 * ========================================================================= */
```

- Place private constants and shared helpers before the APIs; place new API-specific helpers near their API when practical.
- All portable source and headers in flat `src/`: `drv8874.c`, `drv8874.h`, `drv8874_config.h`, `drv8874_port.h`.
- MCU adapters in `ports/<platform>/`, tests and fixtures in `tests/`, examples in `examples/`, documentation in `docs/`.
- Headers must be independently includable; do not expose MCU-specific types through the core.

## Device and execution contracts

- Keep PH/EN, PWM and independent half-bridge commands distinct; do not silently substitute sleep, brake or coast.
- The imported core uses serialized application-context access and explicitly sampled faults. It does not implement the DRV8701 library's ISR inhibit or critical-section protocol; do not assume those features exist.
- Preserve manual recovery and no automatic restart after an observed latched fault.
- Distinguish commanded outputs, observed fault levels and measured current. IPROPI acquisition/calibration and electrical timing require board-specific verification.
- Cite the applicable DRV8874 datasheet section for new hardware-dependent claims.

## Verification

- Behavioral changes require corresponding tests. Cover modes, PWM boundaries, invalid arguments, fault/recovery, port failures, timing wraparound and independent instances.
- Compile and run host tests separately from STM32 target and hardware validation.
- Formatting-only commits must preserve public signatures, constants, data layouts, state transitions and hardware operation ordering. Document deviations rather than silently introducing behavioral changes.
- The imported baseline still requires strict-warning builds, long-function review, datasheet audit and target validation.

## References

- [TI DRV8874 datasheet](https://www.ti.com/lit/ds/symlink/drv8874.pdf)
- [ISO C11 committee draft N1570](https://www.open-std.org/jtc1/sc22/wg14/www/docs/n1570.pdf)
- [Doxygen documentation blocks](https://www.doxygen.nl/manual/docblocks.html)
