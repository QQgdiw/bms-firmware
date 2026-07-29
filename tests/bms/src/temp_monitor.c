/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <math.h>
#include <string.h>

#include <zephyr/sys/util.h>
#include <zephyr/ztest.h>

#include <bms/bms.h>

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

ZTEST(temp_monitor, test_confirmation_boundaries_and_transients)
{
    struct bms_temp_monitor monitor;
    float temperatures[5] = {25.0F, NAN, NAN, NAN, NAN};

    bms_temp_monitor_init(&monitor);
    update_seconds(&monitor, temperatures, true, 4U);
    zassert_equal(BMS_EXT_TEMP_STARTUP, monitor.state[0]);
    zassert_equal(0U, monitor.present_mask);
    update_seconds(&monitor, temperatures, true, 1U);
    zassert_equal(BMS_EXT_TEMP_PRESENT, monitor.state[0]);

    temperatures[0] = NAN;
    update_seconds(&monitor, temperatures, true, 2U);
    zassert_equal(BMS_EXT_TEMP_PRESENT, monitor.state[0]);
    zassert_equal(0U, monitor.disconnected_latched_mask);
    temperatures[0] = 25.0F;
    bms_temp_monitor_update(&monitor, temperatures, 5U, true, 1000U);
    zassert_equal(BMS_EXT_TEMP_PRESENT, monitor.state[0]);

    temperatures[0] = -40.1F;
    update_seconds(&monitor, temperatures, true, 2U);
    zassert_equal(BMS_EXT_TEMP_PRESENT, monitor.state[0]);
    zassert_equal(0U, monitor.disconnected_latched_mask);
    temperatures[0] = 25.0F;
    bms_temp_monitor_update(&monitor, temperatures, 5U, true, 1000U);
    zassert_equal(BMS_EXT_TEMP_PRESENT, monitor.state[0]);

    temperatures[0] = NAN;
    update_seconds(&monitor, temperatures, true, 3U);
    zassert_equal(BMS_EXT_TEMP_DISCONNECTED_LATCHED, monitor.state[0]);
    temperatures[0] = 25.0F;
    update_seconds(&monitor, temperatures, true, 4U);
    zassert_equal(BMS_EXT_TEMP_DISCONNECTED_LATCHED, monitor.state[0]);
    update_seconds(&monitor, temperatures, true, 1U);
    zassert_equal(BMS_EXT_TEMP_PRESENT, monitor.state[0]);
}

ZTEST(temp_monitor, test_hot_nonpresent_probe_never_alarms)
{
    struct bms_temp_monitor monitor;
    float temperatures[5] = {NAN, NAN, NAN, NAN, NAN};

    bms_temp_monitor_init(&monitor);
    bms_temp_monitor_update(&monitor, temperatures, 5U, true, 1000U);
    zassert_equal(BMS_EXT_TEMP_ABSENT, monitor.state[0]);

    temperatures[0] = 60.0F;
    update_seconds(&monitor, temperatures, true, 3U);
    zassert_equal(BMS_EXT_TEMP_ABSENT, monitor.state[0]);
    zassert_equal(0U, monitor.overtemp_mask);
    update_seconds(&monitor, temperatures, true, 1U);
    zassert_equal(BMS_EXT_TEMP_ABSENT, monitor.state[0]);
    zassert_equal(0U, monitor.overtemp_mask);

    temperatures[0] = NAN;
    bms_temp_monitor_update(&monitor, temperatures, 5U, true, 1000U);
    zassert_equal(BMS_EXT_TEMP_ABSENT, monitor.state[0]);
    zassert_equal(0U, monitor.overtemp_mask);

    temperatures[0] = 60.0F;
    update_seconds(&monitor, temperatures, true, 5U);
    zassert_equal(BMS_EXT_TEMP_PRESENT, monitor.state[0]);
    zassert_equal(0U, monitor.overtemp_mask);
    update_seconds(&monitor, temperatures, true, 1U);
    zassert_equal(0U, monitor.overtemp_mask);
    update_seconds(&monitor, temperatures, true, 1U);
    zassert_equal(BIT(0), monitor.overtemp_mask);
}

ZTEST(temp_monitor, test_alarm_is_retained_across_disconnect)
{
    struct bms_temp_monitor monitor;
    float temperatures[5] = {25.0F, NAN, NAN, NAN, NAN};

    bms_temp_monitor_init(&monitor);
    update_seconds(&monitor, temperatures, true, 5U);
    temperatures[0] = 60.0F;
    update_seconds(&monitor, temperatures, true, 4U);
    zassert_equal(BIT(0), monitor.overtemp_mask);

    temperatures[0] = NAN;
    update_seconds(&monitor, temperatures, true, 3U);
    zassert_equal(BMS_EXT_TEMP_DISCONNECTED_LATCHED, monitor.state[0]);
    zassert_equal(BIT(0), monitor.overtemp_mask);
    zassert_equal(0U, monitor.recover_ms[0]);

    temperatures[0] = 30.0F;
    update_seconds(&monitor, temperatures, true, 4U);
    zassert_equal(BMS_EXT_TEMP_DISCONNECTED_LATCHED, monitor.state[0]);
    zassert_equal(BIT(0), monitor.overtemp_mask);
    zassert_equal(0U, monitor.recover_ms[0]);
    update_seconds(&monitor, temperatures, true, 1U);
    zassert_equal(BMS_EXT_TEMP_PRESENT, monitor.state[0]);
    update_seconds(&monitor, temperatures, true, 8U);
    zassert_equal(BIT(0), monitor.overtemp_mask);
    update_seconds(&monitor, temperatures, true, 1U);
    zassert_equal(0U, monitor.overtemp_mask);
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

ZTEST(temp_monitor, test_filter_uses_latest_until_third_sample)
{
    struct bms_temp_monitor monitor;
    float temperatures[5] = {100.0F, NAN, NAN, NAN, NAN};

    bms_temp_monitor_init(&monitor);
    monitor.config.present_confirm_ms = 1U;
    bms_temp_monitor_update(&monitor, temperatures, 5U, true, 1000U);
    zassert_within(100.0F, monitor.temp_avg_degC, 0.001F);

    temperatures[0] = 20.0F;
    bms_temp_monitor_update(&monitor, temperatures, 5U, true, 1000U);
    zassert_within(20.0F, monitor.temp_avg_degC, 0.001F);

    temperatures[0] = 100.0F;
    bms_temp_monitor_update(&monitor, temperatures, 5U, true, 1000U);
    zassert_within(100.0F, monitor.temp_avg_degC, 0.001F);

    temperatures[0] = 20.0F;
    bms_temp_monitor_update(&monitor, temperatures, 5U, true, 1000U);
    zassert_within(20.0F, monitor.temp_avg_degC, 0.001F);
}

ZTEST(temp_monitor, test_five_probe_hotplug_and_recovery)
{
    struct bms_temp_monitor monitor;
    float temperatures[5] = {NAN, NAN, NAN, NAN, NAN};
    const uint32_t all_probes = BIT(0) | BIT(1) | BIT(2) | BIT(3) | BIT(4);

    bms_temp_monitor_init(&monitor);
    bms_temp_monitor_update(&monitor, temperatures, 5U, true, 1000U);
    temperatures[0] = 20.0F;
    temperatures[1] = 21.0F;
    temperatures[2] = 22.0F;
    temperatures[3] = 23.0F;
    temperatures[4] = 24.0F;
    update_seconds(&monitor, temperatures, true, 5U);
    zassert_equal(all_probes, monitor.present_mask);

    temperatures[2] = NAN;
    update_seconds(&monitor, temperatures, true, 2U);
    zassert_equal(all_probes, monitor.present_mask);
    update_seconds(&monitor, temperatures, true, 1U);
    zassert_equal(all_probes & ~BIT(2), monitor.present_mask);
    zassert_true(monitor.disconnected_latched_mask & BIT(2));

    temperatures[2] = 22.0F;
    update_seconds(&monitor, temperatures, true, 4U);
    zassert_equal(all_probes & ~BIT(2), monitor.present_mask);
    update_seconds(&monitor, temperatures, true, 1U);
    zassert_equal(all_probes, monitor.present_mask);
    zassert_true(monitor.disconnected_latched_mask & BIT(2));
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
    config.valid_max_degC = 125.0F;
    config.warn_degC = 29.9F;
    config.recover_degC = 20.0F;
    zassert_equal(-EINVAL, bms_temp_monitor_validate_config(&config));
    config.warn_degC = 30.0F;
    config.recover_degC = 29.9F;
    zassert_equal(0, bms_temp_monitor_validate_config(&config));
    config.recover_degC = 30.0F;
    zassert_equal(-EINVAL, bms_temp_monitor_validate_config(&config));
    config.warn_degC = 80.0F;
    config.recover_degC = 79.9F;
    zassert_equal(0, bms_temp_monitor_validate_config(&config));
    config.warn_degC = 80.1F;
    zassert_equal(-EINVAL, bms_temp_monitor_validate_config(&config));
    zassert_equal(-EINVAL, bms_temp_monitor_validate_config(NULL));
}

ZTEST(temp_monitor, test_missing_nvm_fields_keep_safe_defaults)
{
    struct bms_context local = {0};

    bms_init_config(&local, CELL_TYPE_NMC, 10.0F);
    local.nominal_capacity_Ah = 11.0F;
    local.ic_conf.cell_ov_limit = 4.10F;
    local.temp_monitor.config.warn_degC = 0.0F;
    local.temp_monitor.config.recover_degC = 0.0F;
    local.ic_conf.fet_ot_limit = 0.0F;
    local.ic_conf.fet_ot_recovery = 0.0F;
    local.ic_conf.fet_ot_delay_s = 0U;

    zassert_equal(0, bms_temp_config_migrate(&local, 0U));
    zassert_within(45.0F, local.temp_monitor.config.warn_degC, 0.001F);
    zassert_within(40.0F, local.temp_monitor.config.recover_degC, 0.001F);
    zassert_within(100.0F, local.ic_conf.fet_ot_limit, 0.001F);
    zassert_within(80.0F, local.ic_conf.fet_ot_recovery, 0.001F);
    zassert_equal(2U, local.ic_conf.fet_ot_delay_s);
    zassert_within(11.0F, local.nominal_capacity_Ah, 0.001F);
    zassert_within(4.10F, local.ic_conf.cell_ov_limit, 0.001F);
}

ZTEST(temp_monitor, test_current_nvm_version_preserves_temperature_configuration)
{
    struct bms_context local = {0};

    bms_init_runtime(&local);
    bms_init_config(&local, CELL_TYPE_NMC, 10.0F);
    local.temp_monitor.config.warn_degC = 55.0F;
    local.temp_monitor.config.recover_degC = 45.0F;
    local.ic_conf.fet_ot_limit = 110.0F;
    local.ic_conf.fet_ot_recovery = 90.0F;
    local.ic_conf.fet_ot_delay_s = 4U;

    zassert_equal(0, bms_temp_config_migrate(&local, BMS_TEMP_CONFIG_VERSION));
    zassert_within(55.0F, local.temp_monitor.config.warn_degC, 0.001F);
    zassert_within(45.0F, local.temp_monitor.config.recover_degC, 0.001F);
    zassert_within(110.0F, local.ic_conf.fet_ot_limit, 0.001F);
    zassert_within(90.0F, local.ic_conf.fet_ot_recovery, 0.001F);
    zassert_equal(4U, local.ic_conf.fet_ot_delay_s);
}

ZTEST(temp_monitor, test_unknown_nvm_version_uses_safe_temperature_defaults)
{
    struct bms_context local = {0};

    bms_init_config(&local, CELL_TYPE_NMC, 12.0F);
    local.temp_monitor.config.warn_degC = NAN;
    local.ic_conf.fet_ot_limit = NAN;

    zassert_equal(0, bms_temp_config_migrate(&local, UINT16_MAX));
    zassert_within(45.0F, local.temp_monitor.config.warn_degC, 0.001F);
    zassert_within(100.0F, local.ic_conf.fet_ot_limit, 0.001F);
    zassert_within(12.0F, local.nominal_capacity_Ah, 0.001F);
}

ZTEST(temp_monitor, test_temperature_config_rejects_invalid_values)
{
    struct bms_context local = {0};

    bms_init_runtime(&local);
    bms_init_config(&local, CELL_TYPE_NMC, 10.0F);
    zassert_equal(0, bms_validate_temperature_config(&local));

    local.temp_monitor.config.warn_degC = NAN;
    zassert_equal(-EINVAL, bms_validate_temperature_config(&local));
    local.temp_monitor.config.warn_degC = 45.0F;

    local.temp_monitor.config.recover_degC = local.temp_monitor.config.warn_degC;
    zassert_equal(-EINVAL, bms_validate_temperature_config(&local));
    local.temp_monitor.config.recover_degC = 40.0F;

    local.ic_conf.fet_ot_recovery = local.ic_conf.fet_ot_limit - 9.0F;
    zassert_equal(-EINVAL, bms_validate_temperature_config(&local));
    local.ic_conf.fet_ot_recovery = 80.0F;

    local.ic_conf.fet_ot_delay_s = 0U;
    zassert_equal(-EINVAL, bms_validate_temperature_config(&local));
    local.ic_conf.fet_ot_delay_s = 11U;
    zassert_equal(-EINVAL, bms_validate_temperature_config(&local));
}

ZTEST(temp_monitor, test_legacy_temperature_config_rejects_nonfinite_values)
{
    static const float values[] = {NAN, INFINITY, -INFINITY};

    for (size_t field = 0U; field < 5U; field++) {
        for (size_t value = 0U; value < ARRAY_SIZE(values); value++) {
            struct bms_context local = {0};

            bms_init_runtime(&local);
            bms_init_config(&local, CELL_TYPE_NMC, 10.0F);
            switch (field) {
                case 0:
                    local.ic_conf.dis_ot_limit = values[value];
                    break;
                case 1:
                    local.ic_conf.dis_ut_limit = values[value];
                    break;
                case 2:
                    local.ic_conf.chg_ot_limit = values[value];
                    break;
                case 3:
                    local.ic_conf.chg_ut_limit = values[value];
                    break;
                default:
                    local.ic_conf.temp_limit_hyst = values[value];
                    break;
            }

            zassert_equal(-EINVAL, bms_validate_temperature_config(&local),
                          "field %u nonfinite case %u accepted", field, value);
        }
    }
}

ZTEST(temp_monitor, test_legacy_temperature_config_rejects_bounds_and_relationships)
{
    struct bms_context local = {0};

    bms_init_runtime(&local);
    bms_init_config(&local, CELL_TYPE_NMC, 10.0F);

    local.ic_conf.dis_ot_limit = 120.1F;
    zassert_equal(-EINVAL, bms_validate_temperature_config(&local));
    local.ic_conf.dis_ot_limit = 45.0F;
    local.ic_conf.dis_ut_limit = -40.1F;
    zassert_equal(-EINVAL, bms_validate_temperature_config(&local));
    local.ic_conf.dis_ut_limit = -20.0F;
    local.ic_conf.chg_ot_limit = -0.1F;
    zassert_equal(-EINVAL, bms_validate_temperature_config(&local));
    local.ic_conf.chg_ot_limit = 45.0F;
    local.ic_conf.chg_ut_limit = 100.1F;
    zassert_equal(-EINVAL, bms_validate_temperature_config(&local));
    local.ic_conf.chg_ut_limit = 0.0F;
    local.ic_conf.temp_limit_hyst = 0.9F;
    zassert_equal(-EINVAL, bms_validate_temperature_config(&local));
    local.ic_conf.temp_limit_hyst = 20.1F;
    zassert_equal(-EINVAL, bms_validate_temperature_config(&local));

    local.ic_conf.temp_limit_hyst = 2.0F;
    local.ic_conf.dis_ot_limit = 19.0F;
    local.ic_conf.dis_ut_limit = 0.0F;
    zassert_equal(-EINVAL, bms_validate_temperature_config(&local));
    local.ic_conf.dis_ot_limit = 45.0F;
    local.ic_conf.chg_ot_limit = 19.0F;
    local.ic_conf.chg_ut_limit = 0.0F;
    zassert_equal(-EINVAL, bms_validate_temperature_config(&local));
}

ZTEST(temp_monitor, test_temperature_telemetry_reports_masks_aggregates_and_effective_errors)
{
    struct bms_context local = {0};
    float temperatures[5] = {25.0F, NAN, 50.0F, 30.0F, 40.0F};

    bms_init_runtime(&local);
    bms_init_config(&local, CELL_TYPE_NMC, 10.0F);
    local.ic_data.used_thermistors = 5U;
    memcpy(local.ic_data.cell_temps, temperatures, sizeof(temperatures));
    local.ic_data.error_flags = BMS_ERR_CELL_OVERVOLTAGE;
    local.latched_error_flags = BMS_ERR_FET_OVERTEMP;

    for (uint32_t now_ms = 0U; now_ms <= 7000U; now_ms += 1000U) {
        bms_temperature_update(&local, true, now_ms);
    }

    zassert_equal(BIT(0) | BIT(2) | BIT(3) | BIT(4), local.temp_monitor.present_mask);
    zassert_equal(BIT(1), local.temp_monitor.invalid_mask);
    zassert_equal(0U, local.temp_monitor.disconnected_latched_mask);
    zassert_equal(BIT(2), local.temp_monitor.overtemp_mask);
    zassert_within(25.0F, local.temp_monitor.temp_min_degC, 0.001F);
    zassert_within(50.0F, local.temp_monitor.temp_max_degC, 0.001F);
    zassert_within(36.25F, local.temp_monitor.temp_avg_degC, 0.001F);
    zassert_equal(BMS_ERR_CELL_OVERVOLTAGE | BMS_ERR_FET_OVERTEMP,
                  bms_effective_error_flags(&local));
}

ZTEST(temp_monitor, test_manual_clear_request_is_consumed_by_temperature_update)
{
    struct bms_context local = {0};
    float temperatures[5] = {25.0F, 25.0F, 25.0F, 25.0F, 25.0F};

    bms_init_runtime(&local);
    bms_init_config(&local, CELL_TYPE_NMC, 10.0F);
    local.ic_data.used_thermistors = 5U;
    memcpy(local.ic_data.cell_temps, temperatures, sizeof(temperatures));
    local.ic_data.mosfet_temp = 25.0F;
    local.ic_data.shunt_temp = 25.0F;
    local.ic_data.current = 0.0F;
    local.latched_error_flags = BMS_ERR_FET_OVERTEMP;

    for (uint32_t now_ms = 0U; now_ms <= 30000U; now_ms += 1000U) {
        bms_temperature_update(&local, true, now_ms);
    }
    zassert_equal(1, bms_request_thermal_shutdown_clear(&local));
    zassert_true(local.latched_error_flags & BMS_ERR_FET_OVERTEMP);

    bms_temperature_update(&local, true, 30000U);
    zassert_false(local.latched_error_flags & BMS_ERR_FET_OVERTEMP);
}

ZTEST(temp_monitor, test_failed_manual_clear_request_is_consumed_once)
{
    struct bms_context local = {0};
    float temperatures[5] = {25.0F, 25.0F, 25.0F, 25.0F, 25.0F};

    bms_init_runtime(&local);
    bms_init_config(&local, CELL_TYPE_NMC, 10.0F);
    local.ic_data.used_thermistors = 5U;
    memcpy(local.ic_data.cell_temps, temperatures, sizeof(temperatures));
    local.ic_data.mosfet_temp = 25.0F;
    local.ic_data.shunt_temp = 25.0F;
    local.ic_data.current = 2.0F;
    local.latched_error_flags = BMS_ERR_FET_OVERTEMP;

    zassert_equal(1, bms_request_thermal_shutdown_clear(&local));
    bms_temperature_update(&local, true, 0U);
    zassert_true(local.latched_error_flags & BMS_ERR_FET_OVERTEMP);

    local.ic_data.current = 0.0F;
    for (uint32_t now_ms = 1000U; now_ms <= 31000U; now_ms += 1000U) {
        bms_temperature_update(&local, true, now_ms);
    }
    zassert_true(local.latched_error_flags & BMS_ERR_FET_OVERTEMP);
}

ZTEST_SUITE(temp_monitor, NULL, NULL, NULL, NULL, NULL);
