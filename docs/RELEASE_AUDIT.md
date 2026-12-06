# Release candidate audit — stabilization pass 1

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
