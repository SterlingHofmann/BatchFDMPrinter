# BatchFDMPrinter design baseline

Current priority is replacing the Creality V4.2.2 motherboard, getting a supervised print with manual removal, and validating the Wi‑Fi interface. The servo has not been ordered. Ejection and automatic queue progression are deferred. See [first-print commissioning](First_Print_Commissioning.md) for the photo-based wiring crosswalk. The fall report's Appendix B Figure B2 and Appendix C capture the eventual batch design. The December order identifies the latest ordered electronics.

- Target a self-contained ESP32-S3/Zephyr controller on the donor Ender-3 Pro. The current assumption is one Z motor, four active TMC2209s and one spare.
- Presentation slide 10 shows the removed Creality V4.2.2 board with four axis sockets. Use the photo to identify the original board while tracing the donor harnesses. Verify the current motor count and harness pin order at the machine.
- Ejection sequence is cooldown, MG996R flex-plate release, controlled carriage push, mechanism reset, verified bed clear, then queue advance. The report's 35 C release threshold is provisional. Carriage contact geometry and bed-clear sensing remain open.
- The 24 V, 5 V and 3.3 V domains in the revised system share a DC reference. Nominal heater demand in the report is about 10.8 A at 24 V for both heaters. Verify simultaneous load and thermal headroom with the retained PSU and received modules.
- The report estimates $187.39 before final disconnect and hotend cutoff selections. Reconcile actual order costs, module substitutions and safety hardware against the $200 target.
- The first Phase 2 app here is under `firmware/`. The fall report mentions a working Zephyr kernel build and draft overlay from its own workspace. This checkout began without those firmware files. The bench overlay is provisional and documented in the wiring plan.
- The print-first bench uses GPIO21 for E STEP. The eventual servo output and LCD GPIO budget remain open. Pending physical identification includes the Hosyond header and LED revision, BTT UART pad and sense resistor, donor harnesses and motor phase ratings, the Z switch/probe, LCD, switch module interfaces, and cutoff parts.
- Phase 2 acceptance starts with S1 power rails, S2 four-address UART and S3 hardware e-stop. T2 adds measured thermistor fault cutoff and an operator reset. T1 ejection, T4 queue sequencing, T5 remote operations and T3 final BOM are system tests. The fall report records no completed hardware acceptance runs.
- Spring sequencing in the report is bench integration through mid-January, firmware and motion refinement through February, then PCB/enclosure work and the April demonstration.

The bench firmware has separate G-code preview and scope coordinates. The timer-driven homing exercise requires manual NC switch transitions with ENN inactive. Absolute scope targets use integer micrometres and at most 64 pulses per axis. See [homing and position checks](Phase2_Bench_Wiring.md#homing-and-position-scope-test). The shared geometry is provisional. Run `python tests/run_host.py` before hardware checks. Powered homing, calibrated movement and print execution remain outstanding.

The Zephyr 4.3.0 serial preview and PC file preview share a rest-to-rest motion estimate at 500 mm/s². Host `--trace` exports timed signed XYZE steps. Cura 5.8.0 coupon baseline is 434 moves, 213,125 slots and approximately 131 simulated seconds. No physical timing or print has been verified. Resume with the bench worksheet and hardware identification before changing powered motion.

The raw December order PDF contains personal and payment details. Use a redacted copy before sharing or committing the order to a shared repository.
