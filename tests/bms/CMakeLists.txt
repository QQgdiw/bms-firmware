# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

project(bms_common_test)

FILE(GLOB app_sources src/*.c)
target_sources(app PRIVATE ${app_sources})
target_compile_definitions(app PRIVATE FIRMWARE_VERSION_ID="test")

target_sources(app PRIVATE ../../app/src/bms_common.c)
target_sources(app PRIVATE ../../app/src/bms_soc.c)
target_sources(app PRIVATE ../../app/src/temp_monitor.c)
target_sources(app PRIVATE ../../app/src/data_objects.c)
