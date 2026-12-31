#ifndef __BSP_HAL_H__
#define __BSP_HAL_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"
#include "esp_lcd_touch.h"
#include "esp_lcd_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Display transport implementations exposed by a board backend. */
typedef enum bsp_display_transport_kind
{
    BSP_DISPLAY_TRANSPORT_UNKNOWN = 0,
    BSP_DISPLAY_TRANSPORT_QSPI,
    BSP_DISPLAY_TRANSPORT_SPI,
} bsp_display_transport_kind_t;

/** @brief Board-owned display transport profile. */
typedef struct bsp_display_transport
{
    bsp_display_transport_kind_t kind; /**< Physical display bus type. */
    uint32_t clock_hz;                 /**< Transport clock in hertz. */
    uint16_t max_transfer_lines;       /**< Logical panel request height. */
    uint16_t dma_max_full_lines;       /**< Full rows per physical DMA segment. */
    uint8_t transaction_queue_depth;   /**< Panel IO transaction capacity. */
    uint8_t data_lines;                /**< Parallel transport data-line count. */
    uint8_t bits_per_pixel;            /**< Physical panel color depth. */
    uint8_t x_alignment;               /**< Horizontal flush granularity in pixels. Zero means one. */
    bool psram_dma_direct;             /**< Whether panel DMA reads PSRAM directly. */
    uint8_t y_alignment;               /**< Vertical flush granularity in pixels. Zero means one. */
} bsp_display_transport_t;

/** @brief Physical tearing-effect synchronization parameters. */
typedef struct bsp_display_te_config
{
    bool enabled;  /**< Whether synchronization is active. */
    int gpio_num;  /**< ESP GPIO carrying the panel TE signal. */
    int intr_type; /**< GPIO interrupt type for the TE edge. */
    /**
     * @brief Optionally synchronize a packed partial write with panel scanout.
     * @param width is the number of pixels per transmitted row.
     * @param y_start is the first row.
     * @param y_end is the exclusive last row.
     * @note Called by the UI worker immediately before submission. With TE
     *       enabled, NULL selects the adapter's full-frame TE implementation.
     */
    void (*wait_for_window)(uint16_t width, uint16_t y_start, uint16_t y_end);
} bsp_display_te_config_t;

/** @brief Index of a corner of the lit display area. */
typedef enum bsp_display_corner
{
    BSP_DISPLAY_CORNER_TOP_LEFT,
    BSP_DISPLAY_CORNER_TOP_RIGHT,
    BSP_DISPLAY_CORNER_BOTTOM_LEFT,
    BSP_DISPLAY_CORNER_BOTTOM_RIGHT,
    BSP_DISPLAY_CORNER_COUNT,
} bsp_display_corner_t;

/**
 * @brief Shape of the light-emitting display region.
 *
 * Widths and radii describe the active area in micrometres, not the cover
 * glass or the touch viewing window. Radii are nominal values from the panel
 * drawing; the tolerance is the largest allowed deviation of a radius.
 */
typedef struct bsp_display_outline
{
    uint32_t active_width_um;
    uint32_t active_height_um;
    uint16_t corner_radius_um[BSP_DISPLAY_CORNER_COUNT];
    uint16_t corner_radius_tolerance_um;
} bsp_display_outline_t;

/** @brief LCD, touch, and synchronization data exported to the UI adapter. */
typedef struct bsp_display_port
{
    uint16_t width;                        /**< Horizontal resolution. */
    uint16_t height;                       /**< Vertical resolution. */
    bsp_display_outline_t outline;         /**< Shape of the lit area; zero when rectangular. */
    esp_lcd_panel_handle_t panel;          /**< LCD panel handle. */
    esp_lcd_panel_io_handle_t panel_io;    /**< LCD transport handle. */
    esp_lcd_touch_handle_t touch;          /**< Touch controller handle. */
    esp_lcd_panel_io_handle_t touch_io;    /**< Touch transport handle. */
    bsp_display_transport_t transport;     /**< Board-owned transport profile. */
    bsp_display_te_config_t te;            /**< Physical TE configuration. */
} bsp_display_port_t;

/**
 * @brief Exclusive display consumer lease.
 *
 * The BSP display port has one owner at a time. The lifecycle owner acquires a
 * lease before exposing the port and releases it after stopping every consumer.
 * A stale lease identifier is rejected, so a consumer that retained an old
 * lease cannot release a newer owner's lease.
 */
typedef struct bsp_display_lease
{
    uint32_t id;       /**< Non-zero lease identifier; zero is invalid. */
    const char *owner; /**< Static owner name for diagnostics; may be NULL. */
} bsp_display_lease_t;

/** @brief Display dimensions available without exposing device handles. */
typedef struct bsp_display_metrics
{
    uint16_t width;                /**< Horizontal resolution. */
    uint16_t height;               /**< Vertical resolution. */
    bsp_display_outline_t outline; /**< Shape of the lit area; zero when rectangular. */
} bsp_display_metrics_t;

/** @brief Optional read-only fuel gauge words, normalized by the board. */
typedef enum
{
    BSP_GAUGE_REMAINING_MAH,
    BSP_GAUGE_FULL_MAH,
    BSP_GAUGE_AVERAGE_MA,
    BSP_GAUGE_EMPTY_MIN,
    BSP_GAUGE_FULL_MIN,
    BSP_GAUGE_AVERAGE_MW,
    BSP_GAUGE_INTERNAL_DECIC,
    BSP_GAUGE_CYCLES,
    BSP_GAUGE_HEALTH_PERCENT,
    BSP_GAUGE_DESIGN_MAH,
    BSP_GAUGE_COUNT,
} bsp_gauge_metric_t;

/** @brief Charging stage, when provided by the charger. */
typedef enum
{
    BSP_CHARGE_UNKNOWN,
    BSP_CHARGE_TRICKLE,
    BSP_CHARGE_PRECHARGE,
    BSP_CHARGE_CONSTANT_CURRENT,
    BSP_CHARGE_CONSTANT_VOLTAGE,
    BSP_CHARGE_COMPLETE,
    BSP_CHARGE_STOPPED,
} bsp_charge_phase_t;

/** @brief Board power and charger telemetry snapshot. */
typedef struct bsp_power_info
{
    uint16_t battery_voltage_mv; /**< Battery millivolts. */
    int8_t battery_percent;      /**< Percent, or -1 if no battery. */
    bool is_charging;            /**< Charging state. */
    bool is_vbus_connected;      /**< VBUS presence. */
    bool is_discharging;         /**< Discharging state. */
    bool is_standby;             /**< PMU standby state. */
    bool is_vbus_good;           /**< Valid VBUS state. */
    uint16_t vbus_voltage_mv;    /**< VBUS millivolts. */
    uint16_t system_voltage_mv;  /**< System rail millivolts. */
    int16_t battery_current_ma;  /**< Signed battery current in mA; positive when charging. */
    bool battery_current_valid;  /**< Whether battery_current_ma was read successfully. */
    bool battery_full;           /**< Gauge or charger explicitly reported full. */
    bool pmu_present;            /**< PMU reports charger and supply diagnostics. */
    bsp_charge_phase_t charge_phase; /**< Charger state, independent of net cell current. */
    bool pmu_temperature_valid;  /**< PMU die measurement available. */
    int16_t pmu_temperature_decic; /**< PMU die temperature in tenths of a degree C. */
} bsp_power_info_t;

/** @brief One synchronized six-axis IMU sample. */
typedef struct bsp_imu_sample
{
    int64_t timestamp_us;       /**< Monotonic sample timestamp. */
    uint32_t sequence;          /**< Incrementing sample sequence. */
    float accel_mps2[3];        /**< Acceleration on X/Y/Z axes. */
    float gyro_dps[3];          /**< Angular rate on X/Y/Z axes. */
    float temperature_c;        /**< Sensor temperature in degrees Celsius. */
    uint32_t sensor_timestamp;  /**< Sensor-native 24-bit timestamp. */
    uint8_t status_int;         /**< Sensor interrupt status register. */
    uint8_t status0;            /**< Sensor status register 0. */
    uint8_t status1;            /**< Sensor status register 1. */
    bool data_ready;            /**< Whether the sample came from a ready edge. */
    bool interrupt_active;      /**< Optional TCA9554 INT1 level. */
    bool interrupt_level_valid; /**< Whether interrupt_active is valid. */
} bsp_imu_sample_t;

/** @brief Audio stream format used by the board codec. */
typedef struct bsp_audio_config
{
    uint32_t sample_rate_hz;    /**< Sample rate in hertz. */
    uint8_t bits_per_sample;    /**< PCM sample width. */
    uint8_t channels;           /**< Number of interleaved channels. */
    uint16_t mclk_multiple;     /**< MCLK multiple of the sample rate. */
} bsp_audio_config_t;

/** @brief Filesystem mount settings shared by removable and onboard storage. */
typedef struct bsp_sd_config
{
    const char *mount_point;          /**< Absolute VFS path, 2–13 bytes, no trailing slash. */
    bool format_if_mount_failed;      /**< Allow destructive format recovery. */
    int max_files;                    /**< Maximum simultaneously open files. */
    size_t allocation_unit_size;      /**< FAT allocation unit when formatting. */
} bsp_sd_config_t;

/** @brief Mount contract for the product file volume. */
typedef bsp_sd_config_t bsp_media_config_t;

/** @brief Transactional BSP lifecycle state. */
typedef enum
{
    BSP_INIT_STATE_UNINITIALIZED = 0,
    BSP_INIT_STATE_INITIALIZING,
    BSP_INIT_STATE_READY,
    BSP_INIT_STATE_DEINITIALIZING,
    BSP_INIT_STATE_FAILED,
} bsp_init_state_t;

/** @brief Bit mask of initialized board capabilities. */
typedef uint32_t bsp_capabilities_t;

/** @brief Individual board capability bits. */
enum
{
    BSP_CAPABILITY_NONE = 0,
    BSP_CAPABILITY_DISPLAY = (1U << 0),
    BSP_CAPABILITY_TOUCH = (1U << 1),
    BSP_CAPABILITY_INPUT = (1U << 2),
    BSP_CAPABILITY_RTC = (1U << 3),
    BSP_CAPABILITY_POWER = (1U << 4),
    BSP_CAPABILITY_IMU = (1U << 5),
    BSP_CAPABILITY_AUDIO = (1U << 6),
    BSP_CAPABILITY_SD = (1U << 7),
    BSP_CAPABILITY_CAMERA = (1U << 8),
    BSP_CAPABILITY_NAND = (1U << 9),
    BSP_CAPABILITY_MAGNETOMETER = (1U << 10),
    BSP_CAPABILITY_MOTOR = (1U << 11),
    BSP_CAPABILITY_STATUS_LED = (1U << 12),
};

/** @brief Logical board keys. */
typedef enum
{
    BSP_KEY_HOME = 0,
    BSP_KEY_POWER,
    BSP_KEY_COUNT,
} bsp_key_t;

/** @brief Debounced board key events. */
typedef enum
{
    BSP_KEY_EVENT_DOWN = 0,
    BSP_KEY_EVENT_UP,
    BSP_KEY_EVENT_CLICK,
    BSP_KEY_EVENT_LONG_PRESS,
} bsp_key_event_t;

/** @brief GPIO wake sources usable by light sleep. */
typedef struct bsp_wakeup_descriptor
{
    uint64_t gpio_mask;       /**< GPIOs enabled as wake sources. */
    uint64_t active_low_mask; /**< Wake sources active at low level. */
    uint64_t digital_mask;    /**< Input using digital GPIO light-sleep wake instead of EXT1. */
    uint64_t wrist_mask;      /**< Subset that requires wrist detection and source verification. */
} bsp_wakeup_descriptor_t;

/**
 * @brief Receive a debounced key event from the BSP input task.
 *
 * @param key is the logical key that changed.
 * @param event is the debounced key event.
 * @param user_data is the context supplied during registration.
 *
 * @warning Enqueue work and return promptly from this callback.
 */
typedef void (*bsp_input_cb_t)(bsp_key_t key, bsp_key_event_t event,
                               void *user_data);

/** @brief Board screen lifecycle and brightness operations. */
typedef struct bsp_screen_ops
{
    bool (*is_available)(void); /**< Report screen availability. */
    esp_err_t (*suspend)(void); /**< Gate touch and enter board screen sleep. */
    esp_err_t (*resume_prepare)(void); /**< Prepare the hidden panel for drawing. */
    esp_err_t (*resume_commit)(void);  /**< Show screen and enable touch IRQ. */
    bool (*is_suspended)(void);        /**< Report non-visible screen state. */
    bool (*is_suspend_committed)(void); /**< Report completed board screen sleep. */
    esp_err_t (*set_brightness)(uint8_t brightness); /**< Set and persist. */
    esp_err_t (*set_brightness_temp)(uint8_t brightness); /**< Set only. */
    uint8_t (*get_brightness)(void); /**< Return persistent brightness. */
    esp_err_t (*set_enabled)(bool on); /**< Show or hide initialized LCD. */
    esp_err_t (*set_power)(bool on); /**< Change LCD-only power state. */
} bsp_screen_ops_t;

/** @brief Calendar fields compared by the board RTC alarm. */
typedef struct bsp_rtc_alarm_config
{
    bool match_second; /**< Compare second when true. */
    uint8_t second;    /**< Second in the range 0 through 59. */
    bool match_minute; /**< Compare minute when true. */
    uint8_t minute;    /**< Minute in the range 0 through 59. */
    bool match_hour;   /**< Compare hour when true. */
    uint8_t hour;      /**< Hour in the range 0 through 23. */
    bool match_day;    /**< Compare day of month when true. */
    uint8_t day;       /**< Day of month in the range 1 through 31. */
    bool match_weekday; /**< Compare weekday when true. */
    uint8_t weekday;    /**< Weekday in the range 0 through 6. */
} bsp_rtc_alarm_config_t;

/** @brief Board RTC alarm control and latched-flag state. */
typedef struct bsp_rtc_alarm_status
{
    bool enabled; /**< Alarm interrupt generation is enabled. */
    bool pending; /**< Alarm flag is latched and awaiting a clear. */
} bsp_rtc_alarm_status_t;

/** @brief Board RTC operations. */
typedef struct bsp_rtc_ops
{
    bool (*is_available)(void);             /**< Report RTC availability. */
    esp_err_t (*read)(struct tm *timeinfo); /**< Read validated RTC time. */
    esp_err_t (*write)(const struct tm *timeinfo); /**< Write RTC time. */
    esp_err_t (*alarm_configure)(const bsp_rtc_alarm_config_t *config); /**< Arm alarm. */
    esp_err_t (*alarm_disable)(void); /**< Disable and clear alarm. */
    esp_err_t (*alarm_get_status)(bsp_rtc_alarm_status_t *status); /**< Read alarm. */
    esp_err_t (*alarm_clear)(void); /**< Clear alarm pending flag. */
    esp_err_t (*alarm_poll_interrupt)(bool *active); /**< Poll active-low RTC_INT. */
} bsp_rtc_ops_t;

/** @brief Board PMU operations. */
typedef struct bsp_power_ops
{
    bool (*is_available)(void); /**< Report PMU availability. */
    esp_err_t (*get_info)(bsp_power_info_t *info); /**< Read telemetry. */
    esp_err_t (*poll_irq)(uint32_t *status); /**< Optional latched PMU IRQ poll. */
    esp_err_t (*power_off)(void); /**< Optional; request a PMU shutdown while I2C is live. */
    /** Worker-only sampling and output requests. Return bit i for raw magnetic
     * overflow on sensor i and leave its valid flag clear. */
    uint8_t (*diagnostics)(bool active, bool motor, bool led, float field_ut[2][3], bool valid[2]);
    /** Start a bounded motor pulse (1..100%, 1..180 ms) or cancel with (0, 0). */
    esp_err_t (*motor_pulse)(uint8_t duty_percent, uint16_t duration_ms);
    bool (*console_active)(void); /**< Optional native USB console activity probe. */
    void (*set_console_sleep)(bool sleep); /**< Detach at sleep commit and reconnect on return. */
    bool has_status_led; /**< Whether a software-controlled status LED is fitted. */
    esp_err_t (*read_gauge)(bsp_gauge_metric_t metric, int32_t *value); /**< One optional gauge read. */
    uint16_t gauge_design_mah; /**< Expected design capacity in mAh, zero if the board has no fixed cell. */
} bsp_power_ops_t;

/** @brief Board IMU operations. */
typedef struct bsp_imu_ops
{
    bool (*is_available)(void); /**< Report IMU availability. */
    esp_err_t (*configure)(uint32_t sample_rate_hz); /**< Set sensor ODR. */
    esp_err_t (*read)(bsp_imu_sample_t *sample); /**< Read one sample. */
    esp_err_t (*set_enabled)(bool enabled); /**< Enable or suspend sampling. */
    bool (*get_data_ready)(void); /**< Read the last data-ready level. */
    esp_err_t (*get_interrupt_level)(bool *active); /**< Read EXIO6 INT1. */
    esp_err_t (*set_wrist_wake)(bool enabled); /**< Arm low-power wrist detection while sampling is stopped. */
    esp_err_t (*take_wrist_wake)(bool *raised); /**< Acknowledge and verify the latched wrist source. */
} bsp_imu_ops_t;

/** @brief Board audio operations. */
typedef struct bsp_audio_ops
{
    bool (*is_available)(void); /**< Report codec availability. */
    esp_err_t (*configure)(const bsp_audio_config_t *config); /**< Set format. */
    esp_err_t (*start)(void); /**< Enable full-duplex streaming. */
    esp_err_t (*stop)(void); /**< Disable full-duplex streaming. */
    esp_err_t (*write)(void *data, size_t size, size_t *written,
                       uint32_t timeout_ms); /**< Write PCM frames. */
    esp_err_t (*read)(void *data, size_t size, size_t *read,
                      uint32_t timeout_ms); /**< Read PCM frames. */
    esp_err_t (*set_volume)(uint8_t volume); /**< Set output volume. */
    uint8_t (*get_volume)(void); /**< Return output volume. */
    esp_err_t (*set_mute)(bool muted); /**< Set output mute. */
    bool (*get_mute)(void); /**< Return output mute. */
    esp_err_t (*set_pa)(bool enabled); /**< Set NS4150B power amplifier. */
} bsp_audio_ops_t;

/** @brief Product file volume operations. */
typedef struct bsp_sd_ops
{
    bool (*is_available)(void); /**< Report SD wiring availability. */
    esp_err_t (*mount)(const bsp_sd_config_t *config); /**< Remount requires the same path, file limit and allocation unit. */
    esp_err_t (*unmount)(void); /**< Unmount the card. */
    bool (*is_mounted)(void); /**< Report current mount state. */
    const char *(*get_mount_point)(void); /**< Return the active mount path or NULL. */
    /**
     * @brief Erase the mounted card and mount it again.
     *
     * Destructive. Returns ESP_OK only after the reformatted filesystem is
     * mounted again and its capacity is readable, so a caller never treats a
     * half-completed format as success.
     */
    esp_err_t (*format)(const bsp_sd_config_t *config);
    /**
     * @brief Read total and free bytes of the mounted filesystem.
     *
     * @param total_bytes receives the filesystem capacity.
     * @param free_bytes receives the currently available bytes.
     *
     * @return ESP_OK on success; ESP_ERR_INVALID_STATE while unmounted.
     */
    esp_err_t (*get_space)(uint64_t *total_bytes, uint64_t *free_bytes);
    esp_err_t (*sync)(void); /**< Flush cached media while holding a maintenance lease. */
} bsp_sd_ops_t;

/** @brief File volume operations. Legacy SD boards use the same contract. */
typedef bsp_sd_ops_t bsp_media_ops_t;

/** @brief Camera pixel formats. */
typedef enum bsp_camera_pixel_format
{
    BSP_CAMERA_PIXEL_FORMAT_RGB565 = 0, /**< Native little-endian RGB565. */
    BSP_CAMERA_PIXEL_FORMAT_UYVY, /**< Packed BT.601 limited-range U0 Y0 V0 Y1. */
} bsp_camera_pixel_format_t;

/**
 * @brief Borrowed camera frame owned by the BSP camera driver.
 *
 * Valid until release_frame() returns it; a stop request does not invalidate
 * a borrowed frame until it is released.
 */
typedef struct bsp_camera_frame
{
    void *data;      /**< Borrowed pixel data; NULL on acquisition failure. */
    size_t size;     /**< Valid byte count of data. */
    uint32_t width;  /**< Frame width in pixels. */
    uint32_t height; /**< Frame height in pixels. */
    uint32_t stride; /**< Bytes per row. */
    bsp_camera_pixel_format_t pixel_format; /**< Pixel format of data. */
    uint32_t sequence; /**< BSP-assigned monotonically increasing frame number. */
} bsp_camera_frame_t;

/**
 * @brief Board camera streaming operations.
 *
 * Board initialization only probes the camera; start() opens the capture
 * stream explicitly. Frames are borrowed by a single consumer until
 * release_frame(); at most one frame may be outstanding at a time.
 * stop() requests cancellation and wakes acquire_frame() waiters, then waits
 * for outstanding frames to be returned before cleaning up; if it times out,
 * resources are kept so stop() can be retried.
 */
typedef struct bsp_camera_ops
{
    bool (*is_available)(void); /**< Report whether the camera was probed and is usable. */
    esp_err_t (*start)(void);   /**< Allocate buffers and start the sensor stream. */
    esp_err_t (*stop)(void);    /**< Request stop, await frame return, then release resources. */
    /**
     * @brief Dequeue the next frame while streaming is active.
     *
     * @param frame receives the borrowed frame view on success.
     * @param timeout_ms maximum wait in milliseconds; 0 performs one poll.
     *
     * @return ESP_OK on success; ESP_ERR_INVALID_ARG for NULL frame;
     *         ESP_ERR_INVALID_STATE if not streaming, stopping, or a frame is
     *         still outstanding; ESP_ERR_TIMEOUT when no frame arrived in time.
     */
    esp_err_t (*acquire_frame)(bsp_camera_frame_t *frame, uint32_t timeout_ms);
    /**
     * @brief Return an acquired frame buffer; allowed while stop() is pending.
     *
     * @param frame is a frame previously filled by acquire_frame().
     *
     * @return ESP_OK on success; ESP_ERR_INVALID_ARG for NULL frame;
     *         ESP_ERR_INVALID_STATE when no frame is currently held.
     */
    esp_err_t (*release_frame)(bsp_camera_frame_t *frame);
    /** @brief Optional continuous fill light. stop() always extinguishes it. */
    esp_err_t (*set_light)(bool enabled);
    uint32_t max_fps; /**< Highest capture rate of the supported sensor modes, or zero if unknown. */
} bsp_camera_ops_t;

/** @brief Board input registration and sleep-handshake operations. */
typedef struct bsp_input_ops
{
    esp_err_t (*register_handler)(bsp_input_cb_t cb,
                                  void *user_data); /**< Register consumer. */
    esp_err_t (*unregister_handler)(void); /**< Remove consumer and drain. */
    esp_err_t (*prepare_sleep)(uint32_t timeout_ms); /**< Pause sampling. */
    esp_err_t (*complete_sleep)(uint32_t timeout_ms); /**< Resume sampling. */
} bsp_input_ops_t;

/**
 * @brief Initialize the selected board and commit its HAL registry.
 *
 * @return ESP_OK on success; otherwise an ESP-IDF error.
 */
esp_err_t bsp_init(void);

/**
 * @brief Release all board resources after consumers have stopped.
 *
 * @return ESP_OK on success; otherwise the first cleanup error.
 */
esp_err_t bsp_deinit(void);

/**
 * @brief Report whether the BSP transaction committed successfully.
 *
 * @return true when ready; false otherwise.
 */
bool bsp_is_initialized(void);

/**
 * @brief Return the current BSP lifecycle state.
 *
 * @return Current transactional lifecycle state.
 */
bsp_init_state_t bsp_get_init_state(void);

/**
 * @brief Return capabilities committed by the latest successful init.
 *
 * @return Capability mask when ready; BSP_CAPABILITY_NONE otherwise.
 */
bsp_capabilities_t bsp_get_capabilities(void);

/**
 * @brief Copy the board light-sleep wake descriptor.
 *
 * @param descriptor receives the committed wake sources.
 *
 * @return ESP_OK when ready; otherwise an ESP-IDF error.
 */
esp_err_t bsp_get_wakeup_descriptor(bsp_wakeup_descriptor_t *descriptor);

/**
 * @brief Return committed display dimensions.
 *
 * @return Display dimensions, or zero dimensions when not ready.
 */
bsp_display_metrics_t bsp_display_get_metrics(void);

/**
 * @brief Return the committed LCD and touch handles.
 *
 * @return Borrowed, immutable port pointer while the BSP state is
 *         BSP_INIT_STATE_READY; NULL otherwise.
 *
 * @warning This getter does not acquire a lifecycle lease. Stop all consumers
 *          before bsp_deinit() begins, and do not retain or use the pointer
 *          after deinitialization begins. Copying the port does not extend the
 *          lifetime of its LCD or touch handles.
 */
const bsp_display_port_t *bsp_display_get_port(void);

/**
 * @brief Copy a complete display port into the initializing registry.
 *
 * @param port is the complete board display port.
 *
 * @return ESP_OK on success; otherwise an ESP-IDF error.
 */
esp_err_t bsp_display_set_port(const bsp_display_port_t *port);

/**
 * @brief Acquire exclusive access to the committed display port.
 *
 * The BSP lifecycle owner acquires the lease before exposing the display port
 * to consumers. Only one lease may be held at a time and it must be released,
 * with the same value returned here, before another acquire or bsp_deinit().
 *
 * @param owner is a static diagnostic name; may be NULL.
 * @param lease receives the acquired lease on success.
 * @return ESP_OK on success; ESP_ERR_INVALID_ARG for a NULL lease;
 *         ESP_ERR_INVALID_STATE when the BSP is not READY, the display port is
 *         not committed, or another consumer already holds the lease.
 */
esp_err_t bsp_display_acquire(const char *owner, bsp_display_lease_t *lease);

/**
 * @brief Release a display lease acquired by bsp_display_acquire().
 *
 * @param lease is the value returned by bsp_display_acquire().
 * @return ESP_OK on success; ESP_ERR_INVALID_ARG for a zero or stale lease.
 */
esp_err_t bsp_display_release(const bsp_display_lease_t *lease);

/**
 * @brief Release the display lease and tear the BSP down in one transaction.
 *
 * Atomically consumes the lease and enters BSP_INIT_STATE_DEINITIALIZING, so no
 * new acquire can interleave between the release and bsp_deinit(). Use this in
 * the lifecycle unwind instead of bsp_display_release() followed by a separate
 * bsp_deinit().
 *
 * @param lease is the value returned by bsp_display_acquire().
 * @return ESP_OK on success (or when already uninitialized); otherwise an
 *         argument or board cleanup error. A board cleanup failure leaves the
 *         BSP in BSP_INIT_STATE_FAILED; call bsp_deinit() to retry.
 */
esp_err_t bsp_display_release_and_deinit(const bsp_display_lease_t *lease);

/**
 * @brief Report whether the committed display port is currently leased.
 *
 * @return true when a consumer holds the display lease.
 */
bool bsp_display_is_leased(void);

/**
 * @brief Register complete screen operations during BSP initialization.
 *
 * @param ops is the operation table copied into the registry.
 *
 * @return ESP_OK on success; otherwise an ESP-IDF error.
 */
esp_err_t bsp_hal_register_screen(const bsp_screen_ops_t *ops);

/**
 * @brief Register complete RTC operations during BSP initialization.
 *
 * @param ops is the operation table copied into the registry.
 *
 * @return ESP_OK on success; otherwise an ESP-IDF error.
 */
esp_err_t bsp_hal_register_rtc(const bsp_rtc_ops_t *ops);

/**
 * @brief Register complete PMU operations during BSP initialization.
 *
 * @param ops is the operation table copied into the registry.
 *
 * @return ESP_OK on success; otherwise an ESP-IDF error.
 */
esp_err_t bsp_hal_register_power(const bsp_power_ops_t *ops);

/** @brief Register complete IMU operations during BSP initialization. */
esp_err_t bsp_hal_register_imu(const bsp_imu_ops_t *ops);

/** @brief Register complete audio operations during BSP initialization. */
esp_err_t bsp_hal_register_audio(const bsp_audio_ops_t *ops);

/** @brief Register the product file volume during BSP initialization. */
esp_err_t bsp_hal_register_media(const bsp_media_ops_t *ops);

/** @brief Register complete SD operations during BSP initialization. */
esp_err_t bsp_hal_register_sd(const bsp_sd_ops_t *ops);

/**
 * @brief Register complete camera operations during BSP initialization.
 *
 * @param ops is the complete operation table copied into the registry.
 *
 * @return ESP_OK on success; ESP_ERR_INVALID_ARG for an incomplete table;
 *         ESP_ERR_INVALID_STATE when BSP initialization is not in progress.
 */
esp_err_t bsp_hal_register_camera(const bsp_camera_ops_t *ops);

/**
 * @brief Register complete input operations during BSP initialization.
 *
 * @param ops is the operation table copied into the registry.
 *
 * @return ESP_OK on success; otherwise an ESP-IDF error.
 */
esp_err_t bsp_hal_register_input(const bsp_input_ops_t *ops);

/**
 * @brief Return committed screen operations.
 *
 * @return Borrowed, immutable operation table while the BSP state is
 *         BSP_INIT_STATE_READY; NULL otherwise.
 *
 * @warning This getter does not acquire a lifecycle lease. Stop all consumers
 *          before bsp_deinit() begins, and do not retain or invoke the table
 *          after deinitialization begins.
 */
const bsp_screen_ops_t *bsp_hal_get_screen(void);

/**
 * @brief Return committed RTC operations.
 *
 * @return Borrowed, immutable operation table while the BSP state is
 *         BSP_INIT_STATE_READY; NULL otherwise.
 *
 * @warning This getter does not acquire a lifecycle lease. Stop all consumers
 *          before bsp_deinit() begins, and do not retain or invoke the table
 *          after deinitialization begins.
 */
const bsp_rtc_ops_t *bsp_hal_get_rtc(void);

/**
 * @brief Return committed PMU operations.
 *
 * @return Borrowed, immutable operation table while the BSP state is
 *         BSP_INIT_STATE_READY; NULL otherwise.
 *
 * @warning This getter does not acquire a lifecycle lease. Stop all consumers
 *          before bsp_deinit() begins, and do not retain or invoke the table
 *          after deinitialization begins.
 */
const bsp_power_ops_t *bsp_hal_get_power(void);

/** @brief Return committed IMU operations. */
const bsp_imu_ops_t *bsp_hal_get_imu(void);

/** @brief Return committed audio operations. */
const bsp_audio_ops_t *bsp_hal_get_audio(void);

/** @brief Return the committed product file volume operations. */
const bsp_media_ops_t *bsp_hal_get_media(void);

/** @brief Return committed SD operations on boards with a card slot. */
const bsp_sd_ops_t *bsp_hal_get_sd(void);

/**
 * @brief Return committed camera operations.
 *
 * @return Borrowed, immutable operation table while the BSP state is
 *         BSP_INIT_STATE_READY and a camera was registered; NULL otherwise.
 *
 * @warning This getter does not acquire a lifecycle lease. Stop all consumers
 *          before bsp_deinit() begins, and do not retain or invoke the table
 *          after deinitialization begins.
 */
const bsp_camera_ops_t *bsp_hal_get_camera(void);

/**
 * @brief Identify a removable camera's left expansion connector even when probing failed.
 * @return Static connector label, or NULL for boards without this socket.
 */
const char *bsp_hal_get_camera_left_connector(void);

/**
 * @brief Return committed input operations.
 *
 * @return Borrowed, immutable operation table while the BSP state is
 *         BSP_INIT_STATE_READY; NULL otherwise.
 *
 * @warning This getter does not acquire a lifecycle lease. Stop all consumers
 *          before bsp_deinit() begins, and do not retain or invoke the table
 *          after deinitialization begins.
 */
const bsp_input_ops_t *bsp_hal_get_input(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_HAL_H__ */
