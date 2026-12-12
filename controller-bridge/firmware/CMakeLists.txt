# Controller bridge firmware (stage 1B) for a Raspberry Pi Pico 2 W: Bluepad32 on the board's radio, the bridge's
# binary frames (protocol.h) on USB CDC. See ../README.md, "Building and flashing".
#
#   PICO_SDK_PATH   Pico SDK 2.3.x (environment or -D)
#   BLUEPAD32_ROOT  a Bluepad32 checkout that builds against that SDK (main at d49ff7a or later; 4.2.0 does not)
cmake_minimum_required(VERSION 3.13)

if(NOT DEFINED PICO_BOARD)
    set(PICO_BOARD "pico2_w")
endif()
if(NOT DEFINED PICO_SDK_PATH)
    set(PICO_SDK_PATH $ENV{PICO_SDK_PATH})
endif()
if(NOT DEFINED BLUEPAD32_ROOT)
    set(BLUEPAD32_ROOT $ENV{BLUEPAD32_ROOT})
endif()
if(NOT EXISTS "${BLUEPAD32_ROOT}/src/components/bluepad32")
    message(FATAL_ERROR "Set BLUEPAD32_ROOT to a Bluepad32 checkout")
endif()

set(BTSTACK_ROOT ${PICO_SDK_PATH}/lib/btstack)
include(${PICO_SDK_PATH}/external/pico_sdk_import.cmake)

project(controller_bridge C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
pico_sdk_init()

add_executable(${PROJECT_NAME}
    main.c
    bridge_app.c
    protocol.c
)

# btstack_config.h and sdkconfig.h: Bluepad32's own Pico W settings (4 devices, Classic + LE), used unchanged.
set(BRIDGE_BP32_CONFIG ${BLUEPAD32_ROOT}/examples/pico_w/src)
include_directories(${BRIDGE_BP32_CONFIG})
include_directories(${BTSTACK_ROOT}/3rd-party/bluedroid/encoder/include)
include_directories(${BTSTACK_ROOT}/3rd-party/bluedroid/decoder/include)
include_directories(${BTSTACK_ROOT}/src)
target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${BLUEPAD32_ROOT}/src/components/bluepad32/include)

target_compile_definitions(${PROJECT_NAME} PRIVATE
    # a host that stopped reading costs the main loop at most this long per write
    PICO_STDIO_USB_STDOUT_TIMEOUT_US=20000
)

target_link_libraries(${PROJECT_NAME} PUBLIC
    pico_stdlib
    pico_unique_id
    pico_cyw43_arch_none
    pico_btstack_classic
    pico_btstack_cyw43
    bluepad32
)

add_subdirectory(${BLUEPAD32_ROOT}/src/components/bluepad32 libbluepad32)

# USB CDC carries binary frames only: the stdio USB driver is linked for its CDC device and turned off for printf
# in main.c; text diagnostics go to the UART pins (GP0/GP1, 115200).
pico_enable_stdio_usb(${PROJECT_NAME} 1)
pico_enable_stdio_uart(${PROJECT_NAME} 1)

pico_add_extra_outputs(${PROJECT_NAME})
