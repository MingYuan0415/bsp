set(BOARD_ROOT ${CMAKE_CURRENT_LIST_DIR})
set(XPOWERSLIB_ROOT ${CMAKE_CURRENT_LIST_DIR}/XPowersLib)
set(BOARD_COMMON_PATH ${BOARD_ROOT}/waveshare/common)

include(${BOARD_ROOT}/boards.cmake)
mt_resolve_board("${IDF_TARGET}" "${MT_BOARD}")

set(BOARD_PATH ${BOARD_ROOT}/${MT_BOARD_VENDOR}/${MT_BOARD_NAME})
if(NOT EXISTS "${BOARD_PATH}/${MT_BOARD_DISPLAY_PROFILE}")
    message(FATAL_ERROR
        "Board ${MT_BOARD_ID} lacks display profile ${MT_BOARD_DISPLAY_PROFILE}")
endif()
if(NOT EXISTS "${BOARD_PATH}/${MT_BOARD_DOCUMENTS}")
    message(FATAL_ERROR
        "Board ${MT_BOARD_ID} lacks document registry ${MT_BOARD_DOCUMENTS}")
endif()
set(BOARD_SOURCES
    "src/bsp_hal.c"
    "${BOARD_COMMON_PATH}/board_audio_format.c"
    "${BOARD_COMMON_PATH}/board_audio.c"
    "${BOARD_COMMON_PATH}/board_input_common.c"
)
if(MT_BOARD_VENDOR STREQUAL "waveshare")
    list(APPEND BOARD_SOURCES
        "${BOARD_COMMON_PATH}/mt_axp2101.cpp"
        "${BOARD_COMMON_PATH}/board_sd_volume.c"
        "${BOARD_COMMON_PATH}/board_power_common.c"
        "${XPOWERSLIB_ROOT}/src/XPowersLibInterface.cpp")
endif()
foreach(board_source IN LISTS MT_BOARD_SOURCES)
    list(APPEND BOARD_SOURCES "${BOARD_PATH}/${board_source}")
endforeach()

idf_component_register(
    SRCS ${BOARD_SOURCES}
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS
        ${BOARD_PATH}
        ${BOARD_COMMON_PATH}
    REQUIRES ${MT_BOARD_PUBLIC_REQUIRES}
    PRIV_REQUIRES ${MT_BOARD_PRIVATE_REQUIRES}
)

if(MT_BOARD_VENDOR STREQUAL "waveshare")
    target_include_directories(${COMPONENT_LIB} SYSTEM PRIVATE
        "${XPOWERSLIB_ROOT}/src"
        "${XPOWERSLIB_ROOT}/src/REG")
elseif(MT_BOARD_ID STREQUAL "espressif_esp_mosaico")
    if(CONFIG_MOSAICO_LP_WRIST_FILTER)
        # The LP sub-build reads the embedding component's interface includes.
        target_link_libraries(${COMPONENT_LIB} PUBLIC idf::ulp)
        ulp_embed_binary(mosaico_wrist "${BOARD_PATH}/ulp/wrist.c" "${BOARD_PATH}/board_sleep.c")
    endif()
    idf_component_get_property(nand_dir espressif__spi_nand_flash COMPONENT_DIR)
    target_include_directories(${COMPONENT_LIB} PRIVATE "${nand_dir}/priv_include")
endif()

if(MT_BOARD_CAPABILITY_DEFINES)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
        ${MT_BOARD_CAPABILITY_DEFINES})
endif()
