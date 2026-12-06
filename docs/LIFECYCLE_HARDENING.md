# A01–A03 lifecycle hardening

Reference: TI SLVSF66A Rev. A, section 6.5 (p. 5), sections 7.4.1–7.4.2 (pp. 18–19). Maximum tSLEEP and tWAKE are both 1 ms. The two guards are separate. The owner supplies fresh monotonic microsecond timestamps after the preceding callback returns, with sufficient clock accuracy/resolution and board-specific margin. VM must satisfy the datasheet operating conditions.

- A01: SAFE_SLEEP checks the capability and callback before writing outputs.
- A02: reject sub-1000-us wake guards for sleep-capable ports. A wake request starts a fresh conservative low guard (sleep/init have no time argument). The first due service releases nSLEEP and exposes immediate work; the following service anchors the high guard with a post-release timestamp. No command authorization before completion. Cancellation via sleep is supported. A wake request from a physically long-sleeping device still incurs the low guard.
- A03: manual fault policy samples nFAULT at wake completion. Assertion prevents readiness; read or release errors latch fault and attempt sleep. Clearing a historical latch in SLEEPING performs a fresh read when supported and retains inhibition on failure. An assertion recorded by the untimed clear API has no valid fault timestamp. No physical fault health is inferred solely from a healthy sleep sample.
- Existing no-sleep boards still rely on external wake timing and matching hardware straps. Disabled fault policy remains opt-out; sampled faults are not a replacement for immediate hardware inhibit.
- Public signatures and existing state numeric values are preserved; two new states and altered wake semantics require API major 3. Recompile consumers and update scheduling assumptions.

## Tests

25 baseline scenarios retained (timing expectations updated); five additional named regressions: missing sleep capability, delayed post-release anchor/rapid sleep-wake cancellation, fault at wake completion, fault read failure at wake completion, and fresh latch-clear sampling. The zero-deadline test now verifies an actual wrapped deadline and rejects 0/999 us configurations.

## Remaining scope

A04–A11 are open. In particular, short unsampled nFAULT pulses and partial output failures require a separate dominant-inhibit contract; this revision does not provide it. Hardware timing, port behavior and target verification remain unqualified. CI result must be checked for this commit.
