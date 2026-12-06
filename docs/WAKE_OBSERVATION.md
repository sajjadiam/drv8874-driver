# RC10 startup observation (API 10.0)

TI SLVSF66A Figure 28 shows nFAULT activity during wake, without a guaranteed maximum duration or unique cause. Strict behavior remains default. An optional board-qualified startup observation policy records ambiguous assertions while both inputs are held low, blocks non-low writes, and closes observation only at the core wake deadline. Persistent low fails closed; normal guard resumes at closure. Cancellation transfers recorded evidence to the operational fault mailbox. Successful observed wake reports WAKE_INDICATION. EXTI is never globally disabled.

This is not fault discrimination: a real transient fault that recovers before closure can be accepted by this policy. Only use with full bridge, verified load topology, independently enforced safe motion conditions and board-specific qualification. Independent mode is rejected. PH/EN 00 brakes; it is not electrical isolation. Strict mode is required if any ambiguous indication must abort. The observation window depends on owner service cadence, so the system must bound service latency. Hardware qualification and exact revision CI remain open. No release tag.

Two new adapter regression groups cover recovered pulse, persistent low, cancellation and post-window fault. Existing strict integration remains unchanged. This changes port and adapter layouts; rebuild consumers.

## API 10.1 integration recommendation

Full-bridge example documentation recommends explicit board-qualified observation for the Fig.28 startup behavior. Zero-initialized generic bindings remain strict; no existing board is silently migrated to a less restrictive policy. New end-to-end mock groups exercise recovered startup edge (with event), strict abort and persistent low (no WAKE_COMPLETED), premature drive rejection, and strict operational capture after closure. No production logic changes in 10.1. Physical H02/H07 remain mandatory. API 10.0 CI succeeded on 5a81f910550c2a8099643806e97a1f558df5846d; API 10.1 CI subsequently passed; see the current evidence below.

## Current verification status (2026-12-06)

Exact API 10.1 source revision `6304c1d1da5d4a44a26e3ebf1a0b9c72335456e2` passed [Host CI](https://github.com/sajjadiam/drv8874-driver/actions/runs/47654543015) (65 scenarios per compiler), [STM32 CI](https://github.com/sajjadiam/drv8874-driver/actions/runs/47654543024) (17 groups per compiler and ARM object compilation), and [static analysis](https://github.com/sajjadiam/drv8874-driver/actions/runs/47654543125). All three new end-to-end groups are verified in the mock. H02/H07 remain NOT_RUN on real hardware. No claim that all recovered indications are harmless, that IRQ latency is acceptable on a specific board, or that hardware qualification is complete.
