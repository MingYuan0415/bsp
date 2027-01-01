set(MT_BOARD_ID "espressif_esp_mosaico")
set(MT_BOARD_TARGET "esp32s31")
set(MT_BOARD_KCONFIG_SYMBOL "CONFIG_BOARD_TYPE_ESPRESSIF_ESP_MOSAICO")
set(MT_BOARD_VENDOR "espressif")
set(MT_BOARD_NAME "esp-mosaico")
set(MT_BOARD_DEVICE_PANEL "480 x 480 AMOLED")
set(MT_BOARD_DEVICE_PLATFORM "ESP32-S31")
set(MT_BOARD_SYSTEM_PM_SUPPORTED ON)
set(MT_BOARD_HOSTED_RADIO OFF)
set(MT_BOARD_RADIO_SUPPORTED ON)
set(MT_BOARD_DISPLAY_PROFILE "board_display_profile.h")
set(MT_BOARD_DEFAULT_PRODUCT "mosaico_reference")
set(MT_BOARD_DOCUMENTS "docs/documents.yaml")
set(MT_BOARD_HAL_CAPABILITIES
    display touch input ai_key power imu audio media nand magnetometer motor camera
)
set(MT_BOARD_SOURCES
    board_init.c
    board_sleep.c
    board_camera.c
    board_camera_dvp.c
    board_revision.c
    board_display.c
    board_sensors.c
    board_gauge.c
    board_media.c
    board_nand.c
    board_nand_guard.c
    board_usb.c
)
set(MT_BOARD_PUBLIC_REQUIRES
    esp_lcd
    esp_lcd_touch
)
set(MT_BOARD_PRIVATE_REQUIRES
    mt_log
    espressif__esp_lcd_co5300
    espressif__esp_lcd_touch_cst9220
    espressif__bmi270_sensor
    espressif__bmm150
    espressif__spi_nand_flash
    espressif__esp_tinyusb
    espressif__esp_cam_sensor
    espressif__esp_sccb_intf
    esp_driver_cam
    esp_hal_usb
    esp_driver_gpio
    esp_driver_i2c
    esp_driver_i2s
    esp_driver_spi
    esp_driver_ledc
    ulp
    esp_codec_dev
    esp_blockdev_util
    esp_blockdev
    efuse
    freertos
    esp_timer
    fatfs
    vfs
    nvs_flash
)
