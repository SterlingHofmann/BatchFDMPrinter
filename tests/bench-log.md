# Replacement board bench record

Date:

Firmware build or commit:

ESP32 board marking and USB port:

PSU and motor nameplates:

| Harness | Connector and numbering view | Measurement or result |
| --- | --- | --- |
| X motor | | Coil pairs, current setting and directions |
| Y motor | | Coil pairs, current setting and directions |
| Z motor | | Coil pairs, current setting and directions |
| E motor | | Coil pairs, current setting and unloaded directions |
| X endstop | | Released, pressed and unplugged |
| Y endstop | | Released, pressed and unplugged |
| Z switch or probe | | Type, pin order and trigger behavior |
| Bed sensor | | Room resistance, ADC reading and open/short readings |
| Hotend sensor | | Room resistance, ADC reading and open/short readings |
| Bed heater | | Cold resistance and observed current after approval |
| Hotend heater | | Cold resistance and observed current after approval |
| Heatsink / part / electronics fans | | Label, voltage and polarity for each |
| LCD | | Panel revision, socket, ribbon orientation and I/O levels |

| Check | Result | Evidence or follow-up |
| --- | --- | --- |
| USB flash and reset | | COM port and prompt |
| ENN high through reset | | Voltage and scope capture |
| XYZ line in both directions | | 16/8/4 pulses, direction levels, ENN high and slot timing |
| Timer ramp, bench and Wi-Fi | | 64/32/16 pulses, ENN high, X periods and high time, XYZ switch aborts and recovery |
| XYZ manual switch homing | | DIR sequence, ENN high, two presses/releases per axis, stuck switch stop and recovery |
| Absolute scope positions | | 40/20/40 pulses, repeat with zero pulses, reverse, reject oversized targets, invalidate origins |
| SD sector read twice | | Sector size and count |
| TMC addresses 0–3 | | Each IFCNT before and after verification |
| Wi-Fi from second client | | Address, uptime and live switch states. Omit credentials. |
| Power rails and independent cutoff | | Load state and measured minimum/maximum |
| Cold XYZ dry run | | Homing, verified limits, travel and stop behavior |
| Heater and sensor faults | | Dummy-load and supervised heater results |
| First supervised print | | Controller, slicer profile, materials, observations and outcome |
