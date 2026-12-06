# Fault capture and output inhibition — A04/A05 portable increment

TI SLVSF66A section 7.3.4 and Table 7: UVLO, CPUV, OCP auto-retry and thermal recovery may restore outputs without a fresh software command. CBC can also assert nFAULT for current regulation. The pin is not a decoded cause.

## Port contract (optional DRV8874_CAP_FAULT_GUARD)

The port, not the core, owns capture and concurrency. The board must hold nSLEEP low during binding and before arming fault capture. An eligible falling edge atomically sets a sticky/coalesced pending bit and a dominant gate and requests physical disable independently of owner service. Inhibit latency, minimum detectable pulse width and electrical disable time must be measured. Use hardware gating if interrupt latency is insufficient. Core never runs in ISR.

- force_inhibit: idempotent gate assertion, no artificial edge.
- take_fault: atomic mailbox consumption; does not release the gate.
- rearm: atomic check of pending edge and live nFAULT, only with nSLEEP low; leaves nSLEEP low. A concurrent/new fault wins.
- apply_inputs and set_sleep(false): serialize writes against the gate; reject energizing operations when inhibited. Low inputs and sleep assertion remain allowed. The port must not release nSLEEP based on a stale gate observation.
- Explicit ACK is separate from fresh wake and fresh drive. No auto-restart. Core receipt time is not the physical edge timestamp; events are coalesced, not lossless counts.

Core consumes captured assertions before service, wake, poll, recovery and latch clear. A fault that ends before service still latches. Output errors latch fault, cancel deadlines, attempt force_inhibit when supported and configured safe action, and preserve the original error. If safe action fails, output_uncertain and INHIBIT_ERROR expose uncertainty. Software state does not establish physical stop. For a legacy port, fallback is best effort only. Initialization failure and recovery sequences still require separate review (A07).

The existing STM32G030 adapter does not advertise FAULT_GUARD. Its polling-only behavior is retained. The mock models an atomic gate; it is not proof of actual interrupt concurrency, timing or physical protection. Implementing and validating an EXTI/hardware gate on STM32 is a separate task. Until IMODE policy is explicit, guarded mode is conservative and may trip on CBC chopping; do not enable it as a transparent CBC controller.

API 4.0 adds three port callbacks, a capability, result and event, and snapshot/instance uncertainty fields; rebuild all consumers. Existing public function signatures are unchanged.

Six regressions cover short pulse, command race, rearm race, failed inhibit/partial write, mailbox failure and invalid guard configuration. Existing command-error expectations now require an explicit sleep and latch-clear rather than immediate retry. CI and hardware verification are separate.
