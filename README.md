**English** | [简体中文](README_ZH.md)

# MicroTech BSP

This repository is the ESP-IDF board support component for MicroTech and
supports **Waveshare ESP32-S3-Touch-AMOLED-1.8**, **Waveshare
ESP32-P4-WIFI6-Touch-LCD-3.5** and **Espressif ESP-Mosaico (ESP32-S31)**. The S3
backend provides the full HAL for the
368 x 448 SH8601 QSPI AMOLED, FT5x06 touch, HOME/POWER buttons, TCA9554
expander, PCF85063 RTC, AXP2101 PMU, QMI8658C IMU, ES8311/NS4150B audio and
removable SD storage. The P4 backend provides the 320 x 480 ST7796 SPI display,
FT6336 touch, HOME/POWER keys, AXP2101 power telemetry, ES8311/NS4150B audio
and SDMMC storage, plus an optional OV5647 MIPI-CSI camera probe with ISP
RGB565 capture. The ESP-Mosaico backend targets CoreBoard revisions V1.0 and
V1.2 and provides a 480 x 480 CO5300 QSPI AMOLED, CST9220 touch, AI and BOOT keys,
SAM8108-handled POWER key, BQ27220 gauge, BMI270 IMU, two BMM150 magnetometers,
motor/status-LED diagnostics, optional ES8311 audio, an on-board SPI NAND FAT
volume, an optional H2 DVP camera and a TinyUSB CDC ACM console. The radio is not part of this component: the P4 board
reaches Wi-Fi and BLE through the on-board ESP32-C6 over ESP-Hosted SDIO, which
the root project configures and initializes.

## Directory Layout

- `include/bsp_hal.h`: public HAL defining the lifecycle, capability bits,
  display port and the screen/input/RTC/power/IMU/audio/SD/camera operation
  tables.
- `include/bsp_audio.h`: board-level control API for the ES8311/NS4150B audio
  path.
- `src/`: board-agnostic transactional HAL registry.
- `waveshare/common/` holds the shared input task, debounce logic, audio stream,
  power lifecycle, AXP2101 and FAT volume code. The backends own wiring,
  rail profiles, IRQ routing and storage transports.
- `waveshare/esp32-s3-touch-amoled-1.8/`: board pins, driver wrappers and
  resource init/rollback implementation.
- `waveshare/esp32-p4-wifi6-touch-lcd-3.5/`: ESP32-P4 pins, ST7796 SPI display,
  FT6336 touch, key input, AXP2101 power, ES8311 audio, SDMMC storage and the
  optional OV5647 camera backend (`board_camera.c`).
- `espressif/esp-mosaico/`: ESP32-S31 revision pin maps, CO5300 QSPI display
  and CST9220 touch, BMI270/BMM150 sensors, BQ27220 gauge and diagnostics,
  on-board SPI NAND media, the left DVP camera and the USB CDC console.
- `<vendor>/<board>/docs/documents.yaml`: the board's official document
  registry (source URL, revision, retrieval date, scope and redistribution
  state). PDFs are `link-only` by default; legally obtained local copies live
  under `docs-local/`, which is ignored by Git.
- `tests/host/`: display, PMU, RTC, IMU, audio, SDSPI, SDMMC and P4/Mosaico camera tests.
- `tests/device/` contains an optional standalone benchmark for the S3 and P4
  boards.
- `XPowersLib/src/`: pinned snapshot of the third-party PMU library.

## Integration and Configuration

The component manifest requires ESP-IDF 5.0 or later; the ESP32-P4 backend uses
the project's ESP-IDF 6.1 baseline. Add this directory to `EXTRA_COMPONENT_DIRS`
in the consuming project; this project uses:

```cmake
set(EXTRA_COMPONENT_DIRS layers/bsp)
```

`idf_component.yml` resolves `esp_io_expander` and `esp_lcd_sh8601` for the
ESP32-S3 board and `esp_lcd_st7796` for the ESP32-P4 board; the ESP-Mosaico
manifest requires `esp_lcd_co5300`, `esp_lcd_touch_cst9220`, `bmi270_sensor`,
`bmm150`, `spi_nand_flash`, `esp_cam_sensor`, `esp_sccb_intf` and `esp_tinyusb`.
`esp_lcd_touch_ft5x06` (S3/P4) and `esp_codec_dev` are shared. The consuming
project must also provide the local `mt_log` component. The S3 board enables
`IO_EXPANDER_ENABLE_GPIO_API_WRAPPER` so SDSPI can map EXIO7 to a virtual CS
GPIO. Configure and build one target at a time:

```sh
idf.py set-target esp32s3   # or esp32p4 / esp32s31
idf.py -DMT_BOARD=waveshare_esp32_s3_touch_amoled_1_8 \
       -DMT_PRODUCT=s3_reference build
```

`MT_BOARD` may be omitted while a target has exactly one registered backend;
`MT_PRODUCT` may be omitted to use the board's `MT_BOARD_DEFAULT_PRODUCT`.
The ESP-Mosaico target is `esp32s31`, with board ID `espressif_esp_mosaico`
and default product `mosaico_reference`.
Selecting a second board on the same SoC requires an explicit `MT_BOARD`.
The board type is restricted to its matching `IDF_TARGET`; an unregistered
target stops configuration.

On the ESP32-S3 board, audio wiring and calibration are board-level facts:
fixed I2S0, GPIO16/9/45/8/10, PA GPIO46 and 36 dB microphone gain (a 6 dB step of the
ES8311). At 30 dB a voice memo peaked around -33 dBFS, well below the same
device's synthesized playback; 42 dB closed the gap but also lifted the analog
interference that scales with that gain and left no headroom for the start-up
transient, so the board uses 36 dB and the recorder supplies the remaining
level digitally. The PCM format, volume, mute and target PA state are passed
in by the upper-layer runtime product configuration. After
`board_audio_init()` completes the PA stays off; `bsp_audio_start()` returns
`ESP_ERR_INVALID_STATE` when `bsp_audio_configure()` has not been called first.
Before a stream starts, volume and mute setters store the requested values.
During playback or recording, a failed codec write leaves both readback and
the next stream start at the last accepted setting.

Display transport configuration is a board-level profile and is not overridden
through Kconfig. The [S3 display profile](waveshare/esp32-s3-touch-amoled-1.8/board_display_profile.h)
sets 368 x 448 RGB565, 40 MHz QSPI, a 5-line transfer, a 44-line physical DMA
limit and queue depth 2, with PSRAM Direct DMA and TE sync disabled. 40 MHz is an empirical
project value, not a rate guaranteed by SH8601A preliminary Table 14; the
existing 80 MHz comparison showed insufficient benefit. Under ESP-IDF 6.1,
enabling non-TE Direct DMA has been observed to cause a blue line at the top and
GUI freeze, so no production or experimental entry point is kept. The P4
backend is fixed at 320 x 480 RGB565, 80 MHz 4-wire SPI, a 20-line transfer request and
20-line HAL DMA bound, queue depth 2, and PSRAM Direct DMA and TE disabled; 80 MHz is the
vendor reference clock and must be verified on hardware before enabling PSRAM
Direct DMA. The [Mosaico display profile](espressif/esp-mosaico/board_display_profile.h)
fixes 480 x 480 RGB565, 48 MHz 4-line QSPI, a 30-line transfer request and DMA
limit, queue depth 15 and 4-pixel horizontal and 2-pixel vertical flush
alignment. Partial refresh uses direct DMA from PSRAM. With `BOARD_LCD_TE_SYNC`
enabled by default, the board sends TEON (`0x35`, parameter 0) and uses GPIO43
falling edges and estimated transfer time to schedule writes between scans.
At startup and after resume, redraws bypass the wait while the panel is hidden.
The first two valid edges establish the scan period for visible updates.
If the signal stops, updates continue after a bounded wait. Once the period
is known, the next edge restores synchronization.

Line counts describe the requested SPI transfer size and the HAL contract.
IDF 6.1 rounds the bus transaction limit to DMA descriptor boundaries. Read
`spi_bus_get_max_transaction_len()` for the actual limit when budgeting
internal bounce buffers. A P4 request of 12,800 B gives 16,368 B, and a Mosaico
request of 28,800 B gives 32,736 B.

## ESP32-P4 board

The ESP32-P4-WIFI6-Touch-LCD-3.5 backend owns the display, touch, key input
and AXP2101 power telemetry:

| Function | Wiring and behavior | HAL/API |
| --- | --- | --- |
| ST7796 | 320 x 480 RGB565 over SPI2 at 80 MHz; MOSI GPIO20, SCLK GPIO21, CS GPIO23, DC GPIO26, RST GPIO27, backlight GPIO28 (LEDC, 5 kHz, brightness 0–255 mapped to duty 0–1023). The panel is initialized hidden and shown by the first `resume_commit`. SPI requests 20 rows at queue depth 2 | `BSP_CAPABILITY_DISPLAY`; `bsp_display_port_t.transport` exports SPI, 80 MHz, 1 data line, 20-line transfer/DMA limits and queue 2 |
| FT6336 | I2C SCL GPIO8 / SDA GPIO7 at 400 kHz, 20 ms transaction timeout, reset GPIO29, interrupt GPIO50; the interrupt stays disabled until the first visible frame | `BSP_CAPABILITY_TOUCH`; `bsp_display_get_port()->touch` |
| Keys | HOME on GPIO35 is active low. T2 inverts K1, so POWER on GPIO49 is active high with the external R29 pull-up; 20 ms sampling, 3-sample debounce, 1 s long press | `BSP_CAPABILITY_INPUT`; `bsp_hal_get_input()` |
| AXP2101 | I2C address `0x34` on SCL8/SDA7 at 200 kHz. The boot rails already power the SoC, C6 and panel, so the board profile leaves the rail table untouched and only configures the charger (50/200/25 mA, 4.1 V), battery detection, fuel gauge and the IRQ mask. The AXP IRQ is not routed to the P4; status bits are polled over I2C | `BSP_CAPABILITY_POWER`; `bsp_hal_get_power()`; `board_power_get_info()` / `board_power_poll_irq()` |
| ES8311 | I2S0 with MCLK GPIO13, SCLK GPIO12, DOUT GPIO9, LRCK GPIO10, DIN GPIO11; ES8311 on the shared I2C, PA enable on GPIO53 (NS4150B), 36 dB capture PGA. 16 kHz/16-bit stereo by default; the codec is shared through `esp_codec_dev` | `BSP_CAPABILITY_AUDIO`; `bsp_hal_get_audio()` |
| SDMMC | Slot 0, 4-bit, 20 MHz default (`max_freq_khz` up to 40 MHz); CLK GPIO43, CMD GPIO44, D0-D3 GPIO39-42; IO powered by the on-chip LDO4; no card-detect pin, the storage service mounts on demand. FATFS through VFS, formatting is opt-in | `BSP_CAPABILITY_SD`; `bsp_hal_get_sd()` |
| OV5647 (optional) | MIPI-CSI 2 lanes, sensor RAW10 1280 x 960 at 45 fps converted by ISP to RGB565. SCCB shares I2C0 (SCL GPIO8 / SDA GPIO7, 400 kHz, `init_sccb = false`, reset/pwdn `GPIO_NUM_NC`); MIPI D-PHY supply is on-chip LDO3 at 2500 mV (`dont_init_ldo = true`). Probe at `BOARD_INIT_STAGE_CAMERA` acquires LDO3, initializes esp_video CSI+ISP, opens `/dev/video0`, checks `V4L2_CAP_VIDEO_CAPTURE` and the sensor mode, and leaves streaming OFF. A missing sensor or ordinary probe failure rolls back cleanly and degrades without blocking BSP readiness; a cleanup error retains the remaining resources for retry and can fail the stage | `BSP_CAPABILITY_CAMERA`; `bsp_hal_get_camera()` returns NULL and the bit is clear when absent; `board_camera_is_available()` |
| Wake | GPIO35/49 are not RTC-capable and the P4 has no GPIO light-sleep wake source. `board_get_wakeup_descriptor()` reports no source, so `app_runtime` skips `system_pm_init` and keeps the app-manager screen-off path | `bsp_get_wakeup_descriptor()` |
| Missing | No IMU or RTC capability in this backend revision; `app_runtime` already degrades when those bits are absent | capability bits |

The connected ESP32-P4 is revision v1.3 (pre-3.0 silicon). The target selects
`CONFIG_ESP32P4_SELECTS_REV_LESS_V3`, a v1.0 minimum revision and the 360 MHz
CPU ceiling; an image built for rev >=3.0 is rejected by this chip at flash
time. Revision <3.0 and >=3.0 are mutually exclusive in ESP-IDF.

A new board type must provide its own private display profile and HAL backend,
and restrict the board option with the corresponding `IDF_TARGET`. Its
`board.cmake` must also name `MT_BOARD_DEFAULT_PRODUCT`,
`MT_BOARD_DOCUMENTS`, `MT_BOARD_DEVICE_PANEL`, `MT_BOARD_DEVICE_PLATFORM`,
`MT_BOARD_SYSTEM_PM_SUPPORTED`, `MT_BOARD_HOSTED_RADIO` and
`MT_BOARD_RADIO_SUPPORTED`, and a matching `docs/documents.yaml` must record
the official document sources. Component dependencies may only be selected per
target or by manifest rule; `REQUIRES`/`PRIV_REQUIRES` must not be changed
through `CONFIG_BOARD_TYPE_*`. An unregistered target must stop configuration
and must not fall back to this board's backend.

## ESP32-S3 board

| Function | Current wiring and behavior | HAL/API |
| --- | --- | --- |
| QMI8658C | I2C address `0x6b`; EXIO6 is INT1, polled in task context. One 20-byte burst reads status through gyro data; requests 100 Hz, +/-4 g, +/-64 dps by default | `BSP_CAPABILITY_IMU`, `bsp_hal_get_imu()`; `configure`, `read`, `set_enabled`, `get_interrupt_level` |
| ES8311/NS4150B | ES8311 is configured over the shared I2C and the I2S link is full-duplex; NS4150B is powered from 3.3 V, the 150 kOhm input resistor corresponds to 6.02 dB gain, and GPIO46 controls the PA. The PA pin is owned only by the BSP: the ES8311 configuration uses `pa_pin` of -1, otherwise the codec would re-run `gpio_config()` on the same pin during `ES_PA_SETUP` | `BSP_CAPABILITY_AUDIO`, `bsp_hal_get_audio()` and `bsp_audio_*`; supports configuration, start/stop, read/write, volume, mute and PA |
| SD | SDSPI uses SPI3, MOSI/MISO/CLK are GPIO1/3/2, EXIO7 acts as the active-low CS through a single-pin GPIO wrapper, default 20 MHz | `BSP_CAPABILITY_SD`, `bsp_hal_get_sd()`; mount/unmount and mount-state query |
| AXP2101 | EXIO5 is the active-low IRQ; polling acknowledges the sampled bits | `BSP_CAPABILITY_POWER`, `bsp_hal_get_power()`; `get_info` and `poll_irq` |
| PCF85063 | EXIO3 is the active-low RTC_INT; probe preserves STOP, test and hour mode. UTC writes verify calendar bytes while stopped before restarting. Repeating alarms support query and clear | `BSP_CAPABILITY_RTC`, `bsp_hal_get_rtc()`; `alarm_configure/disable/get_status/clear/poll_interrupt` |
| AMOLED TE | The panel TE is wired to GPIO13, but no valid edges have been detected on hardware so far, so the board profile keeps it disabled. SPI requests 5 lines (3,680 B) at queue depth 2 with PSRAM direct DMA off. Draw-buffer sizing and the render strip policy belong to the display adapter consumer | `bsp_display_port_t.transport` exports QSPI, 40 MHz, 4 data lines, 16 bpp, transfer and DMA line counts; `te` exports only the sync state, GPIO and edge |

The default AXP2101 profile matches the schematic: DCDC1/2/3/4 at
3.3/0.9/1.2/1.8 V with DCDC5 off; ALDO1/2/3/4 at 3.3/3.3/3.0/1.8 V; BLDO1/2 at
1.2/2.8 V; CPUSLDO at 1.2 V; DLDO1/2 off. Charge parameters are 50 mA
precharge, 200 mA constant current, 25 mA termination and a 4.1 V target, with
battery detection, Gauge, main-battery charging and battery/VBUS/power-key/
charge-status IRQs enabled.

## ESP-Mosaico (ESP32-S31) board

The ESP-Mosaico backend selects its pin map from the 16-bit
`ESP_EFUSE_USER_DATA` hardware revision: `0x0100` (V1.0) and `0x0102` (V1.2).
Any other revision returns `ESP_ERR_NOT_SUPPORTED` before GPIO setup. The
official V1.0 and V1.2 guides are registered in
`espressif/esp-mosaico/docs/documents.yaml`.

For both revisions, [board initialization](espressif/esp-mosaico/board_init.c)
sets the shared L1 data cache to round-robin arbitration with
`CACHE_LL_PRELOAD_AFTER_FETCH`. Releasing the bus after each request lets
both cores access PSRAM during sustained display traffic. This policy
persists across display sleep and leaves the CPU bus timeout enabled.

| Revision | LCD CLK/RST | I2C SDA/SCL | Codec power | Status LED |
| --- | --- | --- | --- | --- |
| `0x0100` (V1.0) | GPIO44/42 | GPIO0/1 | GPIO56 | GPIO3 |
| `0x0102` (V1.2) | GPIO42/44 | GPIO56/3 | none | none |

The backend owns one native IDF `I2C_NUM_0` master. Touch, audio, the
gauge, BMI270 and both magnetometers use that master at 400 kHz. Teardown
releases media, audio, sensors, input and display before deleting the bus.

| Function | Wiring and behavior | HAL/API |
| --- | --- | --- |
| CO5300 | SPI3 data GPIO36/51/35/9, CS GPIO50. GPIO60 ramps the shared expansion rail over 50 ms and stays low through the PWM-to-GPIO handoff before I2C starts. Failed cleanup can be retried. CPU light sleep keeps GPIO60 low and both reset and CS high. Screen suspend commits after Sleep In succeeds. Sleep Out prepares the hidden panel for the first full frame. | `bsp_display_port_t`, `bsp_hal_get_screen()` |
| CST9220 | I2C address `0x5a`, GPIO6 interrupt, 0–479 on both axes. Touch shares LCD reset. The IRQ stays gated until resume commit and is excluded from wake sources. | `BSP_CAPABILITY_TOUCH` |
| Keys | AI (GPIO7) reports HOME. BOOT (GPIO61) reports logical POWER at runtime and selects download mode at power-on. SAM8108 handles the physical POWER button. | `bsp_hal_get_input()` |
| Power | BQ27220 at `0x55` samples voltage, state of charge and signed current. GPIO57 is open drain and requests shutdown when low. | `bsp_hal_get_power()` |
| BMI270 | `0x69`, 100 Hz, ±4 g, ±2000 dps. The driver polls data-ready bits because GPIO2 is shared. Wrist wake runs the accelerometer at 50 Hz with the gyroscope off. | `bsp_hal_get_imu()` |
| Diagnostics | Two BMM150 devices at `0x11` and `0x12` sleep between sessions. They run at 20 Hz with regular repetitions. Each poll checks both data-ready flags independently. The driver checks raw overflow codes before compensating the same burst and flags each affected sensor in the return mask. Valid vectors are finite, nonzero and within ±1300 µT on X/Y and ±2500 µT on Z. Individual axes may be zero. Neither board revision polls a PMU interrupt. Timed self-tests drive the motor and the V1.0 LED on GPIO3. | `bsp_power_ops_t.diagnostics` |
| Motor | GPIO8 uses 5 kHz, 10-bit LEDC PWM. Each 1–180 ms pulse has an independent cutoff. A 0/0 request cancels it. | `bsp_power_ops_t.motor_pulse` |
| ES8311 | `0x19`, I2S MCLK54/BCLK37/LRCK49/DOUT52/DIN40, PA GPIO45 | `bsp_hal_get_audio()` |
| SPI NAND | SPI2 QIO at 40 MHz, CLK20, CS23, IO0–3 on GPIO21/22/25/24. Set `BOARD_NAND_CLOCK_HZ` in `board_nand.c` to 20000000 for 20 MHz. | `bsp_hal_get_media()` |
| Left H2 camera | D0–D7 on GPIO16/15/33/4/14/12/18/13, VSYNC55, DE19, PCLK17. RESET53 is active low, PWDN48 active high, flash GPIO34 open drain active low. | `bsp_hal_get_camera()` |
| USB CDC | The 16 KiB TinyUSB log buffer reserves 384 bytes for the runtime startup result. Output waits 100 ms after a control line change to allow the host to flush its input queue on open. A timed RTS/DTR sequence selects ROM download. A separate CDC restart request boots the application. DTR signals an open console. An idle console detaches on light-sleep commit and reconnects on return. | `bsp_usb_console.h`, `bsp_power_ops_t` |

`bsp_hal_get_camera_left_connector()` returns `H2` on Mosaico even when the
slot is empty. Boards without that connector return `NULL`. The registered
camera operations report the maximum capture rate in `max_fps`.

Both CoreBoard revisions accept either [camera PCB](https://docs.espressif.com/projects/esp-dev-kits/zh_CN/latest/esp32s31/esp-mosaico/user_guide_camera.html).
V1.0 shares I2C0. V1.2 opens I2C1 for the slot. Both use SDA0/SCL1.
Before claiming camera pins the BSP checks the EEPROM at `0x50`, type
`0x07` and all three CRCs. The sensor driver checks the chip ID at
`0x3c` (OV3640, camera V1.2, 24 MHz) or `0x68` (SC101IOT, camera V1.4,
20 MHz). The oscillator is on the module. D2 and flash share the USB
Serial/JTAG pads. Application CDC uses the independent USB HS OTG port.

`start()` configures both sensors for 640 x 480 UYVY. OV3640 runs at 30 fps.
SC101IOT uses the 1280 x 720 timing at 25 fps and crops to a centered VGA
window on the sensor. If the driver omits that mode, the BSP selects VGA
at 15 fps. The BSP reads back the crop registers on page 1 after programming
the window. In both SC101IOT modes it clears the two low bits of register
`0x40` on page `0x36` for zero PCLK delay and verifies the result. A register
error or mismatch stops startup before DVP begins.

The IDF 6.1 DVP controller uses VSYNC for EOF and reserves one extra row for the DMA
tail. The public frame contains only the active 480 rows. Two buffers and
the controller's backup keep DMA off the single borrowed frame. The driver
discards startup frames and checks a sentinel in the unused right margin
for incomplete transfers. `stop()` turns off the light, resets the sensor
and drains the borrow before deleting the controller. A stop timeout keeps
the buffers available for release and retry.

The BQ27220 reader checks each standard command before publishing a sample.
When current is positive and BatteryStatus reports neither discharge nor
full charge, the reader confirms charge mode with GaugingStatus (0x0056).
Its DSG bit distinguishes relaxation from charging. A failed transfer or
invalid command echo, length or checksum invalidates the sample. An absent
battery reports −1 percent.

The [V1.0](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s31/esp-mosaico/user_guide_v1.0.html)
and [V1.2](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s31/esp-mosaico/user_guide.html)
boards declare `gauge_design_mah = 65`. At startup the BSP checks the cell,
gauge identity and active CEDV profile. It migrates the 3000 mAh TI default,
the 80 mAh interim profile and their earlier 65 mAh variants in BQ27220 RAM.
The [Espressif cell characterization](https://github.com/esp-mosaico/esp-mosaico-bsp/blob/6f4feff37dc2b789b8554536d6377999783ce1dc/components/esp-mosaico-bsp/onboard/battery.c)
provides the fixed discharge thresholds, open-circuit voltage curve, current
thresholds, 6 mAh near-full window and 75 mAh initial full charge capacity (FCC).
The BSP verifies each block and commits the configuration, FCC and 65 mAh
design capacity together last. The calibrated profile retains learned FCC
across host resets unless it is zero or exceeds the initial FCC. Unknown
profiles are skipped. See [TI SLUUBD4A](https://www.ti.com/lit/ug/sluubd4/sluubd4.pdf),
sections 1.1, 3 and 6.1.

The optional `read_gauge` returns per-word readings of remaining, full and design
capacity in mAh, signed average current and power, time to empty and full,
internal chip temperature in tenths of a degree C, cycle count and health.
A time value of 65535 means unavailable, and positive current flows into the
battery. An enumerated USB host provides
evidence of VBUS. The gauge alone cannot distinguish a fully charged cell
on a wall charger from an idle cell.

R28 and R29 are 100 kΩ on both revisions. The NS4150B gain of 300 kΩ / 100 kΩ
is 9.54 dB. The ES8311 gain calculation uses 3.3 V for both supplies to
leave headroom on battery power. The microphone uses the ADC without the
DAC reference. AI on GPIO7 and optional BMI270 wrist detection on GPIO2 use
EXT1 wake. BOOT on GPIO61 uses digital GPIO light-sleep wake. All three
inputs are active low. The driver
checks the latched wrist status to distinguish the BMI270 from the two
BMM150s sharing GPIO2.

Mosaico waits for low-level key interrupts between presses and samples at
20 ms during debounce and hold. Deep sleep holds GPIO60 low and GPIO57
released. On wake the BSP reads the latched BMI270 status before sensor
initialization. With LP Core support enabled, the optional
`CONFIG_MOSAICO_LP_WRIST_FILTER` uses a low level on GPIO2 to wake the
LP Core. It samples GPIO2 again after 8 ms and wakes the main CPU only
if the line is still low. If the filter fails to start, GPIO2 falls back
to EXT1. AI remains on EXT1.

## Shared device behavior

The S3 and P4 boards configure and read back the AXP2101 hardware power-off threshold
of 10 seconds during PMU initialization. A configuration error logs a warning
and preserves telemetry. The optional `bsp_power_ops_t.power_off` requests
software shutdown while the PMU and its I2C bus are live.

All backends use 400 kHz for ES8311 control to shorten the startup register
burst on the shared I2C bus. The BSP reuses the control handle from first
use to audio deinitialization so track changes can release I2S resources
while a sensor owns the bus. The BSP starts both I2S channels with the PA off
before opening the codec. The codec driver stops both channels to configure
the format. The BSP verifies TX and RX are running before applying the PA
setting and disables only running channels during rollback.

The input worker blocks after acknowledging sleep and suppresses keys held
across startup or resume until release. S3 retries failed POWER reads after
1 s while HOME keeps polling every 20 ms. A gap cancels the press until three
released samples. Only an outstanding DOWN receives UP, with no new CLICK or
LONG_PRESS. Resume resets the retry delay and restarts the three-sample
release check for an interrupted press. Each handler registration receives
UP, CLICK and LONG_PRESS only for keys whose DOWN it received. Unregistering
discards ownership even when the same handler and context register again.

On S3, TCA9554 direction and output
updates share a device mutex. After a write error the next update reads both
registers back. The CS wrapper maps its single pin to EXIO7. Input level
sampling retries a bus timeout once, releasing the mutex between attempts.
Output updates and PMU IRQ acknowledgement remain single attempts.

PCF85063 checks the calendar and clock mode under the same lock before arming
an alarm. STOP, OS, test mode, 12-hour mode and invalid dates prevent arming
without changing the alarm. Status, disable and clear remain available.

AXP2101 telemetry uses two reads plus a percentage read when applicable.
When available, telemetry exposes charge phase, full state, PMU die
temperature and system and VBUS rail voltages.
IRQ polling locks the device across the snapshot and write-one-to-clear
acknowledgement. Unconfirmed events remain pending for the next poll.

On S3 and P4, SD `/sdcard`, at most 5 files and a 16 KiB allocation unit are
passed in by the root runtime product configuration. Normal init/start never
requests a format; only an explicit, generation-matched recovery initiated by
the upper layer may rebuild the partition and format after `FR_NO_FILESYSTEM` /
`FR_INT_ERR`. Recovery on a healthy mount does not erase files.

S3 and P4 accept absolute mount paths of 2–13 bytes with no trailing slash.
IDF 6.1 FatFs truncates longer lookup keys. A repeated mount must match the
path, effective file limit and allocation unit. The recovery flag only applies
to a new mount. While unmounted or awaiting cleanup, the path is NULL and a
capacity query with valid outputs returns ESP_ERR_INVALID_STATE.

S3 and P4 share diskio, FatFs and VFS ownership. S3 owns the SPI bus,
SDSPI device and virtual CS. P4 releases SDMMC slot 0, DAT3 and LDO4,
leaving the Hosted transport on slot 1 intact. If slot creation fails, P4
releases only a newly created, still empty controller. A failed slot removal
leaves slot ownership uncertain. On retry a nonempty host is queried for
slot 0 specifically. An inconclusive query retains DAT3 and LDO4. The runtime
serializes Hosted and SD lifecycle changes. Active formatting uses
`f_mount(NULL)` → `f_mkfs()` → `f_mount()` → capacity re-check; a recovery
rebuild additionally calls `f_fdisk()` first. Formatting is reported successful
only when the remount succeeds and the capacity is readable and non-zero.
Format or unmount failure clears the mounted state. Cleanup retries resume
at outstanding resources. IDF 6.1 consumes the FAT context when unregistering
its VFS path, so the volume releases that registration once.

Mosaico uses the media contract through `bsp_media_ops_t` and sets
`BSP_CAPABILITY_NAND`; the mount path is fixed at `/media`. A non-formatting
mount reads the logical page-0 header and leaves NAND untouched when no valid
committed volume exists (`ESP_ERR_NOT_FOUND`). Initialization erases the whole
device except bad blocks and requires a confirmed format request (`format()` on a
mounted volume or a first mount with `format_if_mount_failed`). An NVS flag
blocks normal mounts until a test file and the new header pass readback. A temporary task with a
4096-byte internal RAM stack accesses the flag in NOR flash so callers can run
on PSRAM stacks. Task creation and NVS errors abort the operation. Unmount syncs
the volume and releases the VFS path, diskio drive, blockdev handles, SPI
device and SPI2 bus in order.

## HAL Usage Constraints

Call `bsp_init()` first, then query capabilities through
`bsp_get_capabilities()`. Display, touch and input are required for successful
initialization; a failed RTC, PMU, IMU or audio initialization and an ordinary
camera probe failure do not prevent the BSP from becoming ready (camera cleanup
errors retain resources for retry and can fail initialization). `BSP_CAPABILITY_SD`
on S3/P4 means the board supports the SD transport; `BSP_CAPABILITY_NAND` on
Mosaico exposes the fixed `/media` SPI NAND volume through
`bsp_hal_get_media()`. Consumers must still handle a missing card or a failed
mount; on Mosaico an absent, foreign or torn volume header fails mount without
modifying NAND. Check the matching capability bit and `is_available()` before
using optional features, and call `bsp_deinit()` only after every consumer has
stopped.

`bsp_display_get_port()` and `bsp_hal_get_*()` return borrowed objects; the
display port is held exclusively by the BSP lifecycle owner (`app_runtime`)
through `bsp_display_acquire()` (only one holder at a time), and other
components consume the port under that lease and must not acquire it
themselves. On shutdown, use `bsp_display_release_and_deinit()` to release the
lease and shut down the BSP atomically, so no new acquisition can be inserted
between the release and `bsp_deinit()`; if any consumer still holds the lease,
`bsp_deinit()` returns `ESP_ERR_INVALID_STATE` and logs the holder name. The
other operation tables offer no lifecycle lease: they must not be retained or
used before initialization completes, after deinit begins, or after deinit
completes.

The optional camera (`bsp_hal_get_camera()`, `BSP_CAPABILITY_CAMERA`) probes only
during `bsp_init()` and starts streaming only when `start()` is called. Check the
capability bit, a non-NULL operation table and `is_available()` before use, and
stop all consumers before `bsp_deinit()`; never create or delete the shared I2C0
bus through the camera API.

On P4, `start()` maps three MMAP buffers into an RGB565
1280 x 960 stream (`ESP_ERR_NO_MEM` on buffer/REQBUFS `ENOMEM`, other failures as
`ESP_FAIL`, unexpected G_FMT geometry/format as `ESP_ERR_INVALID_RESPONSE`).
`acquire_frame()` borrows one frame view owned by the BSP: at most one frame may
be outstanding (`ESP_ERR_INVALID_STATE` on a duplicate borrow, while stopped or
while stopping), `timeout_ms = 0` performs one poll (`ESP_ERR_TIMEOUT` when no
frame arrives), and a frame flagged `V4L2_BUF_FLAG_ERROR` or with invalid size
is requeued and reported as `ESP_ERR_INVALID_RESPONSE`. The `data` pointer and
metadata stay owned by the BSP and are valid only until `release_frame()` returns
that exact frame (matching sequence and pointer; a wrong or stale frame returns
`ESP_ERR_INVALID_STATE` and the borrow remains held). Do not free `data` or use
it after release; successful release clears the frame struct.

`stop()` sets a stop request that cancels a concurrent `acquire_frame()` (it
returns `ESP_ERR_INVALID_STATE`; an arriving frame is requeued) and waits up to
200 ms for an outstanding borrowed frame to be returned. `release_frame()` is
still allowed during a pending stop. If the holder does not return in time,
`stop()` returns `ESP_ERR_TIMEOUT` without calling `STREAMOFF` or releasing the
buffer pool, and resources stay owned; after the holder returns the frame, retry
`stop()` to finish `STREAMOFF` and buffer release. A failed `STREAMOFF` or pool
release (`VIDIOC_REQBUFS` count 0) is likewise retried by calling `stop()` again;
failed close, esp_video deinit or LDO release in `board_camera_deinit()` keeps
the remaining dependent resources for a later `board_camera_deinit()` retry. The
board releases the camera before deleting the shared I2C0 bus.

The screen operations implement only the board-level phase and do not
synchronize upper-layer consumers. Before calling `suspend()`, stop the
touch/display consumers, pause the render worker, and drain SPI/DMA through the
panel IO fence. On resume, call `resume_prepare()` first, then resume rendering,
force a full refresh and complete the fence, and finally call `resume_commit()`
to show the panel and restore touch. Input task sleep is paired as
`prepare_sleep -> complete_sleep`.

On S3, EXIO3/5/6 are not wired directly to ESP32 GPIOs and can only be polled through
the TCA9554 in task context; they cannot be registered as RTC GPIO wake
sources. Touch wake is not implemented and GPIO21 is not in the wake
descriptor. The S3 wakes from light sleep on the active-low HOME button on GPIO0.

## Host Tests

Run the BSP suite from the project root:

```sh
cmake -S layers/bsp/tests/host -B /tmp/bsp-host -G Ninja
cmake --build /tmp/bsp-host
ctest --test-dir /tmp/bsp-host --output-on-failure
```

The suite covers the fixed display transport profile, display state/sleep, the
AXP2101 callback and default profile, QMI8658C conversion and EXIO6 polling,
PCF85063 alarms and EXIO3, ES8311 format/lifecycle, TCA9554 concurrent updates, P4 PWM and rollback,
input sampling gaps and task handshakes, alarm restoration, and fault injection
for SDSPI and SDMMC mount, format and cleanup. `board_p4_test` also builds
`board_camera.c` with `MT_BOARD_HAS_CAMERA=1` and, for that source file only,
maps `open`/`close`/`ioctl`/`mmap`/`munmap` onto private doubles in
`camera_fakes/` backed by Linux `videodev2.h` plus LDO, esp_video and semaphore
shims (libc itself is not overridden). It covers optional probe absence and
mode mismatches, `BOARD_INIT_STAGE_CAMERA` fault injection, capability
registration and post-registration rollback, release order with I2C0 deleted
last, start/stop cycles, bad frames and timeout, duplicate borrow and wrong
release, held-frame stop timeout with return-and-retry, cancellation during
acquire, REQBUFS/STREAMON/STREAMOFF/pool release failure retries, and step-by-step
close/video/LDO deinit retries with resource balance. Its own tests do not
exercise the display adapter of a
consuming component; that adapter's suite is responsible for the TE-off partial
path and the transport descriptor mapping it consumes.

The Mosaico fixtures cover both pin maps, unknown revisions, cache policy, rail and touch
failures, panel visibility and brightness, AI and BOOT wiring, ES8311 parameters and
lifecycle, BMI270 and both BMM150 readouts and failures, CDC sequences,
log retention and NAND header and NVS marker handling. BQ27220 tests
exercise capacity migration, delayed readback, learned capacity retention,
host resets during setup and a timeout at each I2C transfer.
Camera tests exercise EEPROM validation, both SCCB drivers, GPIO ownership,
SC101IOT format preference, recovery from register and readback errors,
short DVP frames, borrowed-frame isolation, failed starts and teardown retries.

A separate ESP-IDF Linux test runs the production media code over a
128 MiB emulated NAND with Dhara, FatFs and VFS. In a Linux IDF shell with
libbsd development headers and libraries installed, run the following
from the project root.

```sh
cd layers/bsp/tests/nand
idf.py -DIDF_TARGET=linux build
build/mosaico_nand_test.elf
```

It checks that a foreign image stays unchanged, skips a marked bad block,
injects failures around erase and commit, remounts a UTF-8 file and
rejects a damaged FAT boot sector or volume header without writing.
Two sequential recording-sized files exercise 30 minutes of stereo PCM
each at 16 kHz and 16 bits per channel. The test rewrites each header,
syncs, renames, remounts, verifies every byte and checks that deletion
restores the available space. A third stream fills the volume, checks the
short write and `ENOSPC`, rewrites the header and verifies the retained
length and tail after remount. The emulator substitutes the SPI device and
NVS initialization marker.

Hardware checks on both Mosaico revisions include cold boot, partial
refresh and touch at the edges, AI and BOOT wake, record and playback, power
readings, IMU axes, two magnetic field readings, motor pulse, NAND
remount and CDC re-enumeration. V1.0 also has an LED pulse test.
For each camera PCB check cold detection, image orientation and color,
flash timing, mirror, PNG playback, repeated open/close and USB restart
while previewing. Repeat boot with H2 empty.

On Waveshare boards display verification includes the
GPIO13 TE pulse, full-screen/partial refresh and repeated screen-off/wake; IMU
requires checking rest values, axes, ODR and INT1; audio requires checking
record/playback, sample format, volume/mute and PA; SD requires checking card
insertion, read/write, unmount and failure retry; RTC/PMU/low power requires
checking alarm/IRQ clearing, battery/VBUS telemetry, charge parameters and
GPIO0 active-low wake. Camera hardware checks require booting with and without
the OV5647 attached, confirming absent-sensor degradation without blocking BSP
init, checking 1280 x 960 RGB565 image geometry/colors and frame return, and
repeating stream start/stop and deinit with the shared I2C bus and SDMMC active.

## Standalone board benchmark

In a disposable project copy, add `esp_driver_spi esp_driver_i2s esp_driver_i2c
esp_driver_gpio sdmmc` to `main/CMakeLists.txt` under `PRIV_REQUIRES` and append
`include("${PROJECT_DIR}/layers/bsp/tests/device/bench.cmake")` at the end.
With the board and product configured, run the following in that copy.

```sh
idf.py -DBENCH_BASE_ONLY=ON -DBENCH_SECONDS=120 -DBENCH_TEST_CARD=OFF reconfigure
python3 tools/agent/mt.py build idf
```

This image replaces application startup. It measures 1,000 input pause/resume
pairs, I2S allocation, four DMA profiles, 16 audio restarts, 100 display
cycles, DMA heap and fenced full-screen
transfers from PSRAM. Run 0 warms up for 30 s. Runs 1–3 report microseconds,
with PMU reads timed separately every tenth frame. These timings exclude UI
rendering. `BENCH_BASE_ONLY=OFF` sweeps SPI requests and queue depths. The last
profile also sets the PMU to 400 kHz. Cache options persist across builds.

On S3 the first profile also logs the wake descriptor and requests 201 IMU
samples at 10 ms intervals. The sensor timestamp, ready flags and EXIO6
levels help distinguish bus errors from repeated data. If the RTC calendar
is valid and the alarm and EXIO3 are idle, the test programs a seconds alarm,
checks the pin and pending flag, then disables the alarm, restores the five
saved match bytes and verifies the idle state. Failed restoration stops the
sweep after three attempts and logs the saved bytes. If all matches were
disabled, the test checks again after the display runs. An existing pending
alarm is left untouched. The test never writes the calendar. Input pauses
exercise the task handshake only.

`BENCH_TEST_CARD=ON` is for an authorized dedicated card with at least 2 MiB
free. The test exclusively creates `/sdcard/MTBENCH.TMP`, writes and verifies
512 KiB per block-size trial, and removes its file. It repeats during warm-up.
An existing file stops card testing. With the base profile only, P4 repeats
card transfers with the Hosted C6 link active after the display runs.
Formatting and failure injection run only on the host.

Each check reports PASS, FAIL or SKIP. The sweep keeps cumulative counts
across profiles. A failed check produces `sweep failed` even if cleanup or a
later check succeeds. Inspect skipped checks separately. After the sweep,
restore the regular product image and verify its boot identity.

## Third-Party Code

Do not modify `XPowersLib/src/`; upgrade the dependency and keep board-level
corrections in this repository's wrappers. The repository-wide rules for
ESP-IDF and `managed_components/` are in [`AGENTS.md`](../../AGENTS.md). The XPowersLib version, upstream commit and license
boundary are in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md). This
repository is MIT licensed.
