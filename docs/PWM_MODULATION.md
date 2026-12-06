# PWM modulation — A08

Reference: TI SLVSF66A §6.3, §7.3.2 Tables 3–5, §7.3.3.2.2 (CBC edge requirement). ST RM0454 timer counter modes and TIMx_CR1 UDIS / TIMx_EGR UG.

## Directional command mapping

D is the commanded drive fraction, scaled 0..10000. PH/EN always uses drive/brake. In PWM mode, drive/coast is the zero-initialized default; drive/brake is selectable only on a port advertising PWM_PAIR. Forward drive is 10, reverse 01, brake 11 and coast 00. Drive/brake holds the requested directional pin high and modulates the other with 10000-D. Commanded duty in snapshots remains D, not the complemented pin value. Explicit brake/coast are independent of modulation.

Directional drive(0) is rejected; use an explicit inactive state. Fixed off-time allows full drive; CBC directional 100% is rejected. Independent mode remains separate. Current, torque and shaft speed are not inferred from duty.

## STM32G0 opt-in pair

Set coherent_pwm_pair=true only for two distinct PWM channels on one gated-exclusive timer, with controllable nSLEEP, same period, active-high PWM1 preload, UDIS clear, DIER zero, no other owner/DMA/IRQ/trigger consumer and no external timer configuration changes. The port validates both input commands before touching registers, suppresses update transfers using UDIS, writes both CCRs, clears UDIS and commits with UG. This resets timer phase at each command. Do not use for a shared timer, precision phase-continuous PWM or unsynchronized other writers. The board owns clock setup, frequency <=100 kHz, input pulse-width margin, pin electrical configuration and measured confirmation. The shared update is a register-level design, not proof of no pin skew; qualify waveforms on hardware. Fault guard ISR is still not implemented in the STM32 adapter.

## Quantization

N=ARR+1; CCR=floor(N*d_pin/10000) with bounded integer arithmetic (N<=65535). Static 0/MAX produce CCR=0/N. Reject intermediate duty if CCR is 0 or N, before any register write. Logical duty error is strictly less than 1/N for accepted intermediate values; complemented mapping rounds drive fraction upward. A one-tick pulse does not guarantee effective DRV8874 switching; propagation, pulse-width and board limits must be validated. The conversion alone cannot validate actual timer frequency without the clock input. A clean REJECTED result means previous command remains active (not a stop); other errors keep existing fail-closed behavior.

## Verification

43 prior named tests plus five new named scenarios: drive/brake mapping and boundaries, capability validation, CBC restriction, clean rejection and exhaustive quantization across six representative periods (60,006 duty/period combinations). Host tests exercise the pure helper used by the adapter, not STM32 registers. New API major 6 requires recompiling consumers. Target build, register mocks, actual timing, and HIL remain open.
