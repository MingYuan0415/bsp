get_filename_component(bsp "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(board "${bsp}/espressif/esp-mosaico")
idf_component_register(SRCS "test_media.c" "${board}/board_media.c"
                       INCLUDE_DIRS "${bsp}/include" "${board}"
                       REQUIRES fatfs vfs esp_blockdev esp_blockdev_util espressif__spi_nand_flash
                       WHOLE_ARCHIVE)
# Reuse the opaque LCD types without replacing ESP-IDF's FreeRTOS or VFS.
target_compile_options(${COMPONENT_LIB} PRIVATE "-idirafter${bsp}/tests/host/fakes")
# The emulator owns a native mkstemp() FD. Only its mmap backing file must
# bypass the Linux target's ESP-VFS replacements for close and ftruncate.
idf_component_get_property(nand espressif__spi_nand_flash COMPONENT_LIB)
idf_component_get_property(nand_dir espressif__spi_nand_flash COMPONENT_DIR)
target_include_directories(${COMPONENT_LIB} PRIVATE "${nand_dir}/priv_include")
target_compile_definitions(${nand} PRIVATE close=nand_host_close ftruncate=nand_host_ftruncate)
target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=spi_nand_flash_read_page"
                                               "-Wl,--wrap=spi_nand_flash_sync")
