# RC10 startup observation (API 10.0)

TI SLVSF66A Figure 28 shows nFAULT activity during wake, without a guaranteed maximum duration or unique cause. Strict behavior remains default. An optional board-qualified startup observation policy records ambiguous assertions while both inputs are held low, blocks non-low writes, and closes observation only at the core wake deadline. Persistent low fails closed; normal guard resumes at closure. Cancellation transfers recorded evidence to the operational fault mailbox. Successful observed wake reports WAKE_INDICATION. EXTI is never globally disabled.

This is not fault discrimination: a real transient fault that recovers before closure can be accepted by this policy. Only use with full bridge, verified load topology, independently enforced safe motion conditions and board-specific qualification. Independent mode is rejected. PH/EN 00 brakes; it is not electrical isolation. Strict mode is required if any ambiguous indication must abort. The observation window depends on owner service cadence, so the system must bound service latency. Hardware qualification and exact revision CI remain open. No release tag.

Two new adapter regression groups cover recovered pulse, persistent low, cancellation and post-window fault. Existing strict integration remains unchanged. This changes port and adapter layouts; rebuild consumers.
