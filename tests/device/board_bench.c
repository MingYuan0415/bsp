/* Standalone hardware run in a disposable firmware tree. No UI or services
 * own the HAL during this test. SD writes require an explicit test build. */
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/spi_master.h"
#include "driver/i2s_std.h"
#include "driver/gpio.h"
#include "board_audio_pins.h"
#include "driver/i2c_master.h"
#include "esp_lcd_io_spi.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "bench_result.h"
#include "esp_timer.h"
#include "bsp_hal.h"

#define DBG_TAG "board_bench"
#include "mt_log.h"
#define DMA_CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)
#ifndef BENCH_BASE_ONLY
    #define BENCH_BASE_ONLY 0
#endif
#ifndef BENCH_SECONDS
    #define BENCH_SECONDS 120
#endif

/* Linker wrappers are confined to this standalone test image. Production
 * profiles, including the transfer bounds exposed to LVGL, stay unchanged. */
typedef struct bench_display
{
    unsigned rows;
    unsigned queue;
} bench_display_t;

#if CONFIG_IDF_TARGET_ESP32P4
static const bench_display_t s_profiles[] = {{20, 2}, {12, 2}, {20, 1}, {24, 2}, {32, 1}};
#else
static const bench_display_t s_profiles[] = {{5, 1}, {10, 1}, {16, 1}, {5, 2}, {10, 2}};
#endif
static unsigned s_profile;
static const unsigned s_dma[][2] = {{6, 240}, {4, 240}, {6, 160}, {4, 160}};
static unsigned s_audio;
static bench_summary_t s_summary;

/* Only the sweep task records results, including the joined SD worker. */
static void _bench_report(const char *name, bench_result_t result)
{
    bench_record(&s_summary, result);
    if (result == BENCH_FAIL)
    {
        LOG_E("profile=%u check=%s result=FAIL", s_profile, name);
    }
    else
    {
        LOG_I("profile=%u check=%s result=%s", s_profile, name,
              result == BENCH_SKIP ? "SKIP" : "PASS");
    }
}

static void _bench_check(const char *name, bool passed)
{
    _bench_report(name, passed ? BENCH_PASS : BENCH_FAIL);
}

esp_err_t __real_spi_bus_initialize(spi_host_device_t host, const spi_bus_config_t *config, spi_dma_chan_t dma);
esp_err_t __wrap_spi_bus_initialize(spi_host_device_t host, const spi_bus_config_t *config, spi_dma_chan_t dma)
{
    spi_bus_config_t test = *config;
    if (host == SPI2_HOST)
    {
        test.max_transfer_sz = config->max_transfer_sz / s_profiles[0].rows * s_profiles[s_profile].rows;
    }
    return __real_spi_bus_initialize(host, &test, dma);
}

esp_err_t __real_esp_lcd_new_panel_io_spi(esp_lcd_spi_bus_handle_t bus,
        const esp_lcd_panel_io_spi_config_t *config, esp_lcd_panel_io_handle_t *io);
esp_err_t __wrap_esp_lcd_new_panel_io_spi(esp_lcd_spi_bus_handle_t bus,
        const esp_lcd_panel_io_spi_config_t *config, esp_lcd_panel_io_handle_t *io)
{
    esp_lcd_panel_io_spi_config_t test = *config;
    test.trans_queue_depth = s_profiles[s_profile].queue;
    return __real_esp_lcd_new_panel_io_spi(bus, &test, io);
}

esp_err_t __real_i2s_new_channel(const i2s_chan_config_t *config, i2s_chan_handle_t *tx, i2s_chan_handle_t *rx);
esp_err_t __wrap_i2s_new_channel(const i2s_chan_config_t *config, i2s_chan_handle_t *tx, i2s_chan_handle_t *rx)
{
    i2s_chan_config_t test = *config;
    test.dma_desc_num = s_dma[s_audio][0];
    test.dma_frame_num = s_dma[s_audio][1];
    return __real_i2s_new_channel(&test, tx, rx);
}

#if CONFIG_IDF_TARGET_ESP32P4 && BENCH_TEST_CARD
#include "board_sdmmc.h"
#include "p4_radio_runtime.h"
static uint32_t s_sd_khz = 20000;
void __real_board_sdmmc_config_init(board_sdmmc_config_t *config);
void __wrap_board_sdmmc_config_init(board_sdmmc_config_t *config)
{
    __real_board_sdmmc_config_init(config);
    config->max_freq_khz = s_sd_khz;
}
#endif

#if CONFIG_IDF_TARGET_ESP32S3
    #include "bench_rtc.h"
    static bench_rtc_t s_alarm;
    static bool s_check_alarm;
#endif

esp_err_t __real_i2c_master_bus_add_device(i2c_master_bus_handle_t bus, const i2c_device_config_t *config,
        i2c_master_dev_handle_t *device);
esp_err_t __wrap_i2c_master_bus_add_device(i2c_master_bus_handle_t bus, const i2c_device_config_t *config,
        i2c_master_dev_handle_t *device)
{
    i2c_device_config_t test = *config;
    if (config->device_address == 0x34 && s_profile == 4)
    {
        test.scl_speed_hz = 400000;
    }
    const esp_err_t result = __real_i2c_master_bus_add_device(bus, &test, device);
#if CONFIG_IDF_TARGET_ESP32S3
    if (result == ESP_OK && config->device_address == 0x51)
    {
        s_alarm.device = *device;
    }
#endif
    return result;
}

static void _memory(const char *phase)
{
    LOG_I("%s internal=%u dma=%u largest=%u min=%u", phase,
          (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
          (unsigned)heap_caps_get_free_size(DMA_CAPS),
          (unsigned)heap_caps_get_largest_free_block(DMA_CAPS),
          (unsigned)heap_caps_get_minimum_free_size(DMA_CAPS));
}

#if BENCH_TEST_CARD
static esp_err_t _transfer(size_t block)
{
    const char *path = "/sdcard/MTBENCH.TMP";
    uint8_t *buffer = heap_caps_malloc(block, MALLOC_CAP_8BIT);
    if (buffer == NULL)
    {
        return ESP_ERR_NO_MEM;
    }
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0)
    {
        free(buffer);
        return ESP_FAIL;
    }
    const size_t bytes = 512U * 1024U;
    int64_t start = esp_timer_get_time();
    esp_err_t result = ESP_FAIL;
    for (size_t i = 0; i < bytes; i += block)
    {
        memset(buffer, (int)(i / block), block);
        if (write(fd, buffer, block) != (ssize_t)block)
        {
            goto done;
        }
    }
    if (close(fd) != 0)
    {
        fd = -1;
        goto done;
    }
    int64_t written = esp_timer_get_time();
    fd = open(path, O_RDONLY);
    if (fd < 0)
    {
        goto done;
    }
    for (size_t i = 0; i < bytes; i += block)
    {
        if (read(fd, buffer, block) != (ssize_t)block)
        {
            goto done;
        }
        for (size_t j = 0; j < block; ++j)
        {
            if (buffer[j] != (uint8_t)(i / block))
            {
                goto done;
            }
        }
    }
    LOG_I("sd bytes=%u block=%u write_us=%lld read_verify_us=%lld",
          (unsigned)bytes, (unsigned)block, written - start, esp_timer_get_time() - written);
    result = ESP_OK;
done:
    if (fd >= 0 && close(fd) != 0)
    {
        result = ESP_FAIL;
    }
    free(buffer);
    return unlink(path) == 0 ? result : ESP_FAIL;
}

static esp_err_t _card(void)
{
    const bsp_sd_ops_t *sd = bsp_hal_get_sd();
    if (sd == NULL)
    {
        return ESP_ERR_NOT_SUPPORTED;
    }
    const bsp_sd_config_t config = {.mount_point = "/sdcard", .max_files = 5};
    const size_t blocks[] = {512, 4096, 16384, 32768};
    for (unsigned round = 0; round < 3; round++)
    {
        esp_err_t result = sd->mount(&config);
        uint64_t total = 0;
        uint64_t available = 0;
        if (result == ESP_OK)
        {
            result = sd->get_space(&total, &available);
        }
        if (result == ESP_OK && available < 2U * 1024U * 1024U)
        {
            result = ESP_ERR_NO_MEM;
        }
        for (unsigned i = 0; result == ESP_OK && i < sizeof(blocks) / sizeof(blocks[0]); i++)
        {
            result = _transfer(blocks[i]);
        }
        esp_err_t cleanup = sd->unmount();
        if (result != ESP_OK || cleanup != ESP_OK)
        {
            return result != ESP_OK ? result : cleanup;
        }
    }
    return ESP_OK;
}
#endif

static esp_err_t _stream(void)
{
    const bsp_audio_ops_t *audio = bsp_hal_get_audio();
    const bsp_audio_config_t config = {.sample_rate_hz = 48000, .bits_per_sample = 16, .channels = 2};
    if (audio == NULL || audio->configure(&config) != ESP_OK || audio->set_pa(false) != ESP_OK)
    {
        return ESP_FAIL;
    }
    esp_err_t result = audio->start();
    _memory("stream");
    uint8_t samples[960] = {0};
    for (unsigned i = 0; i < 100 && result == ESP_OK; ++i)
    {
        size_t count = 0;
        memset(samples, 0, sizeof(samples));
        result = audio->write(samples, sizeof(samples), &count, 100);
        if (result != ESP_OK || count != sizeof(samples) ||
                audio->read(samples, sizeof(samples), &count, 100) != ESP_OK || count != sizeof(samples))
        {
            result = ESP_FAIL;
        }
    }
    return audio->stop() == ESP_OK ? result : ESP_FAIL;
}

/* A raw controller experiment. It never enables the PA or accesses codec
 * registers and cannot be selected by production playback. */
static void _measure_raw_audio(bool duplex)
{
    i2s_chan_handle_t tx = NULL;
    i2s_chan_handle_t rx = NULL;
    const i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    const i2s_std_config_t config =
    {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(48000),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = BOARD_AUDIO_I2S_MCLK_GPIO,
            .bclk = BOARD_AUDIO_I2S_BCLK_GPIO,
            .ws = BOARD_AUDIO_I2S_LRCK_GPIO,
            .dout = BOARD_AUDIO_I2S_DOUT_GPIO,
            .din = duplex ? BOARD_AUDIO_I2S_DIN_GPIO : I2S_GPIO_UNUSED,
        },
    };
    ESP_ERROR_CHECK(i2s_new_channel(&channel, &tx, duplex ? &rx : NULL));
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx, &config));
    if (rx)
    {
        ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx, &config));
        ESP_ERROR_CHECK(i2s_channel_enable(rx));
    }
    ESP_ERROR_CHECK(i2s_channel_enable(tx));
    _memory(duplex ? "raw_duplex" : "raw_tx");
    bool complete = true;
    uint8_t silence[960] = {0};
    for (unsigned i = 0; i < 100; ++i)
    {
        size_t count;
        ESP_ERROR_CHECK(i2s_channel_write(tx, silence, sizeof(silence), &count, 100));
        if (count != sizeof(silence))
        {
            complete = false;
            break;
        }
    }
    ESP_ERROR_CHECK(i2s_channel_disable(tx));
    if (rx)
    {
        ESP_ERROR_CHECK(i2s_channel_disable(rx));
        ESP_ERROR_CHECK(i2s_del_channel(rx));
    }
    ESP_ERROR_CHECK(i2s_del_channel(tx));
    _bench_check(duplex ? "raw_duplex" : "raw_tx", complete);
}

#if CONFIG_IDF_TARGET_ESP32P4
static void _edge(void *task)
{
    BaseType_t wake = pdFALSE;
    vTaskNotifyGiveFromISR(task, &wake);
    if (wake)
    {
        portYIELD_FROM_ISR();
    }
}

static void _measure_idle(const bsp_input_ops_t *input)
{
    const gpio_num_t pins[] = {GPIO_NUM_35, GPIO_NUM_49};
    ESP_ERROR_CHECK(input->prepare_sleep(500));
    const esp_err_t install = gpio_install_isr_service(0);
    if (install != ESP_ERR_INVALID_STATE)
    {
        ESP_ERROR_CHECK(install);
    }
    for (unsigned i = 0; i < 2; ++i)
    {
        ESP_ERROR_CHECK(gpio_set_intr_type(pins[i], GPIO_INTR_ANYEDGE));
        ESP_ERROR_CHECK(gpio_isr_handler_add(pins[i], _edge, xTaskGetCurrentTaskHandle()));
    }
    unsigned edges = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5000));
    for (unsigned i = 0; i < 2; ++i)
    {
        ESP_ERROR_CHECK(gpio_isr_handler_remove(pins[i]));
        ESP_ERROR_CHECK(gpio_set_intr_type(pins[i], GPIO_INTR_DISABLE));
    }
    if (install == ESP_OK)
    {
        gpio_uninstall_isr_service();
    }
    LOG_I("idle_edges=%u home=%d power=%d", edges, gpio_get_level(pins[0]), gpio_get_level(pins[1]));
    ESP_ERROR_CHECK(input->complete_sleep(500));
}
#endif

static int _compare(const void *left, const void *right)
{
    int32_t a = *(const int32_t *)left;
    int32_t b = *(const int32_t *)right;
    return (a > b) - (a < b);
}

#if BENCH_TEST_CARD
typedef struct bench_load
{
    TaskHandle_t owner;
    esp_err_t result;
} bench_load_t;

static void _load(void *arg)
{
    bench_load_t *load = arg;
    TaskHandle_t owner = load->owner;
    load->result = _card();
    xTaskNotifyGive(owner);
    vTaskDelete(NULL);
}
#endif

#if CONFIG_IDF_TARGET_ESP32S3
static void _measure_imu(void)
{
    const bsp_imu_ops_t *imu = bsp_hal_get_imu();
    if (!imu || imu->set_enabled(true) != ESP_OK)
    {
        _bench_report("imu", BENCH_FAIL);
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(100));
    unsigned count = 0, ready = 0, levels = 0, active = 0, changes = 0;
    int64_t total = 0;
    uint32_t first = 0;
    bsp_imu_sample_t sample = {0};
    TickType_t next = xTaskGetTickCount();
    const int64_t start = esp_timer_get_time();
    for (; count < 201; ++count)
    {
        const uint32_t previous = sample.sensor_timestamp;
        const int64_t begin = esp_timer_get_time();
        if (imu->read(&sample) != ESP_OK)
        {
            LOG_E("IMU read failed");
            break;
        }
        total += esp_timer_get_time() - begin;
        if (!count)
        {
            first = sample.sensor_timestamp;
        }
        else if (sample.sensor_timestamp != previous)
        {
            ++changes;
        }
        ready += sample.data_ready;
        levels += sample.interrupt_level_valid;
        active += sample.interrupt_active;
        if (count < 200)
        {
            xTaskDelayUntil(&next, pdMS_TO_TICKS(10));
        }
    }
    const int64_t elapsed = esp_timer_get_time() - start;
    const esp_err_t stop = imu->set_enabled(false);
    _bench_check("imu", count == 201 && changes > 0 && levels == count && stop == ESP_OK);
    LOG_I("imu=%u ready=%u int_valid=%u high=%u changes=%u ticks=%lu elapsed_us=%lld mean_us=%lld stop=%s",
          count, ready, levels, active, changes, (unsigned long)((sample.sensor_timestamp - first) & 0xffffffU),
          elapsed, count ? total / count : 0, esp_err_to_name(stop));
    LOG_I("accel_mps2=%.3f,%.3f,%.3f gyro_dps=%.3f,%.3f,%.3f temp_c=%.2f",
          sample.accel_mps2[0], sample.accel_mps2[1], sample.accel_mps2[2],
          sample.gyro_dps[0], sample.gyro_dps[1], sample.gyro_dps[2], sample.temperature_c);
}

static bool _measure_rtc(void)
{
    const bsp_rtc_ops_t *rtc = bsp_hal_get_rtc();
    s_alarm.rtc = rtc;
    struct tm now = {0};
    const esp_err_t snapshot = bench_rtc_snapshot(&s_alarm, &now);
    if (snapshot != ESP_OK)
    {
        bsp_rtc_alarm_status_t status = {0};
        bool active = false;
        const bool valid = rtc && rtc->alarm_get_status(&status) == ESP_OK &&
                           rtc->alarm_poll_interrupt(&active) == ESP_OK;
        _bench_report("rtc", snapshot == ESP_ERR_INVALID_STATE && valid ? BENCH_SKIP : BENCH_FAIL);
        LOG_W("RTC snapshot=%s status_valid=%u enabled=%u pending=%u line=%u",
              esp_err_to_name(snapshot), valid, status.enabled, status.pending, active);
        return true;
    }
    bsp_rtc_alarm_status_t alarm = {0};
    bool line = false;
    const bsp_rtc_alarm_config_t config = {.match_second = true, .second = (now.tm_sec + 2) % 60};
    esp_err_t result = rtc->alarm_configure(&config);
    for (unsigned i = 0; i < 30 && result == ESP_OK && !line; ++i)
    {
        vTaskDelay(pdMS_TO_TICKS(100));
        result = rtc->alarm_poll_interrupt(&line);
    }
    if (result == ESP_OK)
    {
        result = rtc->alarm_get_status(&alarm);
    }
    const bool fired = result == ESP_OK && line && alarm.enabled && alarm.pending;
    const esp_err_t restore = bench_rtc_restore(&s_alarm);
    _bench_check("rtc", fired && restore == ESP_OK);
    LOG_I("rtc=%s fired=%u restore=%s", esp_err_to_name(result), fired, esp_err_to_name(restore));
    if (restore != ESP_OK)
    {
        LOG_E("RTC recovery needed AIE=0 AF=0 EXIO3=1 registers 0B-0F:");
        LOG_E("%02x %02x %02x %02x %02x", s_alarm.fields[0], s_alarm.fields[1],
              s_alarm.fields[2], s_alarm.fields[3], s_alarm.fields[4]);
        return false;
    }
    s_check_alarm = s_alarm.all_disabled;
    return true;
}
#endif

static void _draw_frame(const bsp_display_port_t *port, const uint16_t *pixels)
{
    for (int y = 0; y < port->height; y += 60)
    {
        int end = y + 60 < port->height ? y + 60 : port->height;
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(port->panel, 0, y, port->width, end, pixels));
    }
    ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(port->panel_io, -1, NULL, 0));
}

static void _resume_screen(const bsp_screen_ops_t *screen, const bsp_display_port_t *port, const uint16_t *pixels)
{
    ESP_ERROR_CHECK(screen->resume_prepare());
    _draw_frame(port, pixels);
    ESP_ERROR_CHECK(screen->resume_commit());
}

static bool _measure(void)
{
#if CONFIG_IDF_TARGET_ESP32S3
    s_alarm = (bench_rtc_t)
    {
        0
    };
    s_check_alarm = false;
#endif
    ESP_ERROR_CHECK(bsp_init());
    bsp_display_lease_t lease;
    ESP_ERROR_CHECK(bsp_display_acquire(DBG_TAG, &lease));
    const bsp_display_port_t *port = bsp_display_get_port();
    const bsp_screen_ops_t *screen = bsp_hal_get_screen();
    const bsp_input_ops_t *input = bsp_hal_get_input();
    const bsp_power_ops_t *power = bsp_hal_get_power();
    size_t limit = 0;
    ESP_ERROR_CHECK(spi_bus_get_max_transaction_len(SPI2_HOST, &limit));
    LOG_I("rows=%u queue=%u actual_bytes=%u", s_profiles[s_profile].rows,
          s_profiles[s_profile].queue, (unsigned)limit);
    _memory("init");
    _bench_check("pmu_available", power != NULL);
    if (power)
    {
        bsp_power_info_t info;
        ESP_ERROR_CHECK(power->get_info(&info));
        LOG_I("vbus=%u system=%u battery=%u percent=%d", info.vbus_voltage_mv,
              info.system_voltage_mv, info.battery_voltage_mv, info.battery_percent);
    }
    for (unsigned i = 0; i < 1000; ++i)
    {
        ESP_ERROR_CHECK(input->prepare_sleep(500));
        ESP_ERROR_CHECK(input->complete_sleep(500));
    }
    _bench_report("pause_resume", BENCH_PASS);
    LOG_I("pause_resume=1000");
    ESP_ERROR_CHECK(screen->set_brightness(76));
#if BENCH_TEST_CARD
    bool card_ready = false;
#endif
    if (s_profile == 0)
    {
        _measure_raw_audio(true);
        _measure_raw_audio(false);
#if CONFIG_IDF_TARGET_ESP32P4
        _measure_idle(input);
#elif CONFIG_IDF_TARGET_ESP32S3
        bsp_wakeup_descriptor_t wake = {0};
        ESP_ERROR_CHECK(bsp_get_wakeup_descriptor(&wake));
        LOG_I("wake_mask=%llx active_low=%llx", wake.gpio_mask, wake.active_low_mask);
        _measure_imu();
        if (!_measure_rtc())
        {
            ESP_ERROR_CHECK(bsp_display_release_and_deinit(&lease));
            return false;
        }
#endif
        for (s_audio = 0; s_audio < sizeof(s_dma) / sizeof(s_dma[0]); ++s_audio)
        {
            const esp_err_t audio = _stream();
            _bench_check("audio_dma", audio == ESP_OK);
            LOG_I("dma=%u/%u audio=%s", s_dma[s_audio][0], s_dma[s_audio][1], esp_err_to_name(audio));
        }
        s_audio = 0;
        unsigned restarts = 0;
        while (restarts < 16 && _stream() == ESP_OK)
        {
            ++restarts;
        }
        _bench_check("audio_restarts", restarts == 16);
        LOG_I("audio_restarts=%u", restarts);
        _memory("after_restarts");
#if BENCH_TEST_CARD
        const esp_err_t card = _card();
        card_ready = card == ESP_OK;
        _bench_check("card20", card_ready);
        LOG_I("card20=%s", esp_err_to_name(card));
#if CONFIG_IDF_TARGET_ESP32P4
        if (card == ESP_OK)
        {
            s_sd_khz = 40000;
            const esp_err_t fast = _card();
            card_ready = fast == ESP_OK;
            _bench_check("card40", card_ready);
            LOG_I("card40=%s", esp_err_to_name(fast));
            s_sd_khz = 20000;
        }
        else
        {
            _bench_report("card40", BENCH_SKIP);
        }
#endif
#else
        _bench_report("card", BENCH_SKIP);
#endif
    }
    _memory("after_io");
    uint16_t *pixels = heap_caps_calloc(port->width * 60, sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    int32_t *times = heap_caps_malloc(8192 * sizeof(int32_t), MALLOC_CAP_SPIRAM);
    if (!pixels || !times)
    {
        _bench_report("display_buffers", BENCH_FAIL);
        goto done;
    }
    _resume_screen(screen, port, pixels);
#if BENCH_TEST_CARD
    bench_load_t load = {.owner = xTaskGetCurrentTaskHandle(), .result = ESP_FAIL};
    if (card_ready)
    {
        (void)ulTaskNotifyTake(pdTRUE, 0);
        if (xTaskCreatePinnedToCore(_load, "sd_load", 8192, &load, 4, NULL,
                                    CONFIG_MAIN_PROJECT_TASK_CORE_ID) != pdPASS)
        {
            _bench_report("sd_load_task", BENCH_FAIL);
            goto done;
        }
    }
#endif
    for (int run = 0; run <= 3; ++run)
    {
        const bool monitor = heap_caps_monitor_local_minimum_free_size_start() == ESP_OK;
        const size_t before = heap_caps_get_free_size(DMA_CAPS);
        int64_t start = esp_timer_get_time();
        unsigned frames = 0;
        unsigned polls = 0;
        int64_t poll_us = 0;
        int64_t duration = (run ? BENCH_SECONDS : 30) * 1000000LL;
        while (esp_timer_get_time() - start < duration)
        {
            int64_t frame = esp_timer_get_time();
            _draw_frame(port, pixels);
            times[frames++ % 8192] = esp_timer_get_time() - frame;
            if (power && frames % 10 == 0)
            {
                bsp_power_info_t info;
                int64_t tick = esp_timer_get_time();
                ESP_ERROR_CHECK(power->get_info(&info));
                poll_us += esp_timer_get_time() - tick;
                ++polls;
            }
            vTaskDelay(1);
        }
#if BENCH_TEST_CARD
        if (card_ready && run == 0)
        {
            (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            _bench_check("card_during_draw", load.result == ESP_OK);
            card_ready = load.result == ESP_OK;
            LOG_I("card_during_draw=%s", esp_err_to_name(load.result));
        }
#endif
        if (monitor)
        {
            const size_t low = heap_caps_get_minimum_free_size(DMA_CAPS);
            ESP_ERROR_CHECK(heap_caps_monitor_local_minimum_free_size_stop());
            LOG_I("window=%d dma_before=%u dma_min=%u", run, (unsigned)before, (unsigned)low);
        }
        _bench_check("draw_window", monitor && frames != 0);
        if (frames == 0)
        {
            goto done;
        }
        unsigned count = frames > 8192 ? 8192 : frames;
        qsort(times, count, sizeof(*times), _compare);
        LOG_I("run=%d frames=%u p50=%ld p95=%ld p99=%ld pmu_us=%lld", run, frames,
              (long)times[count / 2], (long)times[count * 95 / 100], (long)times[count * 99 / 100],
              polls ? poll_us / polls : -1LL);
        _memory("draw");
    }
    ESP_ERROR_CHECK(screen->suspend());
#if CONFIG_IDF_TARGET_ESP32P4
    int64_t sleep_start = esp_timer_get_time();
    ESP_ERROR_CHECK(esp_lcd_panel_disp_sleep(port->panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_sleep(port->panel, false));
    LOG_I("sleep_pair_us=%lld", esp_timer_get_time() - sleep_start);
#endif
    for (unsigned cycle = 0; cycle < 100; ++cycle)
    {
        _resume_screen(screen, port, pixels);
        ESP_ERROR_CHECK(screen->suspend());
    }
    _bench_report("screen_cycles", BENCH_PASS);
    LOG_I("screen_cycles=100");
#if CONFIG_IDF_TARGET_ESP32S3
    if (s_check_alarm)
    {
        const esp_err_t delayed = bench_rtc_verify(&s_alarm);
        _bench_check("rtc_delayed", delayed == ESP_OK);
        LOG_I("rtc_delayed=%s", esp_err_to_name(delayed));
    }
#elif CONFIG_IDF_TARGET_ESP32P4 && BENCH_TEST_CARD
    if (card_ready && BENCH_BASE_ONLY)
    {
        const esp_err_t radio = p4_radio_runtime_init();
        const esp_err_t card = p4_radio_runtime_is_ready() ? _card() : ESP_ERR_INVALID_STATE;
        LOG_I("hosted=%s shared_card=%s ready=%u", esp_err_to_name(radio),
              esp_err_to_name(card), p4_radio_runtime_is_ready());
        _bench_check("hosted_card", radio == ESP_OK && card == ESP_OK && p4_radio_runtime_is_ready());
        const esp_err_t shutdown = p4_radio_runtime_deinit();
        _bench_check("hosted_stop", shutdown == ESP_OK);
        LOG_I("hosted_stop=%s", esp_err_to_name(shutdown));
    }
#endif
done:
    free(times);
    free(pixels);
    ESP_ERROR_CHECK(bsp_display_release_and_deinit(&lease));
    _memory("complete");
    return true;
}

static void _run(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(5000));
    const unsigned profiles = BENCH_BASE_ONLY ? 1U : sizeof(s_profiles) / sizeof(s_profiles[0]);
    for (s_profile = 0; s_profile < profiles; ++s_profile)
    {
        if (!_measure())
        {
            break;
        }
    }
    const bench_result_t result = bench_result(&s_summary);
    if (result == BENCH_FAIL)
    {
        LOG_E("sweep failed result=FAIL passed=%u failed=%u skipped=%u",
              s_summary.passed, s_summary.failed, s_summary.skipped);
    }
    else
    {
        LOG_I("sweep complete result=%s passed=%u failed=0 skipped=%u",
              result == BENCH_PASS ? "PASS" : "SKIP", s_summary.passed, s_summary.skipped);
    }
    vTaskDelete(NULL);
}

esp_err_t __wrap_app_runtime_start(void)
{
    if (xTaskCreatePinnedToCore(_run, DBG_TAG, 12288, NULL, 4, NULL, CONFIG_MAIN_PROJECT_TASK_CORE_ID) != pdPASS)
    {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
