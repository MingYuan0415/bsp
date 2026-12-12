# Optional standalone image. Include at the end of main/CMakeLists.txt in a
# disposable checkout. Production app_main still logs the binary identity.
target_sources(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/board_bench.c")
target_include_directories(${COMPONENT_LIB} PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/../../waveshare/${MT_BOARD_NAME}")
if(BENCH_BASE_ONLY)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE BENCH_BASE_ONLY=1)
endif()
foreach(symbol IN ITEMS app_runtime_start spi_bus_initialize esp_lcd_new_panel_io_spi
        i2s_new_channel i2c_master_bus_add_device)
    target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${symbol}")
endforeach()
if(BENCH_TEST_CARD)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE BENCH_TEST_CARD=1)
    if(IDF_TARGET STREQUAL "esp32p4")
        target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=board_sdmmc_config_init")
    endif()
endif()
if(BENCH_SECONDS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE BENCH_SECONDS=${BENCH_SECONDS})
endif()
if(IDF_TARGET STREQUAL "esp32s3")
    target_sources(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/bench_rtc.c")
endif()
