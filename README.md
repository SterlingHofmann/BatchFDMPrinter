# BatchFDMPrinter

Senior design project to convert an Ender-3 Pro into a self-contained batch FDM printer using an ESP32-S3 and Zephyr.

- [Motherboard replacement and first-print plan](docs/First_Print_Commissioning.md)
- [Phase 2 bench wiring and test plan](docs/Phase2_Bench_Wiring.md)
- [Fall technical report](docs/Autonomous_Batch_FDM_Technical_Report.pdf)
- [Design baseline and open decisions](docs/AICONTEXT.md)

## Phase 2 bench firmware

Use a Zephyr v4.3.0 workspace with the Zephyr SDK ESP32-S3 toolchain and Zephyr's Python dependencies installed. See the [Zephyr getting started guide](https://docs.zephyrproject.org/latest/develop/getting_started/index.html). From a PowerShell prompt **in the Zephyr workspace**, set the path to this repository and build the app.

```powershell
$BatchFdmRepo = 'C:\Users\sterl\Downloads\BatchFDMPrinter'
west blobs fetch hal_espressif
west build -p always -b esp32s3_devkitc/esp32s3/procpu -d "$BatchFdmRepo/build/bench" "$BatchFdmRepo/firmware"
```

For an SDK installed outside the registered locations, set `ZEPHYR_SDK_INSTALL_DIR` to that SDK directory and `ZEPHYR_TOOLCHAIN_VARIANT` to `zephyr` before building.

The local verification workspace is under `$env:TEMP\BatchFDMPrinter-zephyr`. Its SDK is in the `zephyr-sdk-0.17.4` subdirectory. If PowerShell cannot find user-installed commands, add the active Python environment's Scripts directory to PATH.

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
| `bench axis Y low 8 ONE_DRIVER` | Jogs one isolated driver on the bench. XYZ require the selected normally closed switch. Keep E unloaded. |
| `bench sd` | Initializes the microSD and reads sector zero. |
| `bench uart 0` | Reads chip version, ENN state, GCONF and write counter at address 0. |
| `bench uart 0 prepare` | Sends the volatile multidrop reply-delay setup to address 0. |
| `bench uart 0 verify` | Runs ten volatile write/read/restore cycles on a disabled driver. |
| `bench jog low 8 X_ONLY` | Enables the single wired X driver for a short jog with the NC switch closed. Follow the wiring plan before use. |

The app is for supervised bench use with heaters disconnected. The wiring plan gives required connections, expected readings and the order to add hardware.

### Host motion test

From the repository root in PowerShell with GCC available, run the interpolation test without a board.

```powershell
New-Item -ItemType Directory -Force build | Out-Null
gcc -std=c11 -Wall -Wextra -Werror -O2 -Ifirmware/src tests/step_line_test.c firmware/src/step_line.c -o build/step_line_test.exe
if ($LASTEXITCODE -eq 0) { & ./build/step_line_test.exe }
```

The test checks every XYZ pulse-count combination in the bench range, the unloaded extruder channel and a 16-bit boundary case. It verifies each step mask against the ideal linear path, including final pulse counts. GPIO timing and polarity require a physical measurement.

## Wi‑Fi bench dashboard

Use a separate build directory. A minimal Zephyr workspace also needs the `mbedtls` module, which the ESP32 Wi‑Fi driver selects.

```powershell
west update mbedtls
west build -b esp32s3_devkitc/esp32s3/procpu -d "$BatchFdmRepo/build/wifi" "$BatchFdmRepo/firmware" -- '-DEXTRA_CONF_FILE=wifi.conf'
west flash -d "$BatchFdmRepo/build/wifi" --esp-device COM5
```

On the serial console, enter `wifi scan`, then `wifi connect -s "YOUR_SSID" -k 1 -p "YOUR_PASSWORD"` for a trusted 2.4 GHz WPA2 network. Credentials are entered locally and can be visible in your terminal. Use `wifi status` to check association and `net iface` to find the DHCP IPv4 address. From a second client on the same LAN, open `http://BOARD_IP:8080/` or request `/api/status`. The dashboard reports uptime, endstop state and raw thermistor ADC counts. Verify the switch display agrees with `bench limits` as you press and release a switch.
