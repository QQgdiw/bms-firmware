/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <math.h>
#include <string.h>

#include <zephyr/sys/util.h>

#include <bms/temp_monitor.h>

#define BMS_TEMP_VALID_MIN_DEGC (-40.0F)
#define BMS_TEMP_VALID_MAX_DEGC 125.0F
#define BMS_TEMP_WARN_DEGC 45.0F
#define BMS_TEMP_RECOVER_DEGC 40.0F
#define BMS_TEMP_PRESENT_CONFIRM_MS 5000U
#define BMS_TEMP_DISCONNECT_CONFIRM_MS 3000U
#define BMS_TEMP_WARN_CONFIRM_MS 3000U
#define BMS_TEMP_RECOVER_CONFIRM_MS 10000U

static uint32_t add_elapsed(uint32_t total, uint32_t elapsed)
{
    if (UINT32_MAX - total < elapsed) {
        return UINT32_MAX;
    }

    return total + elapsed;
}

static float filtered_temperature(const struct bms_temp_monitor *monitor, size_t channel)
{
    float ordered[3];
    uint8_t count = monitor->sample_count[channel];

    if (count < ARRAY_SIZE(monitor->samples[channel])) {
        uint8_t latest_index =
            (monitor->sample_index[channel] + ARRAY_SIZE(monitor->samples[channel]) - 1U) %
            ARRAY_SIZE(monitor->samples[channel]);

        return monitor->samples[channel][latest_index];
    }

    for (uint8_t i = 0U; i < count; i++) {
        ordered[i] = monitor->samples[channel][i];
    }

    for (uint8_t i = 0U; i < count; i++) {
        for (uint8_t j = i + 1U; j < count; j++) {
            if (ordered[j] < ordered[i]) {
                float temporary = ordered[i];

                ordered[i] = ordered[j];
                ordered[j] = temporary;
            }
        }
    }

    return ordered[count / 2U];
}

static void add_sample(struct bms_temp_monitor *monitor, size_t channel, float temperature)
{
    uint8_t index = monitor->sample_index[channel];

    monitor->samples[channel][index] = temperature;
    monitor->sample_index[channel] = (index + 1U) % ARRAY_SIZE(monitor->samples[channel]);
    if (monitor->sample_count[channel] < ARRAY_SIZE(monitor->samples[channel])) {
        monitor->sample_count[channel]++;
    }
}

static bool valid_temperature(const struct bms_temp_monitor *monitor, float temperature)
{
    return isfinite(temperature) && temperature >= monitor->config.valid_min_degC &&
           temperature <= monitor->config.valid_max_degC;
}

static void update_state(struct bms_temp_monitor *monitor, size_t channel, bool valid,
                         uint32_t elapsed_ms)
{
    if (valid) {
        monitor->valid_ms[channel] = add_elapsed(monitor->valid_ms[channel], elapsed_ms);
        monitor->invalid_ms[channel] = 0U;
    } else {
        monitor->valid_ms[channel] = 0U;
        monitor->invalid_ms[channel] = add_elapsed(monitor->invalid_ms[channel], elapsed_ms);
    }

    switch (monitor->state[channel]) {
    case BMS_EXT_TEMP_STARTUP:
        if (!valid) {
            monitor->state[channel] = BMS_EXT_TEMP_ABSENT;
        } else if (monitor->valid_ms[channel] >= monitor->config.present_confirm_ms) {
            monitor->state[channel] = BMS_EXT_TEMP_PRESENT;
        }
        break;
    case BMS_EXT_TEMP_ABSENT:
        if (valid && monitor->valid_ms[channel] >= monitor->config.present_confirm_ms) {
            monitor->state[channel] = BMS_EXT_TEMP_PRESENT;
        }
        break;
    case BMS_EXT_TEMP_PRESENT:
        if (!valid && monitor->invalid_ms[channel] >= monitor->config.disconnect_confirm_ms) {
            monitor->state[channel] = BMS_EXT_TEMP_DISCONNECTED_LATCHED;
            monitor->disconnected_latched_mask |= BIT(channel);
        }
        break;
    case BMS_EXT_TEMP_DISCONNECTED_LATCHED:
        if (valid && monitor->valid_ms[channel] >= monitor->config.present_confirm_ms) {
            monitor->state[channel] = BMS_EXT_TEMP_PRESENT;
        }
        break;
    }
}

static void update_overtemperature(struct bms_temp_monitor *monitor, size_t channel,
                                   bool valid, uint32_t elapsed_ms)
{
    uint32_t channel_bit = BIT(channel);

    if (monitor->state[channel] != BMS_EXT_TEMP_PRESENT || !valid) {
        monitor->warn_ms[channel] = 0U;
        monitor->recover_ms[channel] = 0U;
        return;
    }

    float temperature = filtered_temperature(monitor, channel);

    if (monitor->overtemp_mask & channel_bit) {
        monitor->warn_ms[channel] = 0U;
        if (temperature < monitor->config.recover_degC) {
            monitor->recover_ms[channel] =
                add_elapsed(monitor->recover_ms[channel], elapsed_ms);
            if (monitor->recover_ms[channel] >= monitor->config.recover_confirm_ms) {
                monitor->overtemp_mask &= ~channel_bit;
                monitor->recover_ms[channel] = 0U;
            }
        } else {
            monitor->recover_ms[channel] = 0U;
        }
    } else {
        monitor->recover_ms[channel] = 0U;
        if (temperature >= monitor->config.warn_degC) {
            monitor->warn_ms[channel] = add_elapsed(monitor->warn_ms[channel], elapsed_ms);
            if (monitor->warn_ms[channel] >= monitor->config.warn_confirm_ms) {
                monitor->overtemp_mask |= channel_bit;
                monitor->warn_ms[channel] = 0U;
            }
        } else {
            monitor->warn_ms[channel] = 0U;
        }
    }
}

static void update_aggregate(struct bms_temp_monitor *monitor, const bool *valid)
{
    float sum = 0.0F;
    size_t valid_count = 0U;

    monitor->temp_min_degC = NAN;
    monitor->temp_max_degC = NAN;
    monitor->temp_avg_degC = NAN;
    monitor->aggregate_valid = false;

    for (size_t i = 0U; i < CONFIG_BMS_IC_MAX_THERMISTORS; i++) {
        if (monitor->state[i] != BMS_EXT_TEMP_PRESENT || !valid[i]) {
            continue;
        }

        float temperature = filtered_temperature(monitor, i);

        if (valid_count == 0U || temperature < monitor->temp_min_degC) {
            monitor->temp_min_degC = temperature;
        }
        if (valid_count == 0U || temperature > monitor->temp_max_degC) {
            monitor->temp_max_degC = temperature;
        }
        sum += temperature;
        valid_count++;
    }

    if (valid_count > 0U) {
        monitor->temp_avg_degC = sum / (float)valid_count;
        monitor->aggregate_valid = true;
    }
}

void bms_temp_monitor_init(struct bms_temp_monitor *monitor)
{
    memset(monitor, 0, sizeof(*monitor));
    monitor->config = (struct bms_temp_monitor_config){
        .valid_min_degC = BMS_TEMP_VALID_MIN_DEGC,
        .valid_max_degC = BMS_TEMP_VALID_MAX_DEGC,
        .warn_degC = BMS_TEMP_WARN_DEGC,
        .recover_degC = BMS_TEMP_RECOVER_DEGC,
        .present_confirm_ms = BMS_TEMP_PRESENT_CONFIRM_MS,
        .disconnect_confirm_ms = BMS_TEMP_DISCONNECT_CONFIRM_MS,
        .warn_confirm_ms = BMS_TEMP_WARN_CONFIRM_MS,
        .recover_confirm_ms = BMS_TEMP_RECOVER_CONFIRM_MS,
    };
    monitor->temp_min_degC = NAN;
    monitor->temp_max_degC = NAN;
    monitor->temp_avg_degC = NAN;
}

int bms_temp_monitor_validate_config(const struct bms_temp_monitor_config *config)
{
    if (config == NULL || !isfinite(config->valid_min_degC) || !isfinite(config->valid_max_degC) ||
        !isfinite(config->warn_degC) || !isfinite(config->recover_degC) ||
        config->valid_min_degC < BMS_TEMP_VALID_MIN_DEGC ||
        config->valid_max_degC > BMS_TEMP_VALID_MAX_DEGC ||
        config->valid_min_degC >= config->valid_max_degC ||
        config->warn_degC < 30.0F || config->warn_degC > 80.0F ||
        config->warn_degC > config->valid_max_degC ||
        config->recover_degC < config->valid_min_degC ||
        config->recover_degC >= config->warn_degC || config->present_confirm_ms == 0U ||
        config->disconnect_confirm_ms == 0U || config->warn_confirm_ms == 0U ||
        config->recover_confirm_ms == 0U) {
        return -EINVAL;
    }

    return 0;
}

void bms_temp_monitor_update(struct bms_temp_monitor *monitor, const float *temperatures,
                             size_t count, bool fresh, uint32_t elapsed_ms)
{
    bool valid[CONFIG_BMS_IC_MAX_THERMISTORS] = {false};

    if (!fresh) {
        return;
    }

    for (size_t i = 0U; i < CONFIG_BMS_IC_MAX_THERMISTORS; i++) {
        valid[i] = i < count && valid_temperature(monitor, temperatures[i]);
        if (valid[i]) {
            add_sample(monitor, i, temperatures[i]);
        }

        update_state(monitor, i, valid[i], elapsed_ms);
        update_overtemperature(monitor, i, valid[i], elapsed_ms);

        if (valid[i]) {
            monitor->invalid_mask &= ~BIT(i);
        } else {
            monitor->invalid_mask |= BIT(i);
        }

        if (monitor->state[i] == BMS_EXT_TEMP_PRESENT) {
            monitor->present_mask |= BIT(i);
        } else {
            monitor->present_mask &= ~BIT(i);
        }
    }

    update_aggregate(monitor, valid);
}

void bms_temp_monitor_clear_history(struct bms_temp_monitor *monitor)
{
    monitor->disconnected_latched_mask = 0U;
}
