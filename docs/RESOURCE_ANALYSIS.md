# Resource analysis — API 10.1 and historical 9.0 estimate

## Current measured resources (10.1)

Exact tested revision `6304c1d1da5d4a44a26e3ebf1a0b9c72335456e2`, [ARM CI](https://github.com/sajjadiam/drv8874-driver/actions/runs/47654543024), ARM GCC 14.2.1, Cortex-M0+, Thumb, -Os, freestanding, -fstack-usage. Text sizes: Core 5139, IPROPI 428, STM32 3380 B, total 8947 B; each object data/bss zero. Example compiled but excluded from library size sum. ABI sizes: Core 124, config 60, port 44, adapter 12, adapter config 72, board 48, IPROPI calibration 24, sample 20 B. Runtime instances 136 B; 208 B including stable adapter config (may reside in Flash). Embedded config and port must not be double-counted. Largest reported single frame: validate_board 104 B, IPROPI conversion 80 B, read_ipropi 72 B, apply_inputs 64 B. These are object-level measurements only. The older 9.0 call-path estimate below is not a bound for 10.1. Final linked target firmware, runtime helpers, callbacks and interrupt nesting must be assessed in H12 (NOT_RUN).

## Historical 9.0 measurements and estimate

Evidence: exact revision 9547835093f5da665f2ae6517b0be22652416890, [target CI](https://github.com/sajjadiam/drv8874-driver/actions/runs/47645751447), ARM GCC 14.2.1, Cortex-M0+, Thumb, -Os, freestanding, -fstack-usage. Text sizes core 4983, IPROPI 428, STM32 2976 bytes (8387 total), zero object data/bss. Not linked flash size.

ABI sizes: core 120, config 56, port 40, adapter 12, adapter config 72, board 48, IPROPI calibration 24, sample 20 bytes. A core/adapter instance pair needs 132 bytes; immutable adapter config can reside in flash. Do not double-count the config and port embedded in core.

## Conditional stack estimate

Matched all 62 reported static compiler frames to source functions, traversed direct source calls and resolved portable callbacks to both guarded and unguarded STM32 implementations. Summed frames along the largest source path, assigning zero to source functions without a separate reported frame (typically inlined or eliminated). This can overcount infeasible paths and undercount unresolved external/compiler-generated calls. Not a certified binary call graph or full worst-case stack.

| Entry | Largest estimated library-only path (B) |
| --- | ---: |
| init_checked | 224 |
| init | 192 |
| service | 280 |
| drive | 272 |
| read_ipropi | 312 |
| clear_fault_latch | 272 |
| STM32 fault_irq | 36 |
| STM32 port_init | 80 |

Example heavy path: read_ipropi (72) -> consume_fault (40) -> enter_output_fault (16) -> force_safe (40) -> apply_safe_action (16) -> guarded_apply (40) -> apply_inputs (64) -> prepare_input (no separate frame) -> endpoint_valid (24). Total 312 bytes. Nominal conversion path includes read_ipropi (72) + ipropi_convert (80) plus unmeasured runtime division helpers. IRQ path includes fault_irq (16) + guard_capture (20), excluding exception entry, dispatch wrapper, alignment and higher-priority interrupts.

For final linked firmware inspect disassembly/call graph and linker map, resolve indirect calls and libgcc/newlib helpers, account for application/provider frames, exception stacking (basic eight-register frame = 32 bytes, plus possible alignment), nested IRQs and separate MSP/PSP where applicable. Measure high-water mark with worst-case exercised faults and IRQ nesting; testing is supplementary, not a proof of maximum. No fixed production stack size is certified here. Example code was added after the measured revision.

References: [GCC developer options](https://gcc.gnu.org/onlinedocs/gcc/Developer-Options.html), [Arm Cortex-M0+ technical reference](https://developer.arm.com/documentation/ddi0484/latest/).
