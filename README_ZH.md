[English](README.md) | **简体中文**

# MicroTech BSP

本仓库是 MicroTech 的 ESP-IDF 板级支持组件，支持 **Waveshare ESP32-S3-Touch-AMOLED-1.8** 和 **Waveshare ESP32-P4-WIFI6-Touch-LCD-3.5**。S3 后端为 368 x 448 SH8601 QSPI AMOLED、FT5x06 触摸、HOME/POWER 按键、TCA9554 扩展器、PCF85063 RTC、AXP2101 PMU、QMI8658C IMU、ES8311/NS4150B 音频和可移除 SD 存储提供统一 HAL。P4 后端提供 320 x 480 ST7796 SPI 显示、FT6336 触摸、HOME/POWER 按键、AXP2101 电源遥测、ES8311/NS4150B 音频和 SDMMC 存储；无线不属本组件：P4 版型经板载 ESP32-C6 的 ESP-Hosted SDIO 链路使用 Wi-Fi 与 BLE，由根工程配置并初始化。

## 目录结构

- `include/bsp_hal.h`：公共 HAL，定义生命周期、能力位、显示端口及 screen/input/RTC/power/IMU/audio/SD 操作表。
- `include/bsp_audio.h`：ES8311/NS4150B 音频路径的板级控制 API。
- `src/`：与具体开发板解耦的事务式 HAL 注册表。
- `waveshare/esp32-s3-touch-amoled-1.8/`：板级引脚、驱动封装和资源初始化/回滚实现。
- `waveshare/esp32-p4-wifi6-touch-lcd-3.5/`：ESP32-P4 引脚、ST7796 SPI 显示、FT6336 触摸、按键输入、AXP2101 电源、ES8311 音频和 SDMMC 存储。
- `waveshare/<board>/docs/documents.yaml`：板卡官方资料登记表（来源 URL、版本、获取日期、适用范围和再分发状态）。PDF 默认 `link-only`；合法获取的本地副本放在被 Git 忽略的 `docs-local/`。
- `tests/host/`：不依赖真机的显示、PMU、RTC、IMU、音频和 SDSPI 聚焦测试。
- `XPowersLib/src/`：固定版本的第三方 PMU 库快照。

## 集成与配置

组件清单要求 ESP-IDF 5.0 及以上；ESP32-P4 后端使用本项目的 ESP-IDF 6.1 基线。在调用工程中将本目录加入 `EXTRA_COMPONENT_DIRS`；本项目使用：

```cmake
set(EXTRA_COMPONENT_DIRS layers/bsp)
```

`idf_component.yml` 为 ESP32-S3 板解析 `esp_io_expander` 和 `esp_lcd_sh8601`，为 ESP32-P4 板解析 `esp_lcd_st7796`；`esp_lcd_touch_ft5x06` 和 `esp_codec_dev` 共用。调用工程还须提供本地 `mt_log` 组件。S3 板启用 `IO_EXPANDER_ENABLE_GPIO_API_WRAPPER`，供 SDSPI 将 EXIO7 映射为虚拟 CS GPIO。一次只配置并构建一个 target：

```sh
idf.py set-target esp32s3   # 或 esp32p4
idf.py -DMT_BOARD=waveshare_esp32_s3_touch_amoled_1_8 \
       -DMT_PRODUCT=s3_reference build
```

当一个 target 只有一个已注册后端时可省略 `MT_BOARD`；省略 `MT_PRODUCT` 时使用板卡的
`MT_BOARD_DEFAULT_PRODUCT`。同一 SoC 存在第二个板型时必须显式指定 `MT_BOARD`。
板型只在其匹配的 `IDF_TARGET` 下可选；未注册 target 会停止配置。

在 ESP32-S3 板上，音频接线和校准属于板级事实：固定使用 I2S0、GPIO16/9/45/8/10、PA GPIO46 和
36 dB 麦克风增益（ES8311 的 6 dB 步进档位）。30 dB 时实测语音峰值约 -33 dBFS，
明显低于同机合成播放；42 dB 虽能补足电平，但会把同样随该增益放大的模拟干扰
一并抬高并吃掉起录瞬态的余量，故取 36 dB，其余电平由录音侧的数字增益补足。
PCM 格式、音量、mute 和目标 PA 状态由上层运行时产品配置传入。
`board_audio_init()` 完成后 PA 保持关闭；未先调用 `bsp_audio_configure()` 时
`bsp_audio_start()` 返回 `ESP_ERR_INVALID_STATE`。

显示传输配置属于板级 profile，不通过 Kconfig 覆盖。[S3 显示配置](waveshare/esp32-s3-touch-amoled-1.8/board_display_profile.h)固定为
368 x 448 RGB565、40 MHz QSPI、5 行传输、44 行物理 DMA 上限、队列深度 1，
并关闭 PSRAM Direct DMA 和 TE 同步。40 MHz 是项目经验值，并非 SH8601A preliminary
Table 14 保证的频率；既有 80 MHz 对照收益不足。ESP-IDF 6.1 下启用非 TE Direct
DMA 已观察到顶部蓝线和 GUI 冻结，因此不再保留生产或实验配置入口。P4 后端固定为
320 x 480 RGB565、80 MHz 4-wire SPI、20 行传输/DMA 上限、queue depth 2，并关闭
PSRAM Direct DMA 和 TE；80 MHz 为厂商参考时钟，须在真机验证后再启用 PSRAM 直 DMA。

## ESP32-P4 板型

ESP32-P4-WIFI6-Touch-LCD-3.5 后端持有显示、触摸、按键输入和 AXP2101 电源遥测：

| 功能 | 接线与行为 | HAL/API |
| --- | --- | --- |
| ST7796 | 320 x 480 RGB565，SPI2 80 MHz；MOSI GPIO20、SCLK GPIO21、CS GPIO23、DC GPIO26、RST GPIO27、背光 GPIO28（LEDC，10-bit/5 kHz）。面板初始化后保持隐藏，首次 `resume_commit` 才显示。panel IO 将一次条带拆成 20 行 DMA 块，queue depth 2 | `BSP_CAPABILITY_DISPLAY`；`bsp_display_port_t.transport` 导出 SPI、80 MHz、1 data line、20 行传输/DMA 上限和 queue 2 |
| FT6336 | I2C SCL GPIO8 / SDA GPIO7、400 kHz，复位 GPIO29，中断 GPIO50；首个可见帧前保持中断关闭 | `BSP_CAPABILITY_TOUCH`；`bsp_display_get_port()->touch` |
| 按键 | HOME=GPIO35、POWER=GPIO49，均低有效；20 ms 采样、3 次消抖、1 s 长按 | `BSP_CAPABILITY_INPUT`；`bsp_hal_get_input()` |
| AXP2101 | I2C 地址 `0x34`，SCL8/SDA7、400 kHz。启动轨已为 SoC、C6 和面板供电，因此板级 profile 不重编程轨表，只配置充电（50/200/25 mA、4.1 V）、电池检测、电量计和 IRQ mask。AXP IRQ 未接 P4，状态位通过 I2C 轮询 | `BSP_CAPABILITY_POWER`；`bsp_hal_get_power()`；`board_power_get_info()` / `board_power_poll_irq()` |
| ES8311 | I2S0：MCLK GPIO13、SCLK GPIO12、DOUT GPIO9、LRCK GPIO10、DIN GPIO11；ES8311 挂在共享 I2C，PA 使能 GPIO53（NS4150B），采集 PGA 36 dB。默认 16 kHz/16-bit 立体声；通过 `esp_codec_dev` 共享 | `BSP_CAPABILITY_AUDIO`；`bsp_hal_get_audio()` |
| SDMMC | Slot 0、4-bit，默认 20 MHz（`max_freq_khz` 最高 40 MHz）；CLK GPIO43、CMD GPIO44、D0-D3 GPIO39-42；IO 由片内 LDO4 供电；无卡检测脚，由存储服务按需挂载。FATFS 通过 VFS，格式化需显式开启 | `BSP_CAPABILITY_SD`；`bsp_hal_get_sd()` |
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

## 硬件适配

| 功能 | 当前接线与行为 | HAL/API |
| --- | --- | --- |
| QMI8658C | I2C 地址 `0x6b`；EXIO6 为 INT1，任务上下文轮询；默认请求 100 Hz、+/-4 g、+/-64 dps | `BSP_CAPABILITY_IMU`、`bsp_hal_get_imu()`；`configure`、`read`、`set_enabled`、`get_interrupt_level` |
| ES8311/NS4150B | ES8311 通过共享 I2C 配置，I2S 全双工传输；NS4150B 由 3.3 V 供电，150 kOhm 输入电阻对应 6.02 dB 增益，GPIO46 控制 PA。PA 引脚只由 BSP 持有：ES8311 配置的 `pa_pin` 为 -1，否则 codec 会在 `ES_PA_SETUP` 时重新 `gpio_config()` 同一引脚 | `BSP_CAPABILITY_AUDIO`、`bsp_hal_get_audio()` 和 `bsp_audio_*`；支持配置、start/stop、read/write、音量、静音和 PA |
| SD | SDSPI 使用 SPI3，MOSI/MISO/CLK 为 GPIO1/3/2，EXIO7 经 GPIO wrapper 作为低有效 CS，默认 20 MHz | `BSP_CAPABILITY_SD`、`bsp_hal_get_sd()`；mount/unmount 和挂载状态查询 |
| AXP2101 | EXIO5 为低有效 IRQ；轮询时读取并清除 latched status | `BSP_CAPABILITY_POWER`、`bsp_hal_get_power()`；`get_info` 和 `poll_irq` |
| PCF85063 | EXIO3 为低有效 RTC_INT；支持重复日历 alarm、pending 查询和清除 | `BSP_CAPABILITY_RTC`、`bsp_hal_get_rtc()`；`alarm_configure/disable/get_status/clear/poll_interrupt` |
| AMOLED TE | 面板 TE 连接 GPIO13，但当前真机未检测到有效边沿，板级 profile 固定关闭。非 TE 路径下 BSP 将单次 SPI DMA 分块限制为 5 行（3,680 B），传输队列深度为 1，因此内部 DMA bounce 峰值限制为 3,680 B；非 TE 不启用 PSRAM 直 DMA。绘制缓冲尺寸与渲染条带策略属于显示 adapter 消费者 | `bsp_display_port_t.transport` 导出 QSPI、40 MHz、4 data lines、16 bpp、传输和 DMA 行数；`te` 仅导出同步状态、GPIO 与边沿 |

AXP2101 默认 profile 与原理图一致：DCDC1/2/3/4 为 3.3/0.9/1.2/1.8 V，DCDC5 关闭；ALDO1/2/3/4 为 3.3/3.3/3.0/1.8 V；BLDO1/2 为 1.2/2.8 V；CPUSLDO 为 1.2 V；DLDO1/2 关闭。充电参数为预充 50 mA、恒流 200 mA、终止 25 mA、目标 4.1 V，并启用电池检测、Gauge、主电池充电以及电池/VBUS/电源键/充电状态 IRQ。

SD 的 `/sdcard`、最多 5 个文件和 16 KiB allocation unit 由根运行时产品配置传入。
普通 init/start 永不请求格式化；只有上层显式且代际匹配的恢复操作才允许在
`FR_NO_FILESYSTEM` / `FR_INT_ERR` 后重建分区并格式化。健康挂载上的恢复不擦除文件。
BSP 自己持有 card、SDSPI device、diskio、FatFs、VFS、SPI bus 与虚拟 CS 的
所有权，不调用 SDK 的 sdcard mount/unmount/format 组合 helper。主动格式化使用
`f_mount(NULL)` → `f_mkfs()` → `f_mount()` → 容量复核；恢复重建另先调用 `f_fdisk()`。
只有重新挂载成功且容量可读、非零才报告格式化成功。失败立即清除 mounted；
所有失败阶段均保留实际资源标记，`board_sdspi_unmount()` 从未完成阶段重试，
不重复释放已完成阶段。先移除 raw VFS route，失败时仍保留完整 FATFS context；
再销毁 SDK FATFS context（其内部重复 unregister 的 INVALID_STATE 表示 route
已移除），防止 VFS callback 保留悬空指针或重复释放。

## HAL 使用约束

先调用 `bsp_init()`，再通过 `bsp_get_capabilities()` 判断能力。显示、触摸和输入是初始化成功的必需能力；RTC、PMU、IMU 和音频初始化失败时不会阻止 BSP 就绪，SD 能力表示接线和 expander 可用，消费者仍须处理无卡或挂载失败。使用可选功能前应检查对应能力位和 `is_available()`，完成所有消费者停机后再调用 `bsp_deinit()`。

`bsp_display_get_port()` 和 `bsp_hal_get_*()` 返回借用对象；显示端口由 BSP 生命周期所有者
（`app_runtime`）通过 `bsp_display_acquire()` 独占持有（同一时刻仅一个持有者），其余组件在该租约下消费端口，
不得自行获取。停机时用 `bsp_display_release_and_deinit()` 原子地释放租约并关闭 BSP，避免释放与
`bsp_deinit()` 之间被新获取插入；若仍有消费者持有租约，`bsp_deinit()` 返回 `ESP_ERR_INVALID_STATE`
并记录持有者名称。其余操作表不提供生命周期租约：初始化未完成、反初始化开始后或反初始化完成后不得保留或使用。

screen 操作只实现板级阶段，不负责同步上层消费者。调用 `suspend()` 前必须停止触摸/显示消费者、暂停渲染 worker，并通过 panel IO 栅栏排空 SPI/DMA。恢复时先调用 `resume_prepare()`，再恢复渲染、强制完整刷新并完成栅栏，最后调用 `resume_commit()` 显示面板和恢复触摸。输入任务休眠按 `prepare_sleep -> complete_sleep` 配对。

EXIO3/5/6 没有直接连接 ESP32 GPIO，只能通过 TCA9554 在任务上下文轮询，不能注册为 RTC GPIO 唤醒源。触摸唤醒尚未实现，GPIO21 不在 wake descriptor 中；当前轻睡眠唤醒源只有 HOME 键 GPIO0，低电平有效。

## 宿主测试

从工程根目录运行 BSP 套件：

```sh
cmake -S layers/bsp/tests/host -B /tmp/bsp-host -G Ninja
cmake --build /tmp/bsp-host
ctest --test-dir /tmp/bsp-host --output-on-failure
```

该套件覆盖固定显示 transport profile、显示状态/休眠、AXP2101 callback 与默认
profile、QMI8658C 转换和 EXIO6 轮询、PCF85063 alarm 与 EXIO3、ES8311
格式/生命周期，以及 SDSPI 虚拟 CS 和失败清理重试。本套件自身不演练消费者的显示
adapter；TE-off partial 路径与所消费的 transport descriptor 映射由该 adapter 的
套件负责。

宿主测试不替代硬件验证。显示需检查 GPIO13 TE 脉冲、全屏/局部刷新和重复熄屏/唤醒；IMU 需检查静止值、轴向、ODR 与 INT1；音频需检查录放、采样格式、音量/静音和 PA；SD 需检查插卡、读写、卸载和失败重试；RTC/PMU/低功耗需检查 alarm/IRQ 清除、电池/VBUS 遥测、充电参数及 GPIO0 低电平唤醒。

## 第三方代码

不要直接修改 `XPowersLib/src/`；优先升级依赖，板级修正放在本仓库 wrapper 中。ESP-IDF 与
`managed_components/` 的仓库级规则见 [`AGENTS.md`](../../AGENTS.md)。XPowersLib 的版本、上游提交和许可边界见 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)。本仓库采用 MIT 许可证。
