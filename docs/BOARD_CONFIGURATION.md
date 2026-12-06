# Board configuration — A10

Reference: TI [SLVSF66A Rev. A](https://www.ti.com/lit/ds/symlink/drv8874.pdf), §§6.3, 6.5, 7.3.2, 7.3.3, 7.4.

The optional board descriptor documents the fixed straps, operating VM envelope, per-output peak and actual PWM frequency. It is not hardware readback. PMODE low/high/high-impedance select PH/EN, PWM and independent respectively. IMODE is compared to the existing configuration. Dynamic strap changes are not implemented. Board must ensure strap stability at activation.

Supply: 4.5–37 V, PWM <=100 kHz, VREF <=3.6 V, IPROPI <=3 mA, output peak <=6 A. Include tolerance and regenerative transients. These checks do not certify thermal or continuous current capability. Positive VREF is a conservative software policy. Board designer must verify logic voltage, power sequencing, decoupling, thermal and transient protection.

Current topology:
- GROUNDED: IPROPI tied to ground; no raw IPROPI provider.
- SENSE_ONLY: resistor with strict headroom below minimum VREF, including declared margin. Maximum mirror current must include error and independent-load summation.
- REGULATE: resistor and VREF; unsupported in independent mode. Derive floor/ceiling trip estimates at declared VREF/R tolerance extremes using nominal 450 uA/A. Reject nominal trip above declared peak and declared IPROPI current envelope. Estimates do not include mirror tolerance or transient current overshoot; board must separately budget these effects. They are NOT guaranteed trip limits or protection settings. The sense-only headroom margin applies only to sense-only topology.

Use validate_board for pure preflight, init_checked for preflight then ordinary init. On preflight error no port callback or instance mutation occurs. Legacy init is unchanged. Board descriptor is not retained. ADC calibration/linear ceiling must match the actual analog chain; no automatic binding or readback. API 7.1 adds types/functions without changing existing layouts. Five new host scenarios. Target verification remains open.
