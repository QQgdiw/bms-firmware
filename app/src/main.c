/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/device.h>
#include <zephyr/kernel.h>

#include <stdio.h>

#include "button.h"
#include "data_objects.h"
#if defined(CONFIG_BOARD_REVISION_0_4_2) && defined(CONFIG_ST7735R) && \
    defined(CONFIG_INPUT_CST8XX)
#include "display_ui.h"
#endif
#include "helper.h"
#include "leds.h"
#include "thingset.h"
#include <bms/bms.h>

LOG_MODULE_REGISTER(bms_main, CONFIG_LOG_DEFAULT_LEVEL);

struct bms_context bms = {
    .ic_dev = DEVICE_DT_GET(DT_ALIAS(bms_ic)),
};

int main(void)
{
    int err;

    LOG_INF("Hardware: Libre Solar %s (%s)", DT_PROP(DT_PATH(pcb), type),
            DT_PROP(DT_PATH(pcb), version_str));
    LOG_INF("Firmware: %s", FIRMWARE_VERSION_ID);

    if (!device_is_ready(bms.ic_dev)) {
        LOG_ERR("BMS IC not ready");
        return -ENODEV;
    }

    bms_ic_assign_data(bms.ic_dev, &bms.ic_data);

    err = bms_startup(&bms);
    if (err < 0) {
        LOG_ERR("Failed to start BMS IC safely: %d", err);
        return err;
    }

#if defined(CONFIG_BOARD_REVISION_0_4_2) && defined(CONFIG_ST7735R) && \
    defined(CONFIG_INPUT_CST8XX)
    err = display_ui_init();
    if (err != 0) {
        LOG_WRN("Display UI unavailable (%d); BMS protection remains active", err);
    }
#endif

    button_init();

    int64_t t_start = k_uptime_get();
    while (true) {
        err = bms_ic_read_data(bms.ic_dev, BMS_IC_DATA_ALL);
        if (err != 0) {
            LOG_ERR("Failed to read data from BMS IC: %d", err);
        }

        (void)bms_process_measurement_cycle(
            &bms, err, k_uptime_get_32());

#if defined(CONFIG_BOARD_REVISION_0_4_2) && defined(CONFIG_ST7735R) && \
    defined(CONFIG_INPUT_CST8XX)
        display_ui_update(&bms);
#endif

        if (button_pressed_for_3s()) {
            LOG_WRN("Button pressed for 3s: shutdown...");
            err = bms_shutdown(&bms);
            if (err < 0) {
                LOG_ERR("Failed to switch off BMS FETs: %d", err);
            }
#if defined(CONFIG_BOARD_REVISION_0_4_2) && defined(CONFIG_ST7735R) && \
    defined(CONFIG_INPUT_CST8XX)
            display_ui_update(&bms);
#endif
            /*
             * Wait another 10s for the user to release the button again before actually turning off
             * the BMS IC (otherwise it will immediately restart).
            */
            k_sleep(K_MSEC(10000));
            err = bms_ic_set_mode(bms.ic_dev, BMS_IC_MODE_OFF);
            if (err < 0) {
                LOG_ERR("Failed to enter BMS IC shutdown mode: %d", err);
            }
        }

        t_start += CONFIG_BMS_IC_POLLING_INTERVAL_MS;
        k_sleep(K_TIMEOUT_ABS_MS(t_start));
    }

    return 0;
}

static int init_config(void)
{
    bms_init_runtime(&bms);
    bms_init_config(&bms, (enum bms_cell_type)CONFIG_CELL_TYPE, CONFIG_BAT_CAPACITY_AH);

    return 0;
}

/*
 * The default configuration must be initialized before the ThingSet storage backend reads data
 * from EEPROM or flash (with THINGSET_INIT_PRIORITY_STORAGE = 40).
 */
SYS_INIT(init_config, APPLICATION, 0);
