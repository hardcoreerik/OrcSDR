cmake_minimum_required(VERSION 3.16)
set(tab "${CMAKE_CURRENT_LIST_DIR}/../../apps/orcsdr-tab5")
execute_process(COMMAND "${PYTHON}" "${tab}/tools/prepare_usb_recovery.py"
    --idf "$ENV{IDF_PATH}" --build "${CMAKE_BINARY_DIR}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE usb OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "USB override preparation failed")
endif()
set(EXTRA_COMPONENT_DIRS "${tab}/managed_components/esp_rtl_sdr" "${usb}")
if(HD_SPEAKER)
    list(APPEND EXTRA_COMPONENT_DIRS "${HD_PRIVATE_CODEC}/../m5gfx"
         "${tab}/managed_components/m5stack__m5unified" "${HD_PRIVATE_CODEC}")
endif()
set(COMPONENTS main)
if(HD_SPEAKER)
    list(APPEND COMPONENTS m5gfx m5stack__m5unified faad nvs_flash)
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(hd_live)
