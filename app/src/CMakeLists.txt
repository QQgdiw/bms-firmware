# SPDX-License-Identifier: Apache-2.0

zephyr_include_directories(.)

target_sources(app PRIVATE
        bms_common.c
        bms_soc.c
        button.c
        data_objects.c
        leds.c
        main.c
        temp_monitor.c
)

zephyr_sources_ifdef(CONFIG_SHIELD_UEXT_OLED oled.c)

if(CONFIG_BOARD_REVISION_0_4_2 AND CONFIG_ST7735R AND CONFIG_INPUT_CST8XX)
    target_sources(app PRIVATE display_ui.c display_ui_render.c)
endif()
