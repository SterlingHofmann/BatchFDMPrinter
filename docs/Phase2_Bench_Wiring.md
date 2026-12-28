# Phase 2 bench wiring and test plan

Use the [motherboard replacement and first-print plan](First_Print_Commissioning.md) to identify the actual Creality harnesses and track the gates from arrival to printing. The steps here check the low-voltage replacement electronics before integrating the printer. The servo is deferred.

Begin with a USB-powered ESP32-S3, then add dry switches and thermistor dividers, then one disabled TMC2209. Leave the heaters, their switch modules, the servo, and the donor PSU physically disconnected for these tests. Use a current-limited DC bench supply for the driver. Keep motor current, power converters, and load wiring off solderless breadboards.

Set aside a USB data cable, a multimeter, a scope or logic analyzer, a normally closed mechanical switch, one 1 kΩ resistor, three 10 kΩ resistors, two 47 kΩ resistors, and a 100 kΩ test resistor. Driver tests also need the bench supply, a carrier or wired socket, VM decoupling and an accessible power disconnect.

## Design and incoming hardware

The [fall report](Autonomous_Batch_FDM_Technical_Report.pdf) (pp. 17–30 and Appendix B, Fig. B2) describes the eventual system. The December order lists the bench parts. Confirm the Ender-3 Pro has one Z motor. That gives X/Y/Z/E drivers and one spare.

| Function | Part | Bench decision |
| --- | --- | --- |
| Controller | Hosyond ESP32-S3-WROOM-1 N16R8 | Verify both sides, USB-to-UART bridge and header labels. USB-to-UART powers the first tests. |
| Motion | BIGTREETECH TMC2209 V1.3 | Use one driver first. Verify UART routing, sense resistor and passive disable before adding a motor. |
| Storage | WWZMDiB 3.3 V SPI microSD adapter | Verify the supply and pin labels. The adapter is for bench use before the PCB-mounted socket. |
| 5 V distribution | JJJB adjustable buck | Set and load-test before connecting the controller or servo. |
| Load switching | DiGiYes bed module, DIYables LR7843 | Verify actual control input voltage/current, active level, off state and power-side topology before connecting a GPIO or a load. |
| Donor peripherals | Motors, switches, thermistors, PSU, heaters, fans, BLTouch and LCD | Record model/polarity and trace each harness. Determine whether Z has a mechanical switch or only the probe. |

## Signal wiring

GPIO numbers refer to ESP32 pins. Compare with the actual Hosyond header before wiring. Use a common DC reference for this bench setup and leave the USB-to-UART console on the board's stock pins.

| Signal | GPIO | Bench connection |
| --- | --- | --- |
| X STEP / DIR | 4 / 5 | TMC2209 STEP / DIR. For scope-only testing attach analyzer and ground. |
| Y STEP / DIR | 6 / 7 | TMC2209 STEP / DIR. |
| Z STEP / DIR | 15 / 16 | TMC2209 STEP / DIR. |
| E STEP / DIR | 21 / 18 | TMC2209 STEP / DIR. GPIO21 is available during print-first development. |
| ENN | 10 | Active low. Add a 10 kΩ pull-up from ENN to the driver's 3.3 V VIO. Verify ENN stays high in reset. For a jog, connect GPIO10 to just the driver being tested. |
| TMC bus TX / RX | 9 / 17 | Connect TX through 1 kΩ to the bus and RX directly to the same node. |
| X / Y / Z endstop | 42 / 47 / 8 | Mechanical switch COM to signal ground and NC to GPIO. For a switch PCB, identify the circuit and output voltage first. Resting closed is low, pressed or unplugged is high. |
| Bed / hotend ADC | 1 / 2 | Wire a separate divider to each input as shown below. |
| microSD SPI | 11 / 13 / 12 / 14 | MOSI / MISO / SCK / CS. Connect 3.3 V and GND after confirming the adapter pin labels. Keep leads short and verify a CS pull-up to 3.3 V if the adapter lacks one. |

GPIO8 replaces the report's revision-dependent Z pin. UART RX uses GPIO17, and E STEP uses GPIO21 during the print-first phase. GPIO42 overlaps external JTAG. Keep the external JTAG interface disconnected. Avoid GPIO35–37, reserved for octal memory, and GPIO19/20, reserved for native USB. Identify the onboard LED connection before assigning GPIO38 or GPIO48. Budget a different output for the later servo.

| Later interface | Candidate routing |
| --- | --- |
| Bed, hotend, part fan | GPIO39/40/41 after module qualification and off-state bias selection. These share external JTAG. |
| BLTouch and LCD | Trace the exact connectors and verify voltages before assigning GPIOs. Level-shift any output above the ESP32 input rating. |
| Hotend heatsink fan | Retained always-on cooling path. Verify fan voltage and how cooling is maintained during shutdown. |

### Thermistor dividers

For each ADC use **3.3 V → 10 kΩ → ADC node**. At the node, wire **47 kΩ to GND** and **NTC to GND** in parallel. Place the 47 kΩ resistor on the controller side of the removable connector. Use 1% resistors. A 100 nF ceramic from the ADC node to GND at the controller can help quiet the input. This provisional divider keeps the open voltage in the useful range of the ESP32-S3 ADC. At 3.30 V with a 100 kΩ room-temperature substitute expect ~2.51 V. With the substitute removed expect ~2.72 V. With its pads shorted expect near 0 V through the divider. Record measured volts and ADC counts before setting thresholds. Use the actual NTC curve and account for the parallel resistor before converting counts to temperature.

### TMC2209 UART and power

```text
ESP GPIO9 (UART1 TX) -- 1 kΩ --+-- X PDN_UART
ESP GPIO17 (UART1 RX) ---------+-- Y/Z/E PDN_UART, added later
ESP 3V3 -------------------------- VIO and ENN pull-up
ESP GND -------------------------- driver GND and bench DC return
Bench DC + ----------------------- driver VM via rated wiring
```

- Verify carrier orientation and the actual PDN_UART header. BTT documents pin 4 routing by default and a solder option for pin 5. Confirm the received carrier with power off. Leave the unused position and DIAG/INDEX disconnected. The app checks the TX echo on RX.
- Strap MS1/MS2 with power off. Use 3.3 V for H and GND for L. Assign X = 0 (L/L), Y = 1 (H/L), Z = 2 (L/H), E = 3 (H/H). Start at address 0. The straps also affect standalone microstep resolution.
- Wire VIO to 3.3 V. Start VM with a current-limited 12 V DC bench supply within BTT's module range, with the motor disconnected and ENN high. Use short power leads and local bulk decoupling sized for the carrier and supply. Check VM and transients against the module rating. Power down and verify discharge before changing wiring or attaching a motor.
- With power off, identify both motor coil pairs by resistance and connect them to the matching module output pairs. Before enabling, use the actual motor phase rating and module sense resistor to set and verify a conservative current limit. The bench firmware leaves current settings and microstepping to the hardware.

## Run order and evidence

| Stage | Procedure | Record or expected result |
| --- | --- | --- |
| 1. USB only | Flash the app. At 115200 baud, run `bench limits` and scope `bench axis X low 8`. Repeat for Y, Z and E. | Boot prompt, eight STEP pulses per selected axis, about 5 ms high and 5 ms low, DIR low, ENN high throughout. Check reset behavior with the external ENN pull-up installed. |
| 2. Passive sensors | Power down for initial wiring. Press/release and unplug each switch in turn. Use `bench adc` with the resistor substitute, open and short, then warm a donor NTC gently by hand. | Switch reads CLOSED at rest and OPEN / TRIPPED on press/unplug. ADC counts follow measured voltage and fall with warmth. Record volts and counts. |
| 3. One TMC2209 | Keep the motor disconnected and ENN high. Apply bench DC to VM, confirm VIO and return, then run `bench uart 0` and `bench uart 0 verify`. | TMC2209 version with ENN high, then ten reversible register write/read cycles with counter checks. For failures scope TX, echo and reply. |
| 4. One motor at a time | Only connect the selected driver's ENN to GPIO10 at a verified current setting. Use an unloaded secured motor and accessible hardware motor-power disconnect. Run `bench axis X low 8 ONE_DRIVER` then reverse direction. Repeat for Y, Z and unloaded E. Verify a closed NC switch for the selected XYZ axis. Keep filament out for the E test. Verify cutoff before any coupled test. | Opposite directions, ENN high after each command, refusal to start with the selected XYZ switch open, and interruption when the switch opens during a supervised run. |
| 5. Shared UART (S2) | Disconnect motors, disconnect GPIO10 from the drivers, and strap every ENN to its VIO. Add one driver/address at a time with power off. After each power-up run `bench uart ADDRESS prepare` for every connected address before reading any of them. Read all four counters before and after each `bench uart ADDRESS verify`. | Setup writes a volatile reply delay required for multidrop. After one setup command per address from a fresh power cycle, each counter should read 1. During verify the target advances by 20 writes modulo 256 and the other counters stay constant. Record errors per address. Leave the spare disconnected. |
| 6. Power modules (S1 precursor) | With the ESP32 disconnected, set and load-test the buck using a limited DC source. Qualify the switches with a small rated dummy load. Verify off-state at boot, reset, logic power loss and both supply sequences. | Log polarity, voltage, current, sag and temperature. The report proposes 22.8–25.2 V, 4.75–5.25 V and 3.135–3.465 V at the corresponding rails under load. |
| Storage | With USB power off, attach the 3.3 V adapter and insert a spare card. Boot and run `bench sd` twice. | The firmware initializes the card, reports sector count/size and reads sector zero. Power off before changing wiring or swapping the card. |

For each run record date, firmware commit, module markings, wiring revisions, supply limits, observations and outcome.

### Coordinated XYZ scope test

Run this after the individual STEP/DIR checks, with the controller on USB and drivers and heaters disconnected. Connect analyzer ground to board ground. Capture STEP on GPIO4, 6 and 15 and ENN on GPIO10. If channels are available, capture DIR on GPIO5, 7 and 16.

1. Run `bench line 16 -8 4`. The three arguments are signed X, Y, Z pulse counts. Positive selects DIR high and negative selects DIR low. Physical travel directions still need calibration. Zero leaves that axis idle.
2. Check that ENN stays high. Expect X high direction, Y low and Z high. Count 16 X pulses, eight Y pulses and four Z pulses. Counting slots from one, Y rises on odd slots and Z on 2, 6, 10 and 14. GPIO writes within each slot are sequential. Expect roughly 5 ms high and 5 ms low on X, with scheduler jitter.
3. Run `bench line -16 8 -4` and confirm the same counts with reversed directions. Try `bench line 0 0 0` and `bench line 65 1 1`. Both should report an error without emitting pulses.

The scope command always keeps ENN inactive. Only the single-driver jog commands can enable a motor. If a register restore or final GPIO cleanup fails, firmware locks out jogs until controller reset. Disconnect motor power, inspect the wiring, and power-cycle both the driver and controller before retrying.

### Timer-driven ramp test

Keep the USB-only scope setup above with drivers and heaters disconnected. Connect the NC switches and confirm each reads closed at rest and open when pressed using `bench limits`. Record captures in [the bench log](../tests/bench-log.md).

1. Run `bench ramp 64 -32 16 100`. Expect the same DIR levels as the first line test, 64/32/16 pulses, ENN high throughout and all STEP pins low at the end. The last argument caps the fastest axis in slots per second (20 to 160). Counts are signed steps, limited to 64 per axis.
2. Measure X rising-edge intervals. Expect approximately 50 ms at each end, falling to 10 ms in the middle, with about 1 ms high per pulse. The planner uses a symmetric speed profile with a nominal 500 slots/s² ramp and rounds speeds down to whole slots/s. Short moves may never reach the cap. Timer0 schedules each edge relative to the previous callback, so interrupt and GPIO overhead extend intervals. Compare bench and Wi-Fi traces under dashboard traffic.
3. Hold Y open and repeat. Expect rejection without pulses. Release Y, run `bench ramp 64 -32 16 20` and press Y during the roughly three-second trace. Expect all axes to stop together, a partial slot count and STEP low. Release and rerun to check recovery. Repeat for X and Z. A switch open or read error on any participating axis stops the trace at the next sampled edge. Brief changes between samples can go undetected.
4. Check that rates 19 and 161 are rejected. A four-second timeout or GPIO error also ends the test. Inspect any unexpected trace or failure before proceeding.

This command does not home the printer or execute G-code. The fixed-rate scope and isolated jog commands retain their original behavior.

### Homing and position scope test

Keep drivers and heaters disconnected and use USB power, the analyzer and three verified NC switches. This exercise uses **manual switch presses** and records commanded STEP edges. ENN must stay high. No carriage moves. Physical direction, travel, steps per mm and switch locations still need measurement. The scope position is independent of `preview "G28"`.

1. Run `bench position` after reset. Expect three unknown axes. `bench goto 500 250 100` must refuse to run. Confirm all three switches report closed with `bench limits`.
2. Run `bench home X`. Follow each prompt in order. Press and hold X, release it, press and hold again, then release again. Respond within about two seconds of each prompt. Repeat with `bench home Y` and `bench home Z`.
3. Capture the four phases. Seek uses DIR low, backoff high, slow latch low and final release high. Expect roughly 20 pulses/s except for the 10 pulses/s slow latch. The controller pauses stepping while checking for three matching samples spaced 10 ms apart. A mismatch resumes the phase. Each phase stops after at most 64 pulses with an independent eight-second timeout. The final confirmed release defines step zero for that axis.
4. Check `bench position` for three zeros. Run `bench goto 500 250 100` for an absolute target of 0.500, 0.250 and 0.100 mm. Expect 40, 20 and 40 pulses with the default geometry. Repeat the same command and expect zero new pulses. Run `bench goto 0 0 0` and check reversed DIR and a return to zero.
5. From zero, try `bench goto 900 0 0` and `bench goto 220001 0 0`. Both must fail without pulses. The first exceeds the 64-step trace limit and the second exceeds X travel. Targets are unsigned integer micrometres, rounded to the nearest absolute step after checking travel. The rate cap is 100 slots/s.
6. Hold X open before `bench home X` to verify initial rejection. Retry with X closed and leave it untouched. Expect a stop after 64 seek pulses and an unknown X position. Repeat and hold the first press through backoff to test a stuck-open input. Release, verify with `bench limits`, and repeat the full X sequence to recover.

An interrupted position trace invalidates the moving axes. Raw line, ramp or jog commands also clear the corresponding origins. Use `bench position` and repeat `bench home` for each unknown axis. Output cleanup errors clear all origins. A reset starts with all positions unknown. Save the traces and results in the [bench log](../tests/bench-log.md).

## Before any powered heater test

Use the following DC branch layout as the starting point for the reviewed schematic. Final fuse values, conductor sizes, disconnect ratings and module terminals depend on the measured loads and received parts.

```text
Enclosed 24 V PSU → DC distribution
  → hardware disconnect → individually protected motion, bed and hotend branches
  → protected auxiliary branches → cooling fans and adjustable 5 V buck
  → common DC return with dedicated load returns to the distribution point
5 V buck → verified board 5 V input for standalone operation
ESP32 board 3.3 V → logic, passive sensor dividers and verified microSD adapter
```

Route stepper, heater and servo current returns to the distribution point. Keep sensor returns with their respective logic signals. On the heater branches, include the independently reviewed thermal cutoffs. Determine where the part-cooling and heatsink fans are supplied so the heatsink fan can still cool after a heater or motion cutoff. Use the module manufacturer diagram to identify each power input and load output before wiring it.

Have the lab review a schematic and parts ratings for branch fusing, wire and terminal sizing, independent thermal cutoffs, PSU enclosure, earth bonding, and independent e-stop disconnect for heater and motion power. Keep mains enclosed and have the lab supervise donor PSU and heater tests. Qualify actual control levels, wiring, load current and module temperatures. Use only one ESP32 power source until the Hosyond power circuit is verified for simultaneous USB and buck inputs.

The passive readings and dummy-load tests precede T2 and S3. T2 measures the latched heater cutoff after a thermistor fault. S3 measures removal of hazardous power with firmware halted. Both require the reviewed hardware and a supervised setup. Gate automatic queue advancement on validated bed-clear detection.

### Hardware references

- [Espressif DevKitC-1 header, LED and power reference](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s3/esp32-s3-devkitc-1/user_guide_v1.1.html) and [ESP32-S3 ADC calibration notes](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/peripherals/adc_calibration.html).
- [BIGTREETECH TMC2209 wiring and current setup](https://neo.bttwiki.com/en/docs/accessories-docs/tmc-driver/tmc-2209/), [module V1.3 schematic](https://github.com/bigtreetech/BIGTREETECH-Stepper-Motor-Driver/blob/master/TMC2209/V1.3/Schematic/TMC2209%20V1.3-SCH.pdf), and [Analog Devices TMC2209 datasheet](https://www.analog.com/media/en/technical-documentation/data-sheets/TMC2209_Datasheet_rev1.09.pdf).
- [DIYables LR7843 module](https://diyables.io/products/diyables-lr7843-isolation-mosfet-module-30v-161a-with-optocoupler).
