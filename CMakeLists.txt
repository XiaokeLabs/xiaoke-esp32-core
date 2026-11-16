cmake_minimum_required(VERSION 3.16)

# 外设组件发现也属于板目录；USB/4G 板不得把依赖注入其他型号。
if(NOT XIAOKE_BOARD_NAME)
    set(XIAOKE_BOARD_NAME "bread-compact-wifi")
endif()
file(READ "${CMAKE_CURRENT_LIST_DIR}/main/boards/adapters.json" XIAOKE_ADAPTERS)
string(JSON XIAOKE_BOARD_DIR ERROR_VARIABLE XIAOKE_BOARD_ERROR
    GET "${XIAOKE_ADAPTERS}" "${XIAOKE_BOARD_NAME}" directory)
if(XIAOKE_BOARD_ERROR OR NOT XIAOKE_BOARD_DIR MATCHES "^[a-zA-Z0-9_./-]+$" OR
   XIAOKE_BOARD_DIR MATCHES "[.][.]")
    message(FATAL_ERROR "Select a real Base adapter using scripts/build_board.py")
endif()
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/main/boards/${XIAOKE_BOARD_DIR}/components.cmake")
    include("${CMAKE_CURRENT_LIST_DIR}/main/boards/${XIAOKE_BOARD_DIR}/components.cmake")
endif()

# P4 的协处理器网络仅在相应目标参与组件发现，避免无 Wi-Fi 芯片的
# Kconfig 默认值或整库链接污染 S3/C3/C5/C6 的原生网络构建。
if(IDF_TARGET STREQUAL "esp32p4")
    list(APPEND EXTRA_COMPONENT_DIRS
        "${CMAKE_CURRENT_LIST_DIR}/optional_components/esp_hosted"
        "${CMAKE_CURRENT_LIST_DIR}/optional_components/esp_wifi_remote"
        "${CMAKE_CURRENT_LIST_DIR}/optional_components/esp_lcd_ek79007"
        "${CMAKE_CURRENT_LIST_DIR}/optional_components/esp_lcd_jd9365"
        "${CMAKE_CURRENT_LIST_DIR}/optional_components/esp_lcd_ili9881c"
        "${CMAKE_CURRENT_LIST_DIR}/optional_components/esp_lcd_hx8394"
        "${CMAKE_CURRENT_LIST_DIR}/optional_components/esp_lcd_st7703"
        "${CMAKE_CURRENT_LIST_DIR}/optional_components/esp_lcd_st7701"
        "${CMAKE_CURRENT_LIST_DIR}/optional_components/esp_lcd_touch_st7123")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)

# 跟随小智上游构建使用 ESP-IDF release/v6.1。
if(NOT IDF_VERSION_MAJOR EQUAL 6 OR NOT IDF_VERSION_MINOR EQUAL 1)
    message(FATAL_ERROR "Activate ESP-IDF release/v6.1")
endif()

if(NOT XIAOKE_BOARD_NAME)
    set(XIAOKE_BOARD_NAME "bread-compact-wifi")
endif()
idf_build_set_property(XIAOKE_BOARD_NAME "${XIAOKE_BOARD_NAME}")
if(NOT XIAOKE_PARTITION_CSV)
    set(XIAOKE_PARTITION_CSV "${CMAKE_CURRENT_LIST_DIR}/partitions.csv")
endif()
file(SHA256 "${XIAOKE_PARTITION_CSV}" XIAOKE_LAYOUT_ID)
set(PARTITION_TABLE_CUSTOM_FILENAME "${XIAOKE_PARTITION_CSV}")
if(NOT PROJECT_VER)
    set(PROJECT_VER "1.3.3")
endif()

project(xiaoke_esp32_core)
if(CONFIG_ESPTOOLPY_FLASHSIZE_4MB)
    get_target_property(xiaoke_link_options ${CMAKE_PROJECT_NAME}.elf LINK_OPTIONS)
    list(REMOVE_ITEM xiaoke_link_options "-fno-lto")
    set_property(TARGET ${CMAKE_PROJECT_NAME}.elf PROPERTY LINK_OPTIONS "${xiaoke_link_options}")
    target_link_options(${CMAKE_PROJECT_NAME}.elf PRIVATE -flto=1 -fuse-linker-plugin)
endif()
