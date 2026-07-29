/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <math.h>

#include <zephyr/sys/util.h>
#include <zephyr/ztest.h>

#include <bms/temp_monitor.h>

static void update_seconds(struct bms_temp_monitor *monitor, const float *temperatures,
                           bool fresh, unsigned int seconds)
{
    for (unsigned int i = 0; i < seconds; i++) {
        bms_temp_monitor_update(monitor, temperatures, 5U, fresh, 1000U);
    }
}

ZTEST(temp_monitor, test_optional_probe_lifecycle)
{
    struct bms_temp_monitor monitor;
    float temperatures[5] = {NAN, NAN, NAN, NAN, NAN};

    bms_temp_monitor_init(&monitor);

    update_seconds(&monitor, temperatures, true, 5U);
    zassert_equal(BMS_EXT_TEMP_ABSENT, monitor.state[0]);

    temperatures[0] = 25.0F;
    update_seconds(&monitor, temperatures, true, 5U);
    zassert_equal(BMS_EXT_TEMP_PRESENT, monitor.state[0]);
    zassert_equal(BIT(0), monitor.present_mask);

    temperatures[0] = NAN;
    update_seconds(&monitor, temperatures, true, 3U);
    zassert_equal(BMS_EXT_TEMP_DISCONNECTED_LATCHED, monitor.state[0]);
    zassert_true(monitor.disconnected_latched_mask & BIT(0));

    temperatures[0] = 25.0F;
    update_seconds(&monitor, temperatures, true, 5U);
    zassert_equal(BMS_EXT_TEMP_PRESENT, monitor.state[0]);
    zassert_true(monitor.disconnected_latched_mask & BIT(0));

    bms_temp_monitor_clear_history(&monitor);
    zassert_equal(BMS_EXT_TEMP_PRESENT, monitor.state[0]);
    zassert_equal(0U, monitor.disconnected_latched_mask);
}

ZTEST(temp_monitor, test_bus_failure_does_not_disconnect_probe)
{
    struct bms_temp_monitor monitor;
    float temperatures[5] = {25.0F, NAN, NAN, NAN, NAN};

    bms_temp_monitor_init(&monitor);
    update_seconds(&monitor, temperatures, true, 5U);
    update_seconds(&monitor, temperatures, false, 20U);

    zassert_equal(BMS_EXT_TEMP_PRESENT, monitor.state[0]);
    zassert_equal(0U, monitor.invalid_ms[0]);
}

ZTEST(temp_monitor, test_overtemperature_hysteresis)
{
    struct bms_temp_monitor monitor;
    float temperatures[5] = {25.0F, NAN, NAN, NAN, NAN};

    bms_temp_monitor_init(&monitor);
    update_seconds(&monitor, temperatures, true, 5U);
    temperatures[0] = 45.0F;
    update_seconds(&monitor, temperatures, true, 2U);
    zassert_equal(0U, monitor.overtemp_mask);
    update_seconds(&monitor, temperatures, true, 1U);
    zassert_equal(0U, monitor.overtemp_mask);
    update_seconds(&monitor, temperatures, true, 1U);
    zassert_equal(BIT(0), monitor.overtemp_mask);

    temperatures[0] = 40.0F;
    update_seconds(&monitor, temperatures, true, 10U);
    zassert_equal(BIT(0), monitor.overtemp_mask);

    temperatures[0] = 39.0F;
    update_seconds(&monitor, temperatures, true, 9U);
    zassert_equal(BIT(0), monitor.overtemp_mask);
    update_seconds(&monitor, temperatures, true, 1U);
    zassert_equal(BIT(0), monitor.overtemp_mask);
    update_seconds(&monitor, temperatures, true, 1U);
    zassert_equal(0U, monitor.overtemp_mask);
}

ZTEST(temp_monitor, test_median_and_aggregate)
{
    struct bms_temp_monitor monitor;
    float temperatures[5] = {20.0F, 10.0F, 30.0F, 40.0F, 50.0F};

    bms_temp_monitor_init(&monitor);
    update_seconds(&monitor, temperatures, true, 5U);
    zassert_true(monitor.aggregate_valid);
    zassert_within(10.0F, monitor.temp_min_degC, 0.001F);
    zassert_within(50.0F, monitor.temp_max_degC, 0.001F);
    zassert_within(30.0F, monitor.temp_avg_degC, 0.001F);

    temperatures[0] = 100.0F;
    bms_temp_monitor_update(&monitor, temperatures, 5U, true, 1000U);
    temperatures[0] = 20.0F;
    bms_temp_monitor_update(&monitor, temperatures, 5U, true, 1000U);
    zassert_within(10.0F, monitor.temp_min_degC, 0.001F);
    zassert_within(50.0F, monitor.temp_max_degC, 0.001F);
    zassert_within(30.0F, monitor.temp_avg_degC, 0.001F);

    for (size_t i = 0; i < ARRAY_SIZE(temperatures); i++) {
        temperatures[i] = NAN;
    }
    update_seconds(&monitor, temperatures, true, 3U);
    zassert_false(monitor.aggregate_valid);
    zassert_true(isnan(monitor.temp_min_degC));
    zassert_true(isnan(monitor.temp_max_degC));
    zassert_true(isnan(monitor.temp_avg_degC));
}

ZTEST(temp_monitor, test_invalid_samples_and_config)
{
    struct bms_temp_monitor monitor;
    float temperatures[5] = {-40.0F, 125.0F, -40.1F, 125.1F, NAN};
    struct bms_temp_monitor_config config = {
        .valid_min_degC = -40.0F,
        .valid_max_degC = 125.0F,
        .warn_degC = 45.0F,
        .recover_degC = 40.0F,
        .present_confirm_ms = 5000U,
        .disconnect_confirm_ms = 3000U,
        .warn_confirm_ms = 3000U,
        .recover_confirm_ms = 10000U,
    };

    bms_temp_monitor_init(&monitor);
    update_seconds(&monitor, temperatures, true, 5U);
    zassert_equal(BIT(0) | BIT(1), monitor.present_mask);
    zassert_equal(BIT(2) | BIT(3) | BIT(4), monitor.invalid_mask);

    zassert_equal(0, bms_temp_monitor_validate_config(&config));
    config.valid_min_degC = config.valid_max_degC;
    zassert_equal(-EINVAL, bms_temp_monitor_validate_config(&config));
    config.valid_min_degC = -40.0F;
    config.recover_degC = config.warn_degC;
    zassert_equal(-EINVAL, bms_temp_monitor_validate_config(&config));
    config.recover_degC = 40.0F;
    config.warn_confirm_ms = 0U;
    zassert_equal(-EINVAL, bms_temp_monitor_validate_config(&config));
    config.warn_confirm_ms = 3000U;
    config.valid_min_degC = -40.1F;
    zassert_equal(-EINVAL, bms_temp_monitor_validate_config(&config));
    config.valid_min_degC = -40.0F;
    config.valid_max_degC = 125.1F;
    zassert_equal(-EINVAL, bms_temp_monitor_validate_config(&config));
    zassert_equal(-EINVAL, bms_temp_monitor_validate_config(NULL));
}

ZTEST_SUITE(temp_monitor, NULL, NULL, NULL, NULL, NULL);
