[English](README.md) | **简体中文**

# MicroTech BSP

本仓库是 MicroTech 的 ESP-IDF 板级支持组件，支持 **Waveshare ESP32-S3-Touch-AMOLED-1.8**、**Waveshare ESP32-P4-WIFI6-Touch-LCD-3.5** 和 **Espressif ESP-Mosaico（ESP32-S31）**。S3 后端为 368 x 448 SH8601 QSPI AMOLED、FT5x06 触摸、HOME/POWER 按键、TCA9554 扩展器、PCF85063 RTC、AXP2101 PMU、QMI8658C IMU、ES8311/NS4150B 音频和可移除 SD 存储提供统一 HAL。P4 后端提供 320 x 480 ST7796 SPI 显示、FT6336 触摸、HOME/POWER 按键、AXP2101 电源遥测、ES8311/NS4150B 音频、SDMMC 存储以及可选 OV5647 MIPI-CSI 摄像头探测（ISP RGB565 采集）。ESP-Mosaico 后端面向 CoreBoard V1.0 和 V1.2，提供 480 x 480 CO5300 QSPI AMOLED、CST9220 触摸、AI 和 BOOT 键、由 SAM8108 处理的 POWER 键、BQ27220 电量计、BMI270 IMU、两个 BMM150 磁力计、电机/状态 LED 诊断、可选 ES8311 音频、板载 SPI NAND FAT 卷、可选 H2 DVP 摄像头和 TinyUSB CDC ACM 串口控制台；无线不属本组件：P4 版型经板载 ESP32-C6 的 ESP-Hosted SDIO 链路使用 Wi-Fi 与 BLE，由根工程配置并初始化。

## 目录结构

- `include/bsp_hal.h`：公共 HAL，定义生命周期、能力位、显示端口及 screen/input/RTC/power/IMU/audio/SD/camera 操作表。
- `include/bsp_audio.h`：ES8311/NS4150B 音频路径的板级控制 API。
- `src/`：与具体开发板解耦的事务式 HAL 注册表。
- `waveshare/common/` 共享输入任务、按键消抖、音频流、电源生命周期、AXP2101 和 FAT 卷管理。引脚、供电配置、IRQ 接线和存储总线由各板后端管理。
- `waveshare/esp32-s3-touch-amoled-1.8/`：板级引脚、驱动封装和资源初始化/回滚实现。
- `waveshare/esp32-p4-wifi6-touch-lcd-3.5/`：ESP32-P4 引脚、ST7796 SPI 显示、FT6336 触摸、按键输入、AXP2101 电源、ES8311 音频、SDMMC 存储和可选 OV5647 摄像头后端（`board_camera.c`）。
- `espressif/esp-mosaico/`：ESP32-S31 版本引脚表、CO5300 QSPI 显示和 CST9220 触摸、BMI270/BMM150 传感器、BQ27220 电量计与诊断、板载 SPI NAND 媒体、左侧 DVP 摄像头和 USB CDC 控制台。
- `<vendor>/<board>/docs/documents.yaml`：板卡官方资料登记表（来源 URL、版本、获取日期、适用范围和再分发状态）。PDF 默认 `link-only`；合法获取的本地副本放在被 Git 忽略的 `docs-local/`。
- `tests/host/`：不依赖真机的显示、PMU、RTC、IMU、音频、SDSPI、SDMMC、P4 和 Mosaico 摄像头测试。
- `tests/device/` 包含 S3 和 P4 板可选的独立基准测试。
- `XPowersLib/src/`：固定版本的第三方 PMU 库快照。

## 集成与配置

组件清单要求 ESP-IDF 5.0 及以上；ESP32-P4 后端使用本项目的 ESP-IDF 6.1 基线。在调用工程中将本目录加入 `EXTRA_COMPONENT_DIRS`；本项目使用：

```cmake
set(EXTRA_COMPONENT_DIRS layers/bsp)
```

`idf_component.yml` 为 ESP32-S3 板解析 `esp_io_expander` 和 `esp_lcd_sh8601`，为 ESP32-P4 板解析 `esp_lcd_st7796`；ESP-Mosaico manifest 需要 `esp_lcd_co5300`、`esp_lcd_touch_cst9220`、`bmi270_sensor`、`bmm150`、`spi_nand_flash`、`esp_cam_sensor`、`esp_sccb_intf` 和 `esp_tinyusb`。`esp_lcd_touch_ft5x06`（S3/P4）和 `esp_codec_dev` 共用。调用工程还须提供本地 `mt_log` 组件。S3 板启用 `IO_EXPANDER_ENABLE_GPIO_API_WRAPPER`，供 SDSPI 将 EXIO7 映射为虚拟 CS GPIO。一次只配置并构建一个 target：

```sh
idf.py set-target esp32s3   # 或 esp32p4 / esp32s31
idf.py -DMT_BOARD=waveshare_esp32_s3_touch_amoled_1_8 \
       -DMT_PRODUCT=s3_reference build
```

当一个 target 只有一个已注册后端时可省略 `MT_BOARD`；省略 `MT_PRODUCT` 时使用板卡的
`MT_BOARD_DEFAULT_PRODUCT`。ESP-Mosaico 使用 `esp32s31` target、板型 ID
`espressif_esp_mosaico` 和默认产品 `mosaico_reference`。同一 SoC 存在第二个板型时必须显式指定 `MT_BOARD`。
板型只在其匹配的 `IDF_TARGET` 下可选；未注册 target 会停止配置。

在 ESP32-S3 板上，音频接线和校准属于板级事实：固定使用 I2S0、GPIO16/9/45/8/10、PA GPIO46 和
36 dB 麦克风增益（ES8311 的 6 dB 步进档位）。30 dB 时实测语音峰值约 -33 dBFS，
明显低于同机合成播放；42 dB 虽能补足电平，但会把同样随该增益放大的模拟干扰
一并抬高并吃掉起录瞬态的余量，故取 36 dB，其余电平由录音侧的数字增益补足。
PCM 格式、音量、mute 和目标 PA 状态由上层运行时产品配置传入。
`board_audio_init()` 完成后 PA 保持关闭；未先调用 `bsp_audio_configure()` 时
`bsp_audio_start()` 返回 `ESP_ERR_INVALID_STATE`。
音频流启动前，音量和静音设置会保存到配置中。录放期间若编解码器写入失败，
读回值和下次启动音频流时使用的值均保持为上次成功设置的值。

显示传输配置属于板级 profile，不通过 Kconfig 覆盖。[S3 显示配置](waveshare/esp32-s3-touch-amoled-1.8/board_display_profile.h)固定为
368 x 448 RGB565、40 MHz QSPI、5 行传输、44 行物理 DMA 上限、队列深度 2，
并关闭 PSRAM Direct DMA 和 TE 同步。40 MHz 是项目经验值，并非 SH8601A preliminary
Table 14 保证的频率；既有 80 MHz 对照收益不足。ESP-IDF 6.1 下启用非 TE Direct
DMA 已观察到顶部蓝线和 GUI 冻结，因此不再保留生产或实验配置入口。P4 后端固定为
320 x 480 RGB565、80 MHz 4-wire SPI、20 行传输请求和 HAL DMA 上限、queue depth 2，并关闭
PSRAM Direct DMA 和 TE；80 MHz 为厂商参考时钟，须在真机验证后再启用 PSRAM 直 DMA。
[Mosaico 显示配置](espressif/esp-mosaico/board_display_profile.h)固定为
480 x 480 RGB565、48 MHz 四线 QSPI，传输请求和 DMA 行数上限均为 30 行，
队列深度为 15。局部刷新区域水平按 4 像素、垂直按 2 像素对齐，DMA 直接读取 PSRAM。
默认启用 `BOARD_LCD_TE_SYNC`，初始化时发送参数为 0 的 TEON 命令（`0x35`）。
板级驱动根据 GPIO43 的下降沿和预计传输时间选择写入时机。
启动和唤醒时，面板点亮前的重绘跳过等待。驱动用前两个有效下降沿测出扫描周期，
用于点亮后的刷新。若信号丢失，等待超时后继续刷新。已测得周期时，
收到下一个有效下降沿即可恢复同步。

行数描述 SPI 传输请求和 HAL 约定。IDF 6.1 按 DMA 描述符边界向上取整。
估算内部中转缓冲区时可通过 `spi_bus_get_max_transaction_len()` 获取总线实际事务上限。
P4 请求 12,800 B 时，实际事务上限为 16,368 B。Mosaico 请求 28,800 B 时为 32,736 B。

## ESP32-P4 板型

ESP32-P4-WIFI6-Touch-LCD-3.5 后端持有显示、触摸、按键输入和 AXP2101 电源遥测：

| 功能 | 接线与行为 | HAL/API |
| --- | --- | --- |
| ST7796 | 320 x 480 RGB565，SPI2 80 MHz；MOSI GPIO20、SCLK GPIO21、CS GPIO23、DC GPIO26、RST GPIO27、背光 GPIO28（LEDC，5 kHz，亮度 0–255 映射至占空比 0–1023）。面板初始化后保持隐藏，首次 `resume_commit` 才显示。SPI 请求 20 行，queue depth 2 | `BSP_CAPABILITY_DISPLAY`；`bsp_display_port_t.transport` 导出 SPI、80 MHz、1 data line、20 行传输/DMA 上限和 queue 2 |
| FT6336 | I2C SCL GPIO8 / SDA GPIO7、400 kHz，事务超时 20 ms，复位 GPIO29，中断 GPIO50；首个可见帧前保持中断关闭 | `BSP_CAPABILITY_TOUCH`；`bsp_display_get_port()->touch` |
| 按键 | HOME 在 GPIO35 上低有效。K1 经 T2 反相，POWER 在 GPIO49 上高有效，由 R29 外部上拉；20 ms 采样、3 次消抖、1 s 长按 | `BSP_CAPABILITY_INPUT`；`bsp_hal_get_input()` |
| AXP2101 | I2C 地址 `0x34`，SCL8/SDA7、200 kHz。启动轨已为 SoC、C6 和面板供电，因此板级 profile 不重编程轨表，只配置充电（50/200/25 mA、4.1 V）、电池检测、电量计和 IRQ mask。AXP IRQ 未接 P4，状态位通过 I2C 轮询 | `BSP_CAPABILITY_POWER`；`bsp_hal_get_power()`；`board_power_get_info()` / `board_power_poll_irq()` |
| ES8311 | I2S0：MCLK GPIO13、SCLK GPIO12、DOUT GPIO9、LRCK GPIO10、DIN GPIO11；ES8311 挂在共享 I2C，PA 使能 GPIO53（NS4150B），采集 PGA 36 dB。默认 16 kHz/16-bit 立体声；通过 `esp_codec_dev` 共享 | `BSP_CAPABILITY_AUDIO`；`bsp_hal_get_audio()` |
| SDMMC | Slot 0、4-bit，默认 20 MHz（`max_freq_khz` 最高 40 MHz）；CLK GPIO43、CMD GPIO44、D0-D3 GPIO39-42；IO 由片内 LDO4 供电；无卡检测脚，由存储服务按需挂载。FATFS 通过 VFS，格式化需显式开启 | `BSP_CAPABILITY_SD`；`bsp_hal_get_sd()` |
| OV5647（可选） | MIPI-CSI 2 lane，传感器 RAW10 1280 x 960 @ 45 fps，经 ISP 输出 RGB565。SCCB 共用 I2C0（SCL GPIO8 / SDA GPIO7、400 kHz、`init_sccb = false`、reset/pwdn 为 `GPIO_NUM_NC`）；MIPI D-PHY 供电由片内 LDO3 2500 mV 提供（`dont_init_ldo = true`）。`BOARD_INIT_STAGE_CAMERA` 阶段探测获取 LDO3、初始化 esp_video CSI+ISP、打开 `/dev/video0`、检查 `V4L2_CAP_VIDEO_CAPTURE` 与传感器模式，并保持流关闭。缺摄像头或普通探测失败会干净回滚并降级，不阻塞 BSP 就绪；清理失败则保留剩余资源供重试，并可能导致该阶段失败 | `BSP_CAPABILITY_CAMERA`；缺失时能力位清零且 `bsp_hal_get_camera()` 返回 NULL；`board_camera_is_available()` |
| 唤醒 | GPIO35/49 不是 RTC IO，且 P4 无 GPIO light-sleep 唤醒源。`board_get_wakeup_descriptor()` 返回空，`app_runtime` 跳过 `system_pm_init`，保留 app-manager 的息屏路径 | `bsp_get_wakeup_descriptor()` |
| 缺失 | 本后端版本无 IMU 和 RTC 能力；`app_runtime` 在能力位缺失时已能降级 | 能力位 |

板载 ESP32-P4 为 revision v1.3（3.0 之前硅片）。target 选择
`CONFIG_ESP32P4_SELECTS_REV_LESS_V3`、最低 v1.0 revision 和 360 MHz CPU 上限；
按 rev >=3.0 构建的镜像会在该芯片上被拒绝烧录。ESP-IDF 中 rev <3.0 与
rev >=3.0 互斥。

新增板型必须提供独立的私有 display profile 和 HAL backend，并以对应 `IDF_TARGET`
限制板型选项。其 `board.cmake` 还必须声明 `MT_BOARD_DEFAULT_PRODUCT`、
`MT_BOARD_DOCUMENTS`、`MT_BOARD_DEVICE_PANEL`、`MT_BOARD_DEVICE_PLATFORM`、
`MT_BOARD_SYSTEM_PM_SUPPORTED`、`MT_BOARD_HOSTED_RADIO` 和
`MT_BOARD_RADIO_SUPPORTED`，并提供记录官方资料来源的
`docs/documents.yaml`。组件依赖只能按
target 或 manifest rule 选择，不能通过 `CONFIG_BOARD_TYPE_*` 改变
`REQUIRES`/`PRIV_REQUIRES`。未注册 target 必须停止配置，不得回退到本板后端。

## ESP32-S3 板型

| 功能 | 当前接线与行为 | HAL/API |
| --- | --- | --- |
| QMI8658C | I2C 地址 `0x6b`；EXIO6 为 INT1，任务上下文轮询，单次连续读取 20 字节状态与传感器数据；默认请求 100 Hz、+/-4 g、+/-64 dps | `BSP_CAPABILITY_IMU`、`bsp_hal_get_imu()`；`configure`、`read`、`set_enabled`、`get_interrupt_level` |
| ES8311/NS4150B | ES8311 通过共享 I2C 配置，I2S 全双工传输；NS4150B 由 3.3 V 供电，150 kOhm 输入电阻对应 6.02 dB 增益，GPIO46 控制 PA。PA 引脚只由 BSP 持有：ES8311 配置的 `pa_pin` 为 -1，否则 codec 会在 `ES_PA_SETUP` 时重新 `gpio_config()` 同一引脚 | `BSP_CAPABILITY_AUDIO`、`bsp_hal_get_audio()` 和 `bsp_audio_*`；支持配置、start/stop、read/write、音量、静音和 PA |
| SD | SDSPI 使用 SPI3，MOSI/MISO/CLK 为 GPIO1/3/2，EXIO7 经单引脚 GPIO wrapper 作为低有效 CS，默认 20 MHz | `BSP_CAPABILITY_SD`、`bsp_hal_get_sd()`；mount/unmount 和挂载状态查询 |
| AXP2101 | EXIO5 为低有效 IRQ；轮询时只确认快照中已读到的状态位 | `BSP_CAPABILITY_POWER`、`bsp_hal_get_power()`；`get_info` 和 `poll_irq` |
| PCF85063 | EXIO3 为低有效 RTC_INT；探测时保留 STOP、测试与小时模式，设置 UTC 时停钟并回读校验后再启动。支持重复日历 alarm、pending 查询和清除 | `BSP_CAPABILITY_RTC`、`bsp_hal_get_rtc()`；`alarm_configure/disable/get_status/clear/poll_interrupt` |
| AMOLED TE | 面板 TE 连接 GPIO13，但当前真机未检测到有效边沿，板级 profile 固定关闭。SPI 请求 5 行（3,680 B），队列深度 2，关闭 PSRAM 直 DMA。绘制缓冲尺寸与渲染条带策略属于显示 adapter 消费者 | `bsp_display_port_t.transport` 导出 QSPI、40 MHz、4 data lines、16 bpp、传输和 DMA 行数；`te` 仅导出同步状态、GPIO 与边沿 |

AXP2101 默认 profile 与原理图一致：DCDC1/2/3/4 为 3.3/0.9/1.2/1.8 V，DCDC5 关闭；ALDO1/2/3/4 为 3.3/3.3/3.0/1.8 V；BLDO1/2 为 1.2/2.8 V；CPUSLDO 为 1.2 V；DLDO1/2 关闭。充电参数为预充 50 mA、恒流 200 mA、终止 25 mA、目标 4.1 V，并启用电池检测、Gauge、主电池充电以及电池/VBUS/电源键/充电状态 IRQ。

## ESP-Mosaico（ESP32-S31）板型

ESP-Mosaico 后端从 16 位 `ESP_EFUSE_USER_DATA` 读取硬件版本：`0x0100`（V1.0）和
`0x0102`（V1.2）。其他版本在 GPIO 初始化前返回 `ESP_ERR_NOT_SUPPORTED`。官方
V1.0 与 V1.2 资料登记在 `espressif/esp-mosaico/docs/documents.yaml`。

两版主板都在[初始化](espressif/esp-mosaico/board_init.c)时通过
`CACHE_LL_PRELOAD_AFTER_FETCH` 为共享 L1 数据缓存设置轮询仲裁。
每次发出请求后即释放总线，让两个核心在持续刷屏时都能访问 PSRAM。
该策略在息屏期间保持生效，CPU 总线超时保护仍然开启。

| 版本 | LCD CLK/RST | I2C SDA/SCL | Codec 电源 | 状态 LED |
| --- | --- | --- | --- | --- |
| `0x0100`（V1.0） | GPIO44/42 | GPIO0/1 | GPIO56 | GPIO3 |
| `0x0102`（V1.2） | GPIO42/44 | GPIO56/3 | 无 | 无 |

后端持有一个原生 ESP-IDF `I2C_NUM_0` 主总线，触摸、音频、电量计、BMI270 和两颗 BMM150
通过该总线以 400 kHz 通信。卸载时依次释放媒体、音频、传感器、输入、显示，最后删除共享总线。

| 功能 | 接线与行为 | HAL/API |
| --- | --- | --- |
| CO5300 | SPI3 数据线 GPIO36/51/35/9，CS GPIO50。GPIO60 在 50 ms 内软启动共用扩展电源轨，启动 I2C 前从 PWM 切换到普通输出，切换期间保持低电平。资源释放失败后可重试。CPU 浅睡时 GPIO60 保持低电平，复位和 CS 保持高电平。Sleep In 成功后才算完成熄屏。Sleep Out 后写入完整首帧再点亮面板。 | `bsp_display_port_t`、`bsp_hal_get_screen()` |
| CST9220 | I2C 地址 `0x5a`，GPIO6 中断，两轴坐标均为 0–479。触摸与屏幕共用复位脚。熄屏时屏蔽触摸中断，显示恢复完成后重新开启。触摸不参与唤醒。 | `BSP_CAPABILITY_TOUCH` |
| 按键 | AI（GPIO7）上报 HOME，BOOT（GPIO61）运行时上报逻辑 POWER，开机时按住可进入下载模式。SAM8108 独立处理物理 POWER 键。 | `bsp_hal_get_input()` |
| 电源 | BQ27220 位于 `0x55`，采集电压、电量和带符号电流。GPIO57 为开漏输出，拉低请求关机。 | `bsp_hal_get_power()` |
| BMI270 | `0x69`，100 Hz，±4 g，±2000 dps。GPIO2 由多个传感器共用，驱动轮询数据就绪位。抬腕唤醒模式下关闭陀螺仪，加速度计以 50 Hz 运行。 | `bsp_hal_get_imu()` |
| 诊断 | 位于 `0x11` 和 `0x12` 的两个 BMM150 使用常规重复测量次数，工作时以 20 Hz 更新，每次轮询分别检查各自的数据就绪标志，采样结束后休眠。驱动先检查原始溢出码，再补偿同一次读取的数据，返回值的对应位标记溢出的传感器。有效磁场向量各分量有限，X/Y 在 ±1300 µT 内，Z 在 ±2500 µT 内。单轴可为零，全零向量无效。两版主板均无需轮询电源管理中断。马达与 V1.0 的 GPIO3 状态灯支持定时自检。 | `bsp_power_ops_t.diagnostics` |
| 马达 | GPIO8 使用 5 kHz、10 位 LEDC PWM，脉冲时长为 1–180 ms，由独立定时器截止。传入 0/0 取消脉冲。 | `bsp_power_ops_t.motor_pulse` |
| ES8311 | `0x19`，I2S MCLK54/BCLK37/LRCK49/DOUT52/DIN40，功放 GPIO45 | `bsp_hal_get_audio()` |
| SPI NAND | SPI2 QIO 40 MHz，CLK20，CS23，IO0–3 对应 GPIO21/22/25/24。将 `board_nand.c` 的 `BOARD_NAND_CLOCK_HZ` 设为 20000000 可切回 20 MHz。 | `bsp_hal_get_media()` |
| 左侧 H2 摄像头 | D0–D7 对应 GPIO16/15/33/4/14/12/18/13，VSYNC55、DE19、PCLK17。RESET53 低有效，PWDN48 高有效，补光灯 GPIO34 开漏低有效。 | `bsp_hal_get_camera()` |
| USB CDC | TinyUSB 的 16 KiB 日志缓冲区为启动结果预留 384 字节。控制线变化后延迟 100 ms 发送，给主机打开串口后清空接收队列留出时间。通过指定时序的 RTS/DTR 信号请求重启进入 ROM，另有独立的 CDC 命令用于软件重启应用。DTR 有效表示串口已打开。空闲串口在提交轻睡眠时断开，退出睡眠时重新连接。 | `bsp_usb_console.h`、`bsp_power_ops_t` |

`bsp_hal_get_camera_left_connector()` 在 Mosaico 上返回 `H2`，空槽时也可读取。
没有该插槽的板型返回 `NULL`。已注册的摄像头操作表通过 `max_fps` 提供最高采集帧率。

两版主板都支持两种[摄像头模块](https://docs.espressif.com/projects/esp-dev-kits/zh_CN/latest/esp32s31/esp-mosaico/user_guide_camera.html)。V1.0 共用 I2C0，V1.2 为扩展槽单独建立 I2C1，均使用 SDA0/SCL1。BSP 在占用摄像头引脚前读取地址 `0x50` 的 EEPROM，检查模块类型 `0x07` 和三段 CRC。驱动再读取芯片 ID，识别 `0x3c` 的 OV3640（摄像头板 V1.2，24 MHz）或 `0x68` 的 SC101IOT（摄像头板 V1.4，20 MHz）。模块自带晶振。D2 和补光灯复用 USB Serial/JTAG 引脚，应用 CDC 使用独立的 USB HS OTG 端口。

`start()` 将两款传感器的输出设为 640 x 480 UYVY。OV3640 为 30 fps。
SC101IOT 优先使用 1280 x 720 的 25 fps 时序，在传感器内居中裁剪到 VGA。
驱动未提供该模式时使用 15 fps 的 VGA 模式。BSP 设置裁剪窗口后会回读第 1 页的
窗口寄存器。两种 SC101IOT 模式都会将第 `0x36` 页中寄存器 `0x40` 的低两位清零，
把 PCLK 延时设为零后再回读确认。读写失败或回读不一致时会在启动 DVP 前退出。

IDF 6.1 DVP 控制器以 VSYNC 结束帧，额外预留一行容纳 DMA 尾部数据，交给调用方的帧仅含 480 行有效像素。两个缓冲区和控制器的备用缓冲区使 DMA 避开已借出的帧。驱动丢弃启动初期的帧，并检查裁剪区右侧的标记以识别未传完的帧。`stop()` 熄灭补光灯、复位传感器，等借出的帧归还后再删除控制器。停止超时时会保留缓冲区，待归还后重试。

BQ27220 驱动逐项检查标准命令的返回结果。当电流为正且 BatteryStatus 未标记放电或充满时，
驱动读取 GaugingStatus（0x0056）的 DSG 位，区分静置和充电。通信失败或回包的命令回显、
长度、校验和有误时上报无效样本，未检测到电池时电量为 −1。

[V1.0](https://docs.espressif.com/projects/esp-dev-kits/zh_CN/latest/esp32s31/esp-mosaico/user_guide_v1.0.html)
和 [V1.2](https://docs.espressif.com/projects/esp-dev-kits/zh_CN/latest/esp32s31/esp-mosaico/user_guide.html)
均声明 `gauge_design_mah = 65`。BSP 启动时确认电池存在，核对电量计型号和当前 CEDV 配置。
对于 TI 的 3000 mAh 出厂配置、乐鑫的 80 mAh 临时配置及两者衍生的旧版 65 mAh 配置，
BSP 在 BQ27220 的 RAM 中应用[乐鑫的电芯标定参数](https://github.com/esp-mosaico/esp-mosaico-bsp/blob/6f4feff37dc2b789b8554536d6377999783ce1dc/components/esp-mosaico-bsp/onboard/battery.c)，
包括固定放电截止阈值、开路电压曲线、电流阈值、6 mAh 的近满充学习窗口和 75 mAh 的初始满充容量（FCC）。
BSP 逐块回读校验，最后一起提交配置字、FCC 和 65 mAh 设计容量。
使用标定配置后，主机重启会保留学习到的 FCC，值为零或超过初始 FCC 时重新初始化。遇到未知配置则跳过。参见
[TI SLUUBD4A](https://www.ti.com/lit/ug/sluubd4/sluubd4.pdf) 第 1.1、3 和 6.1 节。

可选的 `read_gauge` 按字返回剩余、满充与设计容量（mAh）、
有符号平均电流与功率、放空与充满时间、芯片内部温度（0.1 °C 单位）、循环次数和健康度。
时间值为 65535 表示不可用，正电流表示流入电池。
USB 主机枚举成功表示已接入 VBUS。仅靠电量计无法区分充满后仍接充电器与电池处于空闲状态。

两版主板的 R28、R29 均为 100 kΩ，NS4150B 的增益为 300 kΩ / 100 kΩ，即 9.54 dB。
ES8311 的增益计算将两路供电均按 3.3 V 估算，以便电池供电时留出余量。
麦克风使用 ADC 输入，关闭 DAC 参考通道。GPIO7 的 AI 键与 GPIO2 的可选 BMI270 抬腕检测使用 EXT1 唤醒，GPIO61 的 BOOT 键使用数字 GPIO 轻睡眠唤醒，三者均为低电平有效。驱动读取 BMI270 锁存状态，区分抬腕与共用 GPIO2 的两颗 BMM150 的中断。

Mosaico 按键空闲时等待低电平中断，消抖和按住期间每 20 ms 采样。深睡眠保持 GPIO60 为低电平、GPIO57 为释放状态。唤醒后 BSP 在传感器初始化前读取 BMI270 锁存状态。启用可选的 `CONFIG_MOSAICO_LP_WRIST_FILTER` 后，GPIO2 低电平会唤醒 LP Core。LP Core 在 8 ms 后再次采样 GPIO2，仍为低电平时才唤醒主核。滤波程序启动失败时，GPIO2 回退到 EXT1。AI 键继续使用 EXT1。

## 共用设备行为

S3 与 P4 板均在 PMU 初始化时配置并读回 AXP2101 的 10 秒硬件长按关机阈值。
配置失败时记录警告并保留遥测功能。可选的 `bsp_power_ops_t.power_off` 在 PMU
和 I2C 总线可用时请求软件关机。

各后端均以 400 kHz 访问 ES8311，缩短启动时连续配置寄存器占用共享 I2C 总线的时间。
从首次使用到音频反初始化，BSP 复用同一个 I2C 控制句柄，传感器占用总线时也能
在切歌时释放 I2S 资源。BSP 在功放关闭时启用 I2S 的 TX 和 RX，再打开编解码器。编解码器驱动会先停用两个
通道以配置音频格式。BSP 确认两个通道均在运行后再应用功放设置，回滚时只停用
正在运行的通道。

输入任务确认暂停后阻塞等待。启动或恢复时已按住的按键须先释放才会上报新事件。
S3 的 POWER 读取失败后每秒重试，HOME 仍每 20 ms 采样。采样中断会取消本次按压，
连续三次确认释放才恢复正常判断。已发出 DOWN 时仅补 UP，不再发 CLICK 或 LONG_PRESS。
恢复输入任务时重置重试等待时间，并对中断的按压重新连续采样三次确认释放。
每次注册的回调只接收本次已收到 DOWN 的按键所产生的 UP、CLICK 和 LONG_PRESS。
注销会清除各按键的归属，即使随后用同一回调和上下文重新注册也不会延续旧序列。

S3 的 TCA9554 方向与输出更新共用设备互斥锁，写失败后下次更新会先回读两个寄存器。
CS 包装器的唯一逻辑引脚映射到 EXIO7。输入电平采样遇到总线超时时重试一次，
两次尝试之间释放互斥锁。输出更新与 PMU IRQ 确认仍只执行一次。

PCF85063 在同一把锁内检查日历和时钟模式后才设置闹钟。遇到 STOP、OS、测试模式、
12 小时模式或非法日期时保留原闹钟，仍可查询、关闭或清除闹钟。

AXP2101 遥测读取两次，按需追加一次电量百分比读取。遥测在可用时提供充电阶段、充满状态、PMU 芯片温度以及系统和 VBUS 电源轨电压。轮询 IRQ 在设备锁内读取快照，
只对已观测位写 1 清除，未确认事件保留到下次轮询。

S3 与 P4 的 SD `/sdcard`、最多 5 个文件和 16 KiB allocation unit 由根运行时产品配置传入。
普通 init/start 永不请求格式化；只有上层显式且代际匹配的恢复操作才允许在
`FR_NO_FILESYSTEM` / `FR_INT_ERR` 后重建分区并格式化。健康挂载上的恢复不擦除文件。

S3 与 P4 均接受 2–13 字节、末尾无斜杠的绝对挂载路径。IDF 6.1 FatFs 会截断更长的查找键。
重复挂载要求路径、有效文件数上限和分配单元相同，恢复标志仅用于新挂载。
未挂载或等待清理时路径为 NULL，使用有效输出地址查询容量返回 ESP_ERR_INVALID_STATE。

S3 与 P4 共用 diskio、FatFs 和 VFS 管理。S3 还持有 SPI 总线、SDSPI 设备和虚拟 CS。
P4 释放 SDMMC 槽 0、DAT3 和 LDO4，保留槽 1 上的 Hosted 通信。
槽位创建失败时，P4 仅释放自己新建且仍为空的控制器。移除槽位失败后，若重试时控制器仍有
已注册槽位，驱动会单独查询槽位 0 的状态。无法确认时继续保留 DAT3 和 LDO4。
运行时串行处理 Hosted 与 SD 的启停。主动格式化使用
`f_mount(NULL)` → `f_mkfs()` → `f_mount()` → 容量复核；恢复重建另先调用 `f_fdisk()`。
只有重新挂载成功且容量可读、非零才报告格式化成功。格式化或卸载失败时清除挂载状态，重试只处理尚未释放的资源。
IDF 6.1 在注销 VFS 路径时销毁 FAT 上下文，因此卷只注销一次。

ESP-Mosaico 通过 `bsp_media_ops_t` 使用媒体契约并置 `BSP_CAPABILITY_NAND`；挂载路径固定为
`/media`。非格式化挂载读取逻辑页 0 的卷头，无有效已提交卷时保持 NAND 不变并返回
`ESP_ERR_NOT_FOUND`。初始化会跳过坏块擦除整个设备，仅由确认后的格式化请求触发（已挂载卷上的
`format()`，或首次挂载带 `format_if_mount_failed`）。在测试文件和新卷头回读验证通过前，
NVS 标记会阻止普通挂载。临时任务使用 4096 字节的内部 RAM 栈读写 NOR 上的标记，调用方可使用
PSRAM 栈。任务创建或 NVS 访问失败会中止当前操作。卸载依次同步卷并释放 VFS 路径、
diskio 驱动、blockdev 句柄、SPI 设备和 SPI2 总线。

## HAL 使用约束

先调用 `bsp_init()`，再通过 `bsp_get_capabilities()` 判断能力。显示、触摸和输入是初始化成功的必需能力；RTC、PMU、IMU、音频初始化失败或摄像头普通探测失败不会阻止 BSP 就绪（摄像头清理错误会保留资源供重试并可能导致初始化失败）。`BSP_CAPABILITY_SD`（S3/P4）表示板卡支持 SD 总线；Mosaico 的 `BSP_CAPABILITY_NAND` 通过 `bsp_hal_get_media()` 暴露固定 `/media` SPI NAND 卷，消费者仍须处理无卡或挂载失败；在 Mosaico 上，缺失、外来或撕裂的卷头会使挂载失败且不修改 NAND。使用可选功能前应检查对应能力位和 `is_available()`，完成所有消费者停机后再调用 `bsp_deinit()`。

`bsp_display_get_port()` 和 `bsp_hal_get_*()` 返回借用对象；显示端口由 BSP 生命周期所有者
（`app_runtime`）通过 `bsp_display_acquire()` 独占持有（同一时刻仅一个持有者），其余组件在该租约下消费端口，
不得自行获取。停机时用 `bsp_display_release_and_deinit()` 原子地释放租约并关闭 BSP，避免释放与
`bsp_deinit()` 之间被新获取插入；若仍有消费者持有租约，`bsp_deinit()` 返回 `ESP_ERR_INVALID_STATE`
并记录持有者名称。其余操作表不提供生命周期租约：初始化未完成、反初始化开始后或反初始化完成后不得保留或使用。

可选摄像头（`bsp_hal_get_camera()`、`BSP_CAPABILITY_CAMERA`）只在 `bsp_init()` 期间探测，
仅在调用 `start()` 后开流。使用前须确认能力位、非空操作表和 `is_available()`，所有消费者停机后再调用
`bsp_deinit()`；摄像头 API 从不创建或删除共享 I2C0 总线。

在 P4 上，`start()` 映射 3 个 MMAP buffer 并启动
1280 x 960 RGB565 流（REQBUFS `ENOMEM` 返回 `ESP_ERR_NO_MEM`，其他失败返回 `ESP_FAIL`，G_FMT 几何或格式不符返回
`ESP_ERR_INVALID_RESPONSE`）。`acquire_frame()` 借出由 BSP 拥有的帧视图：同一时刻最多一帧未归还
（重复借用、未开流或停止中返回 `ESP_ERR_INVALID_STATE`），`timeout_ms = 0` 只轮询一次（超时返回
`ESP_ERR_TIMEOUT`）；带 `V4L2_BUF_FLAG_ERROR` 或字节数非法的帧会被重新入队并返回 `ESP_ERR_INVALID_RESPONSE`。
`data` 指针与元数据始终归 BSP 所有，仅在对应帧经 `release_frame()` 成功归还前有效（校验 sequence 和指针；
错误或过期帧返回 `ESP_ERR_INVALID_STATE` 且原借用仍保持）。不得释放或超期保留 `data`；成功归还后帧结构体清零。

`stop()` 置停止请求以取消并发 `acquire_frame()`（其返回 `ESP_ERR_INVALID_STATE`，期间到达的帧会被重新入队），
并最多等待 200 ms 让已借出帧归还；停止挂起期间仍允许 `release_frame()`。若持有方超时未归还，`stop()` 返回
`ESP_ERR_TIMEOUT`，不执行 `STREAMOFF` 也不释放 buffer pool，资源继续持有；持有方还帧后须重试 `stop()` 完成
`STREAMOFF` 与 pool 释放。`STREAMOFF` 或 pool 释放（`VIDIOC_REQBUFS` count 0）失败同样通过再次调用 `stop()` 重试；
`board_camera_deinit()` 中 close、esp_video deinit 或 LDO 释放失败会保留剩余依赖资源，供后续重试 `board_camera_deinit()`。
开发板在删除共享 I2C0 总线之前先释放摄像头。

screen 操作只实现板级阶段，不负责同步上层消费者。调用 `suspend()` 前必须停止触摸/显示消费者、暂停渲染 worker，并通过 panel IO 栅栏排空 SPI/DMA。恢复时先调用 `resume_prepare()`，再恢复渲染、强制完整刷新并完成栅栏，最后调用 `resume_commit()` 显示面板和恢复触摸。输入任务休眠按 `prepare_sleep -> complete_sleep` 配对。

S3 的 EXIO3/5/6 没有直接连接 ESP32 GPIO，只能通过 TCA9554 在任务上下文轮询，不能注册为 RTC GPIO 唤醒源。触摸唤醒尚未实现，GPIO21 不在 wake descriptor 中；当前轻睡眠唤醒源只有 HOME 键 GPIO0，低电平有效。

## 宿主测试

从工程根目录运行 BSP 套件：

```sh
cmake -S layers/bsp/tests/host -B /tmp/bsp-host -G Ninja
cmake --build /tmp/bsp-host
ctest --test-dir /tmp/bsp-host --output-on-failure
```

该套件覆盖固定显示 transport profile、显示状态/休眠、AXP2101 callback 与默认
profile、QMI8658C 转换和 EXIO6 轮询、PCF85063 alarm 与 EXIO3、ES8311
格式/生命周期、TCA9554 并发更新、P4 背光和回滚、输入采样中断和任务握手、
闹钟恢复，以及 SDSPI 和 SDMMC 挂载、格式化和清理故障注入。`board_p4_test` 还以
`MT_BOARD_HAS_CAMERA=1` 编译 `board_camera.c`，仅对该源文件把 `open`/`close`/`ioctl`/`mmap`/`munmap`
重定向到 `camera_fakes/` 私有桩（基于 Linux `videodev2.h`，另含 LDO、esp_video 和信号量桩），不覆盖 libc 本身。
覆盖无设备探测降级与传感器模式错误、`BOARD_INIT_STAGE_CAMERA` 故障注入、能力注册与注册后回滚、I2C0 最后释放、
正常启停循环、坏帧与超时、重复借用与错还、持帧 stop 超时后归还重试、取帧中取消，以及 REQBUFS/STREAMON/
STREAMOFF/pool 释放失败重试和 close/video/LDO 分步 deinit 重试与资源平衡。本套件自身不演练消费者的显示
adapter；TE-off partial 路径与所消费的 transport descriptor 映射由该 adapter 的
套件负责。

Mosaico 测试覆盖两版引脚、未知版本、缓存仲裁策略、供电和触摸初始化失败、屏幕显示与亮度、AI 和 BOOT 按键接线、
ES8311 参数和生命周期、BMI270 与双 BMM150 读数及故障、BQ27220 容量迁移、延迟回读、
学习容量保留、配置中途主机复位及逐次 I2C 传输超时、CDC 控制时序和日志保留
以及 NAND 卷头与 NVS 标记处理。摄像头测试覆盖 EEPROM 校验、两款传感器的 SCCB 驱动、GPIO 归属、SC101IOT 格式优先级、寄存器读写或回读校验失败后的重试、DVP 短帧、借出缓冲区隔离、启动失败和释放重试。

独立的 ESP-IDF Linux 测试将正式媒体代码接入 128 MiB 模拟 NAND、Dhara、FatFs 和 VFS。
在装有 libbsd 开发头文件和库的 Linux IDF 环境中，从项目根目录执行以下命令。

```sh
cd layers/bsp/tests/nand
idf.py -DIDF_TARGET=linux build
build/mosaico_nand_test.elf
```

测试检查未知镜像保持原样、跳过标记坏块、擦除和提交前后故障、重新挂载后读取 UTF-8 文件，
以及 FAT 引导扇区或卷头损坏时拒绝挂载且不写盘。测试还按 16 kHz、16 位双声道 PCM 的数据量
连续模拟两次各 30 分钟的录音，每次回写文件头、同步、改名、重新挂载、逐字节校验，
并检查删除后可用空间恢复。第三次写满整个卷，检查短写和 `ENOSPC`，回写文件头，
重新挂载后验证文件长度和末尾数据。SPI 设备和 NVS 初始化标志由测试替身提供。

两版 Mosaico 的硬件核验包括冷启动、局部刷新、边缘触摸、AI 和 BOOT 唤醒、录放、电量、IMU 轴向、
双磁力计、马达脉冲、NAND 重新挂载与 CDC 重新枚举。V1.0 另测状态灯脉冲。
两款摄像头板分别核验冷启动识别、画面方向与色彩、补光时序、镜像、PNG 回看、反复开关相机及预览中通过 USB 重启。拔下模块后再测空槽启动。

微雪板卡的显示需检查 GPIO13 TE 脉冲、全屏/局部刷新和重复熄屏/唤醒；IMU 需检查静止值、轴向、ODR 与 INT1；音频需检查录放、采样格式、音量/静音和 PA；SD 需检查插卡、读写、卸载和失败重试；RTC/PMU/低功耗需检查 alarm/IRQ 清除、电池/VBUS 遥测、充电参数及 GPIO0 低电平唤醒。摄像头硬件验证需在接与不接 OV5647 两种情况下启动，确认缺传感器时不阻塞 BSP 初始化且能力位缺省，核对 1280 x 960 RGB565 图像几何/颜色与帧归还，并在共享 I2C 与 SDMMC 工作时重复开流/停流及反初始化。

## 独立板级基准测试

在临时工程副本的 `main/CMakeLists.txt` 中，将 `esp_driver_spi esp_driver_i2s
esp_driver_i2c esp_driver_gpio sdmmc` 加入 `PRIV_REQUIRES`，并在文件末尾加入
`include("${PROJECT_DIR}/layers/bsp/tests/device/bench.cmake")`。配置好板卡和产品后在副本内执行以下命令。

```sh
idf.py -DBENCH_BASE_ONLY=ON -DBENCH_SECONDS=120 -DBENCH_TEST_CARD=OFF reconfigure
python3 tools/agent/mt.py build idf
```

此镜像替换应用启动流程，测量 1,000 次输入暂停与恢复、I2S 分配、四组 DMA 配置、16 次音频重启、
100 次屏幕循环、DMA 堆和从 PSRAM
提交至栅栏完成的全屏传输。第 0 轮预热 30 秒，第 1–3 轮以微秒记录耗时，每 10 帧单独计时一次
PMU 读取。帧耗时不含界面渲染。`BENCH_BASE_ONLY=OFF` 遍历 SPI 传输请求和队列深度，
最后一组同时将 PMU 调至 400 kHz。构建缓存会保留这些选项。

S3 首组还会记录唤醒配置，按 10 ms 间隔读取 201 次 IMU 数据，用传感器时间戳、就绪位和
EXIO6 电平区分总线故障与重复样本。若 RTC 日历有效、闹钟和 EXIO3 均处于空闲状态，
测试会设置秒闹钟，核对引脚和挂起标志，再关闭闹钟，恢复原有五个匹配字节并核验空闲状态。
恢复尝试三次仍失败时记录原始字节并停止测试。若原有匹配项均已禁用，显示测试后会再次核验。
已有挂起闹钟时跳过测试，整个过程不写日历。
输入暂停测试仅验证任务握手。

`BENCH_TEST_CARD=ON` 仅用于已授权且至少有 2 MiB 空闲空间的专用卡。每种块大小独占新建
`/sdcard/MTBENCH.TMP`，写入并校验 512 KiB 后删除自己的文件，预热期间并发重复测试。
同名文件已存在时停止卡测试。仅测试基础配置时，P4 在显示测试后启用 Hosted C6 链路并再次读写测试卡。
格式化和故障注入仅在主机执行。

每项检查分别报告 PASS、FAIL 或 SKIP，汇总计数覆盖所有配置。任一检查失败时，
即使清理或后续检查成功，最终仍报告 `sweep failed`。跳过的项目需单独核对。
测试结束后用正式产品镜像恢复设备并核对启动身份。

## 第三方代码

不要直接修改 `XPowersLib/src/`；优先升级依赖，板级修正放在本仓库 wrapper 中。ESP-IDF 与
`managed_components/` 的仓库级规则见 [`AGENTS.md`](../../AGENTS.md)。XPowersLib 的版本、上游提交和许可边界见 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)。本仓库采用 MIT 许可证。
