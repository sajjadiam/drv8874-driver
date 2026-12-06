# IMODE and manual recovery — A06/A07 increment

Reference: TI SLVSF66A Rev. A, §6.5 p. 5, §7.3.3.2 and Table 6 p. 13, §7.3.3.2.2 p. 14, §7.3.4.3 and Table 7 p. 17, §7.4 pp. 18–19.

## Declared board configuration

Set config.imode explicitly: GND, 20K, 62K or HIZ. Zero/unspecified is invalid. The core cannot verify wiring; do not assume a strap from a zero-initialized object. PMODE is declared by control_mode. Both pins are sampled by the IC on activation. No dynamic pin programming is implemented.

| IMODE | Chopping selected in full bridge | Hardware OCP |
| --- | --- | --- |
| GND | Fixed off-time | Auto retry |
| 20K | CBC | Auto retry |
| 62K | CBC | Latched off |
| HIZ | Fixed off-time | Latched off |

Independent mode disables current chopping irrespective of IMODE, but IMODE still selects OCP response. get_imode_info derives behavior from configuration, not measured straps. The selected full-bridge scheme does not establish that the board actually enables regulation through VREF/RIPROPI.

Directional CBC 100% duty is rejected conservatively because current chopping needs an input edge to resume. The port must ensure actual timer quantization leaves both phases at accepted duty; 9999 normalized units alone cannot establish that. Independent half-bridge PWM is unaffected. The manual fault policy deliberately trips on ambiguous CBC indications; transparent CBC operation with protection-cause discrimination is not implemented. Disabling fault monitoring is only appropriate where external protection and authorization are provided. Do not mask nFAULT as if all assertions were ITRIP.

## Non-blocking manual recovery

Auto-retry mode requires fresh inactive nFAULT before recovery is accepted; hardware recovery does not clear the software latch.

Latched-off mode can accept explicit recovery while nFAULT remains asserted. It first requests the configured safe action (sleep and low input commands, with dominant gate if supported), then enters RESET_ANCHOR. A fresh service timestamp after the callback starts a low guard of max(1000 us, recovery_delay_us). At expiry the core samples nFAULT and completes only if healthy and safe output transaction succeeds. It returns SLEEPING with the software latch retained and nSLEEP low. An active or unreadable nFAULT, a new captured assertion or output error aborts recovery. No automatic wake or drive is issued. A separate ACK and fresh guarded wake are required; wake completion checks nFAULT again.

The datasheet describes reset through nSLEEP or VM removal but does not guarantee diagnostic health in sleep. If a board still reports low after the reset guard, this implementation refuses to release nSLEEP; external diagnosis/reset is required. No claim is made that every hardware fault can be cleared or discriminated. With no controllable nSLEEP, recovery returns UNSUPPORTED; external power/reset and application-level reinitialization are required. Independent mode may actively drive low-side switches when awake with both inputs low: board load topology must make that state appropriate.

## API 5.0

New required imode member, reset anchor state and get_imode_info (API 20). Existing public signatures preserved; rebuild and explicitly configure all consumers. Seven additional host scenarios, 43 total. CI and physical verification pending. Guarded STM32 capture, actual CBC timing, and board recovery remain open.
