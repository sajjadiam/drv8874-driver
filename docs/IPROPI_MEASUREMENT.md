# IPROPI measurement — A09

Reference: [TI SLVSF66A Rev. A](https://www.ti.com/lit/ds/symlink/drv8874.pdf), §6.5 p. 6 and §7.3.3.1 p. 12, equations 1–2 and Figure 11.

## Physical measurement contract

IPROPI senses only drain-to-source current in the low-side MOSFETs. Drive and low-side brake can be observable, coast is not a zero-current measurement, independent mode reports the sum of qualifying currents (not separate channels). Sleep, unknown or unsettled conduction is invalid. No automatic energizing pulse is generated to obtain current.

The board supplies a coherent raw record: ADC code, actual ADC reference at acquisition, original acquisition timestamp, qualified conduction path, settled flag and clipping flag. The board owns PWM-synchronized ADC triggering, DMA/ISR publication, synchronization and cache invalidation on input/sleep/fault changes, including internal current regulation. Read returns immediately; NO_SAMPLE is not zero. The actual acquisition timestamp and owner timestamp share a wrapping microsecond clock. Future records and age beyond max_age_us are rejected. The caller must not reuse records over a full counter wrap.

The provider must account for switching transients, IPROPI delay (1.6 us typical, not a guaranteed maximum), analog RC/ADC acquisition settling and clamp headroom. Sample in a verified stable conduction interval, preferably by timer trigger; for a too-short interval return NO_SAMPLE. Do not infer the physical path solely from commanded PWM. Set linear_limit_uv below the lowest possible clamp/ADC linear ceiling with quantization, reference and analog error margins. DRV8874 VREF and ADC reference are different quantities. Dynamic VREF changes require matching calibration/ceiling and invalidated records.

## Fixed-point transfer

For a direct ADC connection, the model is V_uV = round(code * Vadc_ref_uV / ADC_levels). The model uses code/levels, not code/(levels-1); confirm ADC transfer and offset on the actual board. ADC highest code is conservatively rejected.

I_mA = round(max(0, V_uV - offset_uV) * 1e9 / (R_mohm * A_nA_per_A)).

Nominal A=450000 nA/A. The calibrated gain can replace the nominal value. Negative corrected voltage reports zero with below_offset=true, not evidence of physical standstill. Rounding is nearest, ties upward, in two stages (voltage then current). The intermediate numerator is below 1.2e16 and denominator <=1e13 by validation; uint64 arithmetic avoids wrap. Unrepresentable result returns RANGE. The 6 V software arithmetic bound is not a permissible electrical pin voltage. No output fields are written on error.

## Calibration and uncertainty

With a known reference current and valid drive/brake intervals, collect pairs (I_ref, V_ADC) at several currents and both directions, fit V = b + k I, and store b as offset_uv, k/(effective R) as ratio_na_per_a in the specified units. Use independent validation data, actual supply/reference measurements and temperature range. A two-point fit is the minimum, not proof of linearity. If direction/temperature materially changes error, the application must choose an appropriate calibrated record; the converter has no hidden adaptation.

TI §6.5 specifies mirror scaling error for VM 5.5–37 V: +/-30 mA below 0.4 A, +/-7.5% from 0.4 to <1 A, +/-6% from 1 to <2 A, +/-5.5% from 2 to 4 A. Do not extrapolate these guarantees to other operating points. Include reference, resistor tolerance, ADC gain/offset, noise, timing and residual calibration error separately. ADC resolution is not measurement accuracy.

## Integration and verification

Compile src/drv8874_ipropi.c alongside the core. Optional CAP_IPROPI_RAW and read_ipropi_raw callback are paired. The STM32 adapter forwards an acquisition callback; ADC/DMA setup remains board-owned. The legacy current provider remains supported, with provider-defined quality; its result is copied only on success. No software current regulation or overcurrent protection is implied. Rebuild consumers for API 7.0. Seven named tests cover calibration, modular age, quality, invalid/range, full 12-bit sweep, provider errors and state/path gating. CI status and target qualification must be checked separately.
