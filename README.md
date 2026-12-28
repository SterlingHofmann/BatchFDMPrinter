# BatchFDMPrinter

Senior design project to convert an Ender-3 Pro into a self-contained batch FDM printer using an ESP32-S3 and Zephyr.

- [Motherboard replacement and first-print plan](docs/First_Print_Commissioning.md)
- [Phase 2 bench wiring and test plan](docs/Phase2_Bench_Wiring.md)
- [Fall technical report](docs/Autonomous_Batch_FDM_Technical_Report.pdf)
- [Design baseline and open decisions](docs/AICONTEXT.md)

## Where the code runs

The ESP32-S3 runs **Zephyr RTOS 4.3.0**. The application lives in [firmware/](firmware/) and builds against a separate Zephyr workspace. Keep this repository where it is. The PC simulator and tests use GCC and Python without loading Zephyr or accessing the printer.

| Starting point | Responsibility |
| --- | --- |
| [main.c](firmware/src/main.c) | Initializes hardware, handles the serial bench commands and schedules Timer0 callbacks. |
| [homing.c](firmware/src/homing.c), [step_ramp.c](firmware/src/step_ramp.c) | Process manual switch transitions and bounded bench traces. |
| [preview.c](firmware/src/preview.c), [step_line.c](firmware/src/step_line.c) | Parse G-code, plan motion time and distribute coordinated XYZE steps. |
| [preview_shell.c](firmware/src/preview_shell.c), [tools/preview.c](tools/preview.c) | Run the same preview model from the serial console or a PC file. |
| [tmc2209.c](firmware/src/tmc2209.c), [dashboard.c](firmware/src/dashboard.c) | Communicate with the motor drivers and serve the optional read-only Wi-Fi dashboard. |

## Simulate a G-code file

From the repository root on Windows, build the host preview with GCC. Run the file checks and optionally regenerate a three-layer test slice with the installed CuraEngine 5.8.0. The last command accepts your own text G-code file.

```powershell
New-Item -ItemType Directory -Force build | Out-Null
gcc -std=c11 -Wall -Wextra -Werror -O2 -Ifirmware/src tools/preview.c firmware/src/preview.c firmware/src/step_line.c -lm -o build/preview.exe
python tests/preview_files.py build/preview.exe --cura "C:\Program Files\UltiMaker Cura 5.8.0"
./build/preview.exe path/to/job.gcode
```

Omit `--cura` and its path for just the file checks. The optional test uses simplified start and end commands and deletes its temporary slice. The preview reports the first rejected line, or the move count, synchronized step slots, total pulses per axis, final coordinates and heater/fan requests. It returns a failure status for empty jobs and outstanding heater requests. The [parser unit tests](tests/preview_test.c) use the same GCC command with `tests/preview_test.c` in place of `tools/preview.c` and `build/preview_test.exe` as output.

Both firmware builds also accept one quoted line at a time on the serial console. This command only updates an in-memory model. Physical motor, heater and fan outputs are outside the preview.

```text
preview reset
preview "G28"
preview "G1 X10 Y5 Z0.2 F1200"
preview "M83"
preview "G1 X20 E0.5"
preview status
```

The model starts in absolute millimetres. G28 sets XYZ to zero without counting homing travel. M84 invalidates homing. A move requires simulated homing and a positive feed. G90/G91 set absolute/relative mode for all axes, M82/M83 override E, and G92 E changes the E coordinate while preserving net filament. G0/G1 accept XYZEF. G21, M105, M104/M109/M140/M190 with integer S, M106 S0–255 and M107 are recognized. Heater and fan commands record requests only. Unsupported words, duplicate fields and out-of-range moves fail without changing the previous state. Use one command per line with optional semicolon comments, up to five significant decimal places after the point and 1023 bytes per host line.

Provisional XYZ travel is 220 × 220 × 250 mm. STEP counts assume 80/80/400/93 steps per mm for XYZE. Each segment is limited to 65,535 pulses per channel and each preview to ten million moves. A full-height Z move can exceed the segment limit. A successful preview alone cannot establish print readiness.

### Motion estimates and step traces

The host reports seconds and the serial preview reports milliseconds. Each G0/G1 accelerates from rest at an assumed **500 mm/s²**, cruises if the move is long enough to reach the programmed feed, then brakes to rest. Feed is in mm/min. Simultaneous extrusion follows the XYZ path duration. A pure extrusion or retraction uses the absolute filament distance. For example, `G28` followed by `G1 X3 Y4 F600` gives 5 mm of travel in 520 ms.

The Cura 5.8.0 coupon regression produces 434 moves and 213,125 slots in about 131 simulated seconds. This estimate excludes heating, homing, controller delays, axis-specific speed limits and continuous cornering. The acceleration is independent of the slower bench ramp setting in slots/s².

To inspect every coordinated slot, run the following after building the PC tool.

```powershell
./build/preview.exe --trace path/to/job.gcode > build/steps.csv
if ($LASTEXITCODE -ne 0) { throw "Preview failed. Discard the partial trace." }
```

The CSV lists the source line, move number, cumulative motion time in seconds, and signed X/Y/Z/E pulse increments (−1, 0 or 1). The summary goes to stderr during export. Timing follows commanded distance, so a sub-step move can advance time without a CSV row. A job that produces no steps fails. The trace is for offline inspection only.

## Phase 2 bench firmware

Use a Zephyr v4.3.0 workspace with the Zephyr SDK ESP32-S3 toolchain and Zephyr's Python dependencies installed. See the [Zephyr getting started guide](https://docs.zephyrproject.org/latest/develop/getting_started/index.html). From a PowerShell prompt **in the Zephyr workspace**, set the path to this repository and build the app.

```powershell
$BatchFdmRepo = 'C:\Users\sterl\Downloads\BatchFDMPrinter'
west blobs fetch hal_espressif
west build -p always -b esp32s3_devkitc/esp32s3/procpu -d "$BatchFdmRepo/build/bench" "$BatchFdmRepo/firmware"
```

For an SDK installed outside the registered locations, set `ZEPHYR_SDK_INSTALL_DIR` to that SDK directory and `ZEPHYR_TOOLCHAIN_VARIANT` to `zephyr` before building.

The local verification workspace is under `$env:TEMP\BatchFDMPrinter-zephyr`. Its SDK is in the `zephyr-sdk-0.17.4` subdirectory. Windows can clear temporary files. For ongoing development, use a persistent workspace outside this checkout and regenerate the build directories with `-p always` when changing workspace paths. If PowerShell cannot find user-installed commands, add the active Python environment's Scripts directory to PATH.

For the first flash, connect only the controller over its USB-to-UART port. Use `python -m serial.tools.list_ports` to find the COM port and substitute it in the flash command. The Zephyr runner uses `esptool` from the active Python environment's PATH.

```powershell
west flash -d "$BatchFdmRepo/build/bench" --esp-device COM5
```

Open a serial terminal at 115200 baud, 8N1, with flow control off. The image uses internal RAM and the stock DevKitC flash layout, which fits the ordered N16R8. Verify the physical board, USB port and boot on arrival. If the bridge cannot reset the board into the downloader, use the board's BOOT and RESET buttons, then retry.

| Command | Check |
| --- | --- |
| `bench limits` | Reports the three normally closed switch inputs. |
| `bench adc` | Reports raw ADC counts for the two dividers. |
| `bench pulse low 8` | Produces eight X STEP pulses with ENN inactive. |
| `bench axis Y low 8` | Scopes the selected X/Y/Z/E STEP/DIR pair with ENN inactive. |
| `bench line 16 -8 4` | Produces a coordinated XYZ trace in signed steps with ENN inactive. See the [scope procedure](docs/Phase2_Bench_Wiring.md#coordinated-xyz-scope-test). |
| `bench ramp 64 -32 16 100` | Tests timer-driven acceleration and braking with ENN inactive. Requires closed switches on moving axes. See the [ramp procedure](docs/Phase2_Bench_Wiring.md#timer-driven-ramp-test). |
| `bench home X` | Walks through two manual switch presses and releases with ENN inactive. Repeat for Y and Z. See the [homing procedure](docs/Phase2_Bench_Wiring.md#homing-and-position-scope-test). |
| `bench position` | Shows the scope model's XYZ step coordinates or unknown axes. |
| `bench goto 500 250 100` | Traces an absolute XYZ target in **micrometres** after all three switch tests. ENN remains inactive. |
| `bench axis Y low 8 ONE_DRIVER` | Jogs one isolated driver on the bench. XYZ require the selected normally closed switch. Keep E unloaded. |
| `bench sd` | Initializes the microSD and reads sector zero. |
| `bench uart 0` | Reads chip version, ENN state, GCONF and write counter at address 0. |
| `bench uart 0 prepare` | Sends the volatile multidrop reply-delay setup to address 0. |
| `bench uart 0 verify` | Runs ten volatile write/read/restore cycles on a disabled driver. |
| `bench jog low 8 X_ONLY` | Enables the single wired X driver for a short jog with the NC switch closed. Follow the wiring plan before use. |

The app is for supervised bench use with heaters disconnected. The wiring plan gives required connections, expected readings and the order to add hardware.

### Host tests

With Python 3 and GCC on PATH, run the complete board-independent suite from the repository root. It builds in a temporary directory. Omit `--cura` and its path to skip slicing.

```powershell
python tests/run_host.py --cura "C:\Program Files\UltiMaker Cura 5.8.0"
```

The homing tests cover all three axes, switch bounce, stuck inputs, GPIO errors, absolute step rounding and full simulated travel. Adjust the provisional XYZ steps per mm and whole-mm travel in [geometry.h](firmware/src/geometry.h) for both preview and scope builds. The regression counts assume the checked-in geometry.

### Individual host motion tests

From the repository root in PowerShell with GCC available, run the interpolation test without a board.

```powershell
New-Item -ItemType Directory -Force build | Out-Null
gcc -std=c11 -Wall -Wextra -Werror -O2 -Ifirmware/src tests/step_line_test.c firmware/src/step_line.c -o build/step_line_test.exe
if ($LASTEXITCODE -eq 0) { & ./build/step_line_test.exe }
gcc -std=c11 -Wall -Wextra -Werror -O2 -Ifirmware/src tests/step_ramp_test.c firmware/src/step_ramp.c firmware/src/step_line.c -o build/step_ramp_test.exe
if ($LASTEXITCODE -eq 0) { & ./build/step_ramp_test.exe }
```

The interpolation test checks every XYZ pulse-count combination in the bench range, the unloaded extruder channel and a 16-bit boundary case. The ramp test covers every length and peak rate, simulated switch interruptions, invalid moves and GPIO write failures. GPIO timing and polarity require a physical measurement.

## Wi‑Fi bench dashboard

Use a separate build directory. A minimal Zephyr workspace also needs the `mbedtls` module, which the ESP32 Wi‑Fi driver selects.

```powershell
west update mbedtls
west build -b esp32s3_devkitc/esp32s3/procpu -d "$BatchFdmRepo/build/wifi" "$BatchFdmRepo/firmware" -- '-DEXTRA_CONF_FILE=wifi.conf'
west flash -d "$BatchFdmRepo/build/wifi" --esp-device COM5
```

On the serial console, enter `wifi scan`, then `wifi connect -s "YOUR_SSID" -k 1 -p "YOUR_PASSWORD"` for a trusted 2.4 GHz WPA2 network. Credentials are entered locally and can be visible in your terminal. Use `wifi status` to check association and `net iface` to find the DHCP IPv4 address. From a second client on the same LAN, open `http://BOARD_IP:8080/` or request `/api/status`. The dashboard reports uptime, endstop state and raw thermistor ADC counts. Verify the switch display agrees with `bench limits` as you press and release a switch.
