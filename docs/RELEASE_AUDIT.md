# Release candidate audit — API 10.1 status and historical passes

## Current disposition — 2026-12-06

Exact tested source revision `6304c1d1da5d4a44a26e3ebf1a0b9c72335456e2`: [Host CI](https://github.com/sajjadiam/drv8874-driver/actions/runs/47654543015) 65/65 per compiler; [STM32 CI](https://github.com/sajjadiam/drv8874-driver/actions/runs/47654543024) 17/17 groups per compiler and successful ARM object compilation; [GCC analyzer](https://github.com/sajjadiam/drv8874-driver/actions/runs/47654543125) PASS. Six jobs successful, 164 scenario/group executions. RC01 and RC03–RC06 software regression evidence verified; RC10 software policy and end-to-end tests verified. RC02 and RC07–RC10 physical qualification remain open. H01–H12 NOT_RUN. Linked target image and worst-case stack not validated. License not selected. No release or hardware qualification issued. See [current README](../README.md) for the consolidated acceptance matrix. Historical sections below retain their original revision context.

## Stabilization pass 1

Baseline 9c2306934402ed914fd5fccd91c3bf6145514776. Host run 47643791190: 60 scenarios on each compiler. STM32 run 47643791241: nine register groups per compiler, ARM object compile success. ARM GCC 14.2.1 -Os text sizes 4755/428/2944 bytes (8127 total), zero object data/bss. Not final linked flash or runtime RAM.

## API review and disposition

Reviewed lifecycle init/wake/service/sleep; commands drive/brake/coast/set_half_bridge; fault poll/request_recovery/clear_fault_latch; measurements read_current_ma/read_ipropi; snapshot/events/schedule/diagnostics/capabilities/IMODE getters and reset; board validate/init_checked. This is a first static contract review, not exhaustive path proof.

| Finding | Disposition |
| --- | --- |
| RC01 guarded startup ACK mismatch | Correct core latch and initial inhibit transaction; two regressions. |
| RC02 EXTI software gate latency | Open: guard capability must not be interpreted as asynchronous electrical dominance. Edge during masked writes can coexist with a transient command. Measure and qualify board or add independent gate. |
| RC03 fault receipt count | Open: mailbox plus live level can count one assertion twice; define coalesced diagnostic semantics. |
| RC04 current sample after pending edge | Open: raw provider owns invalidation; core read does not consume guard mailbox. No safety authorization from current samples. |
| RC05 initial fallback failure | Open: failed initialization does not publish instance; physical output may be uncertain. Application must independently inhibit and diagnose. |
| RC06 PWM shared external timer | Open: forced UG may affect unrelated channels/timebase; tighten ownership contract and test. |
| RC07 recovery while asleep | Open: nFAULT low in sleep can block recovery; bench characterization required. |
| RC08 timer/EXTI physical behavior | Open: mock lacks shadow, W1C and real IRQ preemption. |
| RC09 board declaration | Open: no physical readback, thermal/current tolerance and actual clocks require qualification. |

No release tag issued. New CI adds GCC analyzer and target ABI symbol sizes plus compiler per-function stack reports. Stack frames alone are not worst-case stack: call graph, indirect callbacks, library helpers and interrupt nesting must be accounted for. Static analysis is not proof of freedom from defects.

Release gate: pass exact revision host/target/analyzer; review and disposition open issues; provide integration example and board bench protocol; establish license with owner; qualify actual hardware before claiming deployment readiness. No physical testing performed.

## Stabilization pass 2

Baseline a74aa94e6b7a6e549a8b1d35c583d1f4357eb396. Host run 47644654261: 62 scenarios per compiler. STM32 run 47644654281: nine groups per compiler and successful ARM compile. Static analyzer run 47644654418 FAILED on possible NULL compare_register dereference. The revised runtime gate checks the pointer and propagates an error without releasing nSLEEP. No analyzer warning is suppressed.

### Measured baseline resources (ARM GCC 14.2.1, -Os)

| Item | Bytes |
| --- | ---: |
| Core text | 4843 |
| IPROPI text | 428 |
| STM32 text | 2944 |
| Total text | 8215 |
| drv8874_t | 120 |
| drv8874_config_t | 56 |
| drv8874_port_t | 40 |
| adapter | 12 |
| adapter config | 72 |
| board descriptor | 48 |
| IPROPI calibration | 24 |
| IPROPI sample | 20 |

Largest reported stack frames: validate_board 104, ipropi_convert 80, adapter apply_inputs 64, adapter port_init 56, read_ipropi 48 bytes. Frames exclude transitive calls and interrupts. The above numbers are from 8.1, not the new revision.

### Disposition

- RC03: count at most one observed guarded assertion per explicit ACK epoch (including initial low indication); polling counts sampled rising assertion transitions. This deliberately coalesces distinct edges before ACK. Timestamp is first owner observation, not exact edge. Diagnostic reset does not reopen the epoch.
- RC04: qualified IPROPI checks pending guard evidence before provider, after successful provider and before publishing a locally converted sample. An edge after the final check remains possible; not a motion-authorization or safety API. Legacy current read is unchanged. Provider still owns physical sample validity.
- RC05: sticky init_output_uncertain survives failed retries; successful initialization clears it. Failed init remains unpublished; use independent board inhibit if uncertain. No claim of physical state.
- RC06: reject external PWM runtime policy; require entire timer ownership and reject enabled channels and DIER at binding. Board still owns trigger/clock exclusivity and immutable bindings. Defensive invalid-channel path returns error. No runtime enforcement of every external writer.

API 9.0 adds instance and diagnostic fields and changes external timer compatibility. Three new core scenarios (65 total), two adapter groups (11 total). All new CI results pending. RC02 and RC07–RC09 remain open; hardware qualification, integration example and license outstanding.

## Stabilization pass 3

API 9.0 revision 9547835093f5da665f2ae6517b0be22652416890 passed host run 47645751476 (65 scenarios per compiler), STM32 run 47645751447 (11 groups per compiler, ARM objects), and GCC analyzer run 47645751481. RC03–RC06 software regression evidence is now verified on that revision. See [resource analysis](RESOURCE_ANALYSIS.md) and [integration example](../examples/stm32g030_ph_en/README.md). The new example and integration mock are pending exact-revision CI. No release tag: RC02, RC07–RC09, linked-firmware stack validation and license remain open.

## Stabilization pass 4 — hardware validation plan

Revision ce15795708aa7489d1f72f2a694f0d800e04b34a: host 47647242237, STM32 47647242190, static analysis 47647242240 all passed (65 core scenarios and 12 register/integration groups per compiler). Added [hardware protocol](HARDWARE_VALIDATION.md) and [result template](HIL_RESULTS_TEMPLATE.csv). RC02, RC07–RC09 and linked stack remain open until applicable measurements and review. No physical testing or license selection; no release tag. API unchanged.

## Vendor evidence follow-up

[Datasheet test coverage](DATASHEET_TEST_COVERAGE.md) maps TI evidence to HIL and identifies RC10: startup nFAULT transient in Fig.28 can abort guarded wake. Open release blocker; source unchanged and physical reproduction pending. No HIL row marked PASS.

## RC10 software increment

Optional startup observation implemented; strict default retained. See [startup observation](WAKE_OBSERVATION.md). CI and physical qualification pending; RC10 remains a release blocker.

## RC10 integration follow-up

API 10.0 exact revision 5a81f910550c2a8099643806e97a1f558df5846d passed all three workflows (host 47650809404, STM32 47650809419, analyzer 47650809508). API 10.1 adds three end-to-end integration groups and recommends explicit board-qualified observation for full bridge; strict generic default unchanged. No production behavior/layout change. New CI pending; RC10 remains physically unqualified.
