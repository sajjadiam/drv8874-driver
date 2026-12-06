# C11 style review

Reference: DRV8701_lib coding guidelines, revision 775890200f39c6e2e252e9f33f4f86b8ce29d312.

## Scope

Reviewed all 93 baseline function definitions across the core (33), STM32G0 adapter (25), and host tests (35), plus public header declarations and callback typedefs. No definition or declaration had more than four parameters. The line-count heuristic counts nonblank, non-comment lines excluding brace-only lines; declarations and multiline expressions are included. It is not a precise executable-statement count.

## Long-function review

| Function | Baseline counted lines | Disposition |
| --- | ---: | --- |
| drv8874_validate_config | 58 | Retain ordered validation and error precedence pending behavior audit. |
| drv8874_apply_safe_action | 46 | Retain the electrical safe-action sequence pending datasheet review. |
| drv8874_init | 52 | Retain initialization and fallback transaction pending behavior audit. |
| drv8874_service | 66 | Extract manual-recovery completion into a private helper. |
| drv8874_drive | 45 | Retain command validation and mapping pending truth-table audit. |
| drv8874_set_half_bridge | 47 | Retain command validation and mapping pending truth-table audit. |
| drv8874_stm32g0_validate_config | 61 | Extract GPIO signal-alias checks into a private helper. |
| test_config_validation_matrix | 44 | Retain a cohesive test matrix; no test cases removed. |

The two longest functions receive narrow mechanical extractions. Preserve public signatures, return precedence, fault-latch handling, callback order and test scenarios. No new hardware feature or policy is introduced. Remaining functions above the 40-line target are intentional review exceptions, not evidence of full compliance.

## Verification

- Host workflow: GCC and Clang, ISO C11, strict warnings with errors, UBSan fail-fast.
- Each standalone core header is compiled independently.
- All named scenarios are discovered and executed separately.
- A passing host workflow does not validate STM32 registers, physical signals, fault timing or motor behavior.
- No new claim of datasheet compliance or hardware qualification.
