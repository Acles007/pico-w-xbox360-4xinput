cmake_minimum_required(VERSION 3.13)

# Configurar placa objetivo: Raspberry Pi Pico W
set(PICO_BOARD pico_w CACHE STRING "Board type")

# Ruta local al Pico SDK descargado en el proyecto
if (NOT DEFINED ENV{PICO_SDK_PATH})
    set(PICO_SDK_PATH "${CMAKE_CURRENT_LIST_DIR}/pico-sdk")
endif()

set(BLUEPAD32_ROOT "${CMAKE_CURRENT_LIST_DIR}/bluepad32")
set(BTSTACK_ROOT "${PICO_SDK_PATH}/lib/btstack")

include(${PICO_SDK_PATH}/external/pico_sdk_import.cmake)

project(pico_bluepad32_4xinput C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

pico_sdk_init()

# Necesario para que libbluepad32 encuentre sdkconfig.h y btstack_config.h
include_directories(
    ${CMAKE_CURRENT_LIST_DIR}/src
    ${BTSTACK_ROOT}/3rd-party/bluedroid/encoder/include
    ${BTSTACK_ROOT}/3rd-party/bluedroid/decoder/include
    ${BTSTACK_ROOT}/src
)

add_subdirectory(${BLUEPAD32_ROOT}/src/components/bluepad32 libbluepad32)

add_executable(pico_bluepad32_4xinput
    src/main.c
    src/usb_descriptors.c
    src/xinput_device.c
    src/bluepad32_xinput_bridge.c
)

target_include_directories(pico_bluepad32_4xinput PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/src
    ${BLUEPAD32_ROOT}/src/components/bluepad32/include
)

# Sin pico_multicore: todo corre en Core 0 para que btstack_tlv_flash_bank
# guarde las claves Bluetooth en Flash sin bloqueos multicore.
target_link_libraries(pico_bluepad32_4xinput PUBLIC
    pico_stdlib
    pico_flash
    pico_unique_id
    pico_cyw43_arch_none
    pico_btstack_ble
    pico_btstack_classic
    pico_btstack_cyw43
    bluepad32
    tinyusb_device
)

# Desactivar stdio por USB para reservar todo el controlador USB a las 4 interfaces XInput
pico_enable_stdio_usb(pico_bluepad32_4xinput 0)
pico_enable_stdio_uart(pico_bluepad32_4xinput 1)

# Generar binarios .uf2, .bin, .hex, .map
pico_add_extra_outputs(pico_bluepad32_4xinput)
