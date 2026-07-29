/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef INCLUDE_BMS_TEMP_MONITOR_H_
#define INCLUDE_BMS_TEMP_MONITOR_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/autoconf.h>

#ifdef __cplusplus
extern "C" {
#endif

enum bms_ext_temp_state {
    BMS_EXT_TEMP_STARTUP,
    BMS_EXT_TEMP_ABSENT,
    BMS_EXT_TEMP_PRESENT,
    BMS_EXT_TEMP_DISCONNECTED_LATCHED,
};

struct bms_temp_monitor_config {
    float valid_min_degC;
    float valid_max_degC;
    float warn_degC;
    float recover_degC;
    uint32_t present_confirm_ms;
    uint32_t disconnect_confirm_ms;
    uint32_t warn_confirm_ms;
    uint32_t recover_confirm_ms;
};

struct bms_temp_monitor {
    struct bms_temp_monitor_config config;
    enum bms_ext_temp_state state[CONFIG_BMS_IC_MAX_THERMISTORS];
    float samples[CONFIG_BMS_IC_MAX_THERMISTORS][3];
    uint8_t sample_count[CONFIG_BMS_IC_MAX_THERMISTORS];
    uint8_t sample_index[CONFIG_BMS_IC_MAX_THERMISTORS];
    uint32_t valid_ms[CONFIG_BMS_IC_MAX_THERMISTORS];
    uint32_t invalid_ms[CONFIG_BMS_IC_MAX_THERMISTORS];
    uint32_t warn_ms[CONFIG_BMS_IC_MAX_THERMISTORS];
    uint32_t recover_ms[CONFIG_BMS_IC_MAX_THERMISTORS];
    uint32_t present_mask;
    uint32_t invalid_mask;
    uint32_t disconnected_latched_mask;
    uint32_t overtemp_mask;
    float temp_min_degC;
    float temp_max_degC;
    float temp_avg_degC;
    bool aggregate_valid;
};

void bms_temp_monitor_init(struct bms_temp_monitor *monitor);
int bms_temp_monitor_validate_config(const struct bms_temp_monitor_config *config);
void bms_temp_monitor_update(struct bms_temp_monitor *monitor, const float *temperatures,
                             size_t count, bool fresh, uint32_t elapsed_ms);
void bms_temp_monitor_clear_history(struct bms_temp_monitor *monitor);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_BMS_TEMP_MONITOR_H_ */
