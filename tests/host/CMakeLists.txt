cmake_minimum_required(VERSION 3.16)
project(bsp_host_tests LANGUAGES C CXX)

enable_testing()

# Board headers (for example board_power.h) include shared waveshare/common
# drivers such as mt_axp2101.h; every board test sees them.
include_directories(../../waveshare/common)

set(BSP_SANITIZER "none" CACHE STRING
    "Host-test sanitizer: none, address, or thread")
set_property(CACHE BSP_SANITIZER PROPERTY STRINGS none address thread)

add_executable(xpowers_behavior_test
    xpowers_behavior_test.cpp
    ../../waveshare/esp32-s3-touch-amoled-1.8/board_power.c
    ../../waveshare/common/board_power_common.c
    ../../waveshare/common/mt_axp2101.cpp
    ../../XPowersLib/src/XPowersLibInterface.cpp
)

target_include_directories(xpowers_behavior_test PRIVATE
    imu_fakes
    fakes
    ../../include
    ../../waveshare/esp32-s3-touch-amoled-1.8
    ../../waveshare/common
)

target_include_directories(xpowers_behavior_test SYSTEM PRIVATE
    ../../XPowersLib/src
)

target_compile_features(xpowers_behavior_test PRIVATE cxx_std_17)
target_compile_options(xpowers_behavior_test PRIVATE
    -Wall
    -Wextra
)

add_test(NAME xpowers_behavior_test COMMAND xpowers_behavior_test)

add_executable(board_display_state_test
    board_display_state_test.c
)

target_include_directories(board_display_state_test PRIVATE
    fakes
    ../../include
    ../../waveshare/esp32-s3-touch-amoled-1.8
)

target_compile_features(board_display_state_test PRIVATE c_std_11)
target_compile_options(board_display_state_test PRIVATE
    -Wall
    -Wextra
    -Werror
)

add_test(NAME board_display_state_test COMMAND board_display_state_test)

add_executable(board_display_suspend_test
    board_display_suspend_test.c
    ../../waveshare/esp32-s3-touch-amoled-1.8/board_display.c
)

target_include_directories(board_display_suspend_test PRIVATE
    fakes
    ../../include
    ../../waveshare/esp32-s3-touch-amoled-1.8
)

target_compile_features(board_display_suspend_test PRIVATE c_std_11)
target_compile_options(board_display_suspend_test PRIVATE
    -Wall
    -Wextra
    -Werror
    -ffunction-sections
    -fdata-sections
)
target_link_options(board_display_suspend_test PRIVATE
    -Wl,--gc-sections
)

add_test(NAME board_display_suspend_test COMMAND board_display_suspend_test)

add_executable(board_imu_test
    board_imu_test.c
    ../../waveshare/esp32-s3-touch-amoled-1.8/board_imu.c
)

target_include_directories(board_imu_test PRIVATE
    imu_fakes
    ../../waveshare/esp32-s3-touch-amoled-1.8
)

target_compile_features(board_imu_test PRIVATE c_std_11)
target_compile_options(board_imu_test PRIVATE
    -Wall
    -Wextra
    -Werror
)

target_link_libraries(board_imu_test PRIVATE m)

add_test(NAME board_imu_test COMMAND board_imu_test)

add_executable(board_tca9554_test
    board_tca9554_test.c
    ../../waveshare/esp32-s3-touch-amoled-1.8/board_tca9554.c
)

target_include_directories(board_tca9554_test PRIVATE
    tca9554_fakes
    ../../waveshare/esp32-s3-touch-amoled-1.8
)

target_compile_features(board_tca9554_test PRIVATE c_std_11)
target_compile_options(board_tca9554_test PRIVATE
    -Wall
    -Wextra
    -Werror
)

find_package(Threads REQUIRED)
target_link_libraries(board_tca9554_test PRIVATE Threads::Threads)
add_test(NAME board_tca9554_test COMMAND board_tca9554_test)

add_executable(board_imu_bridge_test
    board_imu_bridge_test.c
    ../../waveshare/esp32-s3-touch-amoled-1.8/board_imu_bridge.c
)

target_include_directories(board_imu_bridge_test PRIVATE
    imu_fakes
    fakes
    ../../include
    ../../waveshare/esp32-s3-touch-amoled-1.8
)

target_compile_features(board_imu_bridge_test PRIVATE c_std_11)
target_compile_options(board_imu_bridge_test PRIVATE
    -Wall
    -Wextra
    -Werror
)

target_link_libraries(board_imu_bridge_test PRIVATE m)

add_test(NAME board_imu_bridge_test COMMAND board_imu_bridge_test)

add_executable(mt_pcf85063_alarm_test
    mt_pcf85063_alarm_test.c
    ../device/bench_rtc.c
    ../../waveshare/esp32-s3-touch-amoled-1.8/mt_pcf85063.c
)

target_include_directories(mt_pcf85063_alarm_test PRIVATE
    rtc_fakes
    fakes
    ../../include
    ../device
    ../../waveshare/esp32-s3-touch-amoled-1.8
)

target_compile_features(mt_pcf85063_alarm_test PRIVATE c_std_11)
target_compile_options(mt_pcf85063_alarm_test PRIVATE
    -Wall
    -Wextra
    -Werror
)

add_test(NAME mt_pcf85063_alarm_test COMMAND mt_pcf85063_alarm_test)

add_executable(board_rtc_alarm_test
    board_rtc_alarm_test.c
    ../../waveshare/esp32-s3-touch-amoled-1.8/board_rtc.c
)

target_include_directories(board_rtc_alarm_test PRIVATE
    fakes
    ../../include
    ../../waveshare/esp32-s3-touch-amoled-1.8
)

target_compile_features(board_rtc_alarm_test PRIVATE c_std_11)
target_compile_options(board_rtc_alarm_test PRIVATE
    -Wall
    -Wextra
    -Werror
)

add_test(NAME board_rtc_alarm_test COMMAND board_rtc_alarm_test)

add_executable(board_audio_format_test
    board_audio_format_test.c
    ../../waveshare/common/board_audio_format.c
)

target_include_directories(board_audio_format_test PRIVATE
    ../../waveshare/esp32-s3-touch-amoled-1.8
)

target_compile_features(board_audio_format_test PRIVATE c_std_11)
target_compile_options(board_audio_format_test PRIVATE
    -Wall
    -Wextra
    -Werror
)

add_test(NAME board_audio_format_test COMMAND board_audio_format_test)

add_executable(board_sdspi_test
    board_sdspi_test.c
    ../../waveshare/common/board_sd_volume.c
    ../../waveshare/esp32-p4-wifi6-touch-lcd-3.5/board_sdmmc.c
    ../../waveshare/esp32-s3-touch-amoled-1.8/board_sdspi.c
)

target_include_directories(board_sdspi_test PRIVATE
    sdspi_fakes
    ../../waveshare/esp32-p4-wifi6-touch-lcd-3.5
    ../../waveshare/esp32-s3-touch-amoled-1.8
)

target_compile_features(board_sdspi_test PRIVATE c_std_11)
target_compile_definitions(board_sdspi_test PRIVATE
    CONFIG_IO_EXPANDER_ENABLE_GPIO_API_WRAPPER=1
)
target_compile_options(board_sdspi_test PRIVATE
    -Wall
    -Wextra
    -Werror
)

add_test(NAME board_sdspi_test COMMAND board_sdspi_test)

set(MOSAICO_BOARD ../../espressif/esp-mosaico)
function(add_board_audio_test target board)
    add_executable(${target}
        board_audio_lifecycle_test.c
        audio_fakes/board_audio_fakes.c
        ../../waveshare/common/board_audio.c
        ../../waveshare/common/board_audio_format.c)
    target_include_directories(${target} PRIVATE audio_fakes/include ${board})
    target_compile_features(${target} PRIVATE c_std_11)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
    add_test(NAME ${target} COMMAND ${target})
endfunction()

add_board_audio_test(board_audio_lifecycle_test ../../waveshare/esp32-s3-touch-amoled-1.8)
add_board_audio_test(board_mosaico_audio_test ${MOSAICO_BOARD})
target_compile_definitions(board_mosaico_audio_test PRIVATE TEST_MOSAICO_AUDIO=1)

function(add_mosaico_test target)
    add_executable(${target} ${target}.c ${ARGN})
    target_include_directories(${target} PRIVATE ${MOSAICO_BOARD})
    target_compile_features(${target} PRIVATE c_std_11)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
    add_test(NAME ${target} COMMAND ${target})
endfunction()

add_mosaico_test(board_mosaico_revision_test ${MOSAICO_BOARD}/board_revision.c)
add_mosaico_test(board_mosaico_usb_sequence_test)
add_mosaico_test(board_mosaico_usb_log_test)
add_mosaico_test(board_mosaico_nand_header_test)
add_mosaico_test(board_mosaico_nand_guard_test ${MOSAICO_BOARD}/board_nand_guard.c)
target_include_directories(board_mosaico_nand_guard_test PRIVATE nand_fakes mosaico_fakes fakes ../../include)
add_mosaico_test(board_mosaico_camera_descriptor_test)
add_mosaico_test(board_mosaico_camera_test ${MOSAICO_BOARD}/board_camera.c ${MOSAICO_BOARD}/board_revision.c)
target_include_directories(board_mosaico_camera_test PRIVATE mosaico_fakes fakes ../../include)
add_mosaico_test(board_mosaico_camera_dvp_test ${MOSAICO_BOARD}/board_camera_dvp.c)
target_include_directories(board_mosaico_camera_dvp_test PRIVATE mosaico_fakes fakes ../../include)
add_mosaico_test(board_mosaico_sleep_test ${MOSAICO_BOARD}/board_sleep.c)
target_compile_definitions(board_mosaico_sleep_test PRIVATE CONFIG_MOSAICO_LP_WRIST_FILTER=1)
target_include_directories(board_mosaico_sleep_test PRIVATE mosaico_fakes fakes ../../include)
add_mosaico_test(board_mosaico_gauge_test ${MOSAICO_BOARD}/board_gauge.c)
target_include_directories(board_mosaico_gauge_test PRIVATE fakes ../../include)
add_mosaico_test(board_mosaico_gauge_profile_test ${MOSAICO_BOARD}/board_gauge.c)
target_include_directories(board_mosaico_gauge_profile_test PRIVATE fakes ../../include)
add_mosaico_test(board_mosaico_sensors_test
    mosaico_fakes/bmm150_fake.c
    mosaico_fakes/bmi270_fake.c
    ${MOSAICO_BOARD}/board_revision.c
    ${MOSAICO_BOARD}/board_sensors.c)
target_include_directories(board_mosaico_sensors_test PRIVATE mosaico_fakes fakes ../../include)
target_link_libraries(board_mosaico_sensors_test PRIVATE m)
add_mosaico_test(board_mosaico_lifecycle_test
    board_mosaico_display_test.c
    ../../src/bsp_hal.c
    ${MOSAICO_BOARD}/board_init.c
    ${MOSAICO_BOARD}/board_revision.c
    ${MOSAICO_BOARD}/board_display.c)
target_include_directories(board_mosaico_lifecycle_test BEFORE PRIVATE
    mosaico_fakes fakes ../../include)

add_executable(board_display_lease_test
    board_display_lease_test.c
    ../../src/bsp_hal.c
)

target_include_directories(board_display_lease_test PRIVATE
    hal_fakes
    fakes
    ../../include
)

target_compile_features(board_display_lease_test PRIVATE c_std_11)
target_compile_options(board_display_lease_test PRIVATE
    -Wall
    -Wextra
    -Werror
)

add_test(NAME board_display_lease_test COMMAND board_display_lease_test)

set(P4_BOARD ../../waveshare/esp32-p4-wifi6-touch-lcd-3.5)
add_executable(board_p4_test board_p4_test.c board_camera_test.c
    camera_fakes/board_camera_fakes.c ../../src/bsp_hal.c
    ${P4_BOARD}/board_init.c ${P4_BOARD}/board_display.c ${P4_BOARD}/board_input.c
    ${P4_BOARD}/board_camera.c)
target_include_directories(board_p4_test PRIVATE camera_fakes fakes ../../include ${P4_BOARD})
target_compile_definitions(board_p4_test PRIVATE MT_BOARD_HAS_SD=1 MT_BOARD_HAS_CAMERA=1)
target_compile_features(board_p4_test PRIVATE c_std_11)
target_compile_options(board_p4_test PRIVATE -Wall -Wextra -Werror)
# Redirect V4L2 syscalls in the camera backend only; test sources keep libc calls.
set_source_files_properties(${P4_BOARD}/board_camera.c PROPERTIES
    COMPILE_DEFINITIONS
    "open=cam_test_open;close=cam_test_close;ioctl=cam_test_ioctl;mmap=cam_test_mmap;munmap=cam_test_munmap")
add_test(NAME board_p4_test COMMAND board_p4_test)

add_executable(board_input_test board_input_test.c ../../waveshare/common/board_input_common.c)
target_include_directories(board_input_test PRIVATE input_fakes fakes ../../include ${P4_BOARD})
target_compile_features(board_input_test PRIVATE c_std_11)
target_compile_options(board_input_test PRIVATE -Wall -Wextra -Werror)
target_link_libraries(board_input_test PRIVATE Threads::Threads)
add_test(NAME board_input_test COMMAND board_input_test)

add_executable(bench_result_test bench_result_test.c)
target_include_directories(bench_result_test PRIVATE ../device)
target_compile_features(bench_result_test PRIVATE c_std_11)
target_compile_options(bench_result_test PRIVATE -Wall -Wextra -Werror)
add_test(NAME bench_result_test COMMAND bench_result_test)

set(BSP_C_TEST_TARGETS
    bench_result_test
    board_input_test
    board_p4_test
    board_display_state_test
    board_display_suspend_test
    board_display_lease_test
    board_imu_test
    board_tca9554_test
    board_imu_bridge_test
    mt_pcf85063_alarm_test
    board_rtc_alarm_test
    board_audio_format_test
    board_sdspi_test
    board_audio_lifecycle_test
    board_mosaico_audio_test
    board_mosaico_camera_descriptor_test
    board_mosaico_camera_dvp_test
    board_mosaico_camera_test
    board_mosaico_gauge_profile_test
    board_mosaico_gauge_test
    board_mosaico_lifecycle_test
    board_mosaico_sensors_test
    board_mosaico_sleep_test
    board_mosaico_revision_test
    board_mosaico_usb_sequence_test
    board_mosaico_usb_log_test
    board_mosaico_nand_guard_test
    board_mosaico_nand_header_test)
foreach(target IN LISTS BSP_C_TEST_TARGETS)
    target_compile_options(${target} PRIVATE -Wpedantic -UNDEBUG)
endforeach()

target_compile_options(xpowers_behavior_test PRIVATE -Wpedantic -Werror -UNDEBUG)
set_source_files_properties(
    ../../XPowersLib/src/XPowersLibInterface.cpp
    PROPERTIES COMPILE_OPTIONS "-Wno-error")

# Every host test is short; the timeout keeps a wedged driver shim from
# blocking the gate indefinitely.
set(BSP_C_TEST_TARGETS xpowers_behavior_test ${BSP_C_TEST_TARGETS})
foreach(target IN LISTS BSP_C_TEST_TARGETS)
    set_tests_properties(${target} PROPERTIES TIMEOUT 30)
    if(BSP_SANITIZER STREQUAL "address")
        target_compile_options(${target} PRIVATE
            -fsanitize=address,undefined -fno-omit-frame-pointer
            -fno-sanitize-recover=all)
        target_link_options(${target} PRIVATE
            -fsanitize=address,undefined -fno-omit-frame-pointer
            -fno-sanitize-recover=all)
    elseif(BSP_SANITIZER STREQUAL "thread")
        target_compile_options(${target} PRIVATE
            -fsanitize=thread -fno-omit-frame-pointer)
        target_link_options(${target} PRIVATE
            -fsanitize=thread -fno-omit-frame-pointer)
    elseif(NOT BSP_SANITIZER STREQUAL "none")
        message(FATAL_ERROR "Unsupported BSP_SANITIZER=${BSP_SANITIZER}")
    endif()
endforeach()
