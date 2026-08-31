/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/ztest.h>

#include <bms/bms.h>
#include <zephyr/drivers/emul.h>

#include "bq769x2_emul.h"
#include "bq769x2_registers.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <time.h>

struct bms_context bms = {
    .ic_dev = DEVICE_DT_GET(DT_ALIAS(bms_ic)),
};

static const struct emul *bms_ic_emul = EMUL_DT_GET(DT_ALIAS(bms_ic));

void init_conf()
{
    bq769x2_emul_reset_security(bms_ic_emul);

    bms.ic_conf.cell_ov_limit = 3.65;
    bms.ic_conf.cell_ov_delay_ms = 2000;

    bms.ic_conf.cell_uv_limit = 2.8;
    bms.ic_conf.cell_uv_delay_ms = 2000;

    bms.ic_conf.dis_ut_limit = -20;
    bms.ic_conf.dis_ot_limit = 45;
    bms.ic_conf.chg_ut_limit = 0;
    bms.ic_conf.chg_ot_limit = 45;
    bms.ic_conf.temp_limit_hyst = 2;
    bms.ic_conf.fet_ot_limit = 100.0F;
    bms.ic_conf.fet_ot_recovery = 80.0F;
    bms.ic_conf.fet_ot_delay_s = 2U;

    bms.ic_conf.bal_cell_voltage_min = 3.2;
    bms.ic_conf.bal_idle_delay = 5 * 60;
    bms.ic_conf.bal_cell_voltage_diff = 0.01;

    for (int i = 0; i < CONFIG_BMS_IC_MAX_CELLS; i++) {
        bms.ic_data.cell_voltages[i] = 3.3;
    }
    bms.ic_data.cell_voltage_min = 3.3;
    bms.ic_data.cell_voltage_max = 3.3;
    bms.ic_data.cell_voltage_avg = 3.3;

    for (int i = 0; i < CONFIG_BMS_IC_MAX_THERMISTORS; i++) {
        bms.ic_data.cell_temps[i] = 25;
    }
    bms.ic_data.cell_temp_min = 25;
    bms.ic_data.cell_temp_max = 25;
    bms.ic_data.cell_temp_avg = 25;

    bms.state = BMS_STATE_OFF;
    bms.ic_data.error_flags = 0;
    bms.ic_data.current = 0.0F;
    bms.ic_data.mosfet_temp = 25.0F;
    bms.ic_data.shunt_temp = 25.0F;
    bms.ic_data.used_thermistors = CONFIG_BMS_IC_MAX_THERMISTORS;

    bms.full = false;
    bms.empty = false;

    bms.chg_enable = true;
    bms.dis_enable = true;

    bms_init_runtime(&bms);
}

static void prepare_enabled_fets_for_startup_failure(void)
{
    init_conf();
    zassert_ok(bms_ic_set_switches(bms.ic_dev, BMS_SWITCH_CHG | BMS_SWITCH_DIS, true));
}

static void assert_startup_failure_is_fail_closed(int expected_ret)
{
    int ret = bms_startup_configure(&bms);

    zassert_equal(expected_ret, ret);
    zassert_equal(BMS_STATE_SHUTDOWN, bms.state);
    zassert_true(bms.latched_error_flags & BMS_ERR_TEMP_CONFIG_FAILURE);
    zassert_equal(expected_ret, bms.last_fault_errno);
    zassert_equal(0, bms.last_shutdown_errno);
    zassert_false(bms_chg_allowed(&bms));
    zassert_false(bms_dis_allowed(&bms));
    zassert_true(bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL)
                 & BIT(0));
    zassert_true(bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL)
                 & BIT(2));

    bms_state_machine(&bms);

    zassert_equal(BMS_STATE_SHUTDOWN, bms.state);
    zassert_false(bms_chg_allowed(&bms));
    zassert_false(bms_dis_allowed(&bms));
    zassert_true(bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL)
                 & BIT(0));
    zassert_true(bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL)
                 & BIT(2));
    zassert_equal(-EBUSY, bms_clear_thermal_shutdown(&bms));
    zassert_true(bms.latched_error_flags & BMS_ERR_TEMP_CONFIG_FAILURE);
}

ZTEST(state_machine, test_shutdown_reports_persistent_fet_control_failure)
{
    prepare_enabled_fets_for_startup_failure();
    bq769x2_emul_fail_data_mem_writes(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL, 2U);

    int ret = bms_shutdown(&bms);

    zassert_equal(-EIO, ret);
    zassert_equal(BMS_STATE_SHUTDOWN, bms.state);
    zassert_false(bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL)
                  & BIT(0));
    zassert_false(bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL)
                  & BIT(2));
}

ZTEST(state_machine, test_switch_write_failures_enter_checked_shutdown_without_normal_progress)
{
    static const struct {
        enum bms_state initial_state;
        bool full;
        bool empty;
    } cases[] = {
        {BMS_STATE_OFF, true, false},
        {BMS_STATE_OFF, false, true},
        {BMS_STATE_CHG, false, false},
        {BMS_STATE_CHG, true, false},
        {BMS_STATE_DIS, false, false},
        {BMS_STATE_DIS, false, true},
        {BMS_STATE_NORMAL, true, false},
        {BMS_STATE_NORMAL, false, true},
    };

    for (size_t i = 0U; i < ARRAY_SIZE(cases); i++) {
        init_conf();
        bms.state = cases[i].initial_state;
        bms.full = cases[i].full;
        bms.empty = cases[i].empty;
        bq769x2_emul_fail_next_data_mem_write(bms_ic_emul,
                                               BQ769X2_SUBCMD_FET_CONTROL);

        bms_state_machine(&bms);

        zassert_equal(BMS_STATE_SHUTDOWN, bms.state, "case %u advanced normally", i);
        zassert_true(bms.latched_error_flags & BMS_ERR_POWER_PATH_FAILURE,
                     "case %u did not latch switch failure", i);
        zassert_equal(-EIO, bms.last_fault_errno, "case %u lost initiating errno", i);
        zassert_equal(0, bms.last_shutdown_errno, "case %u shutdown failed", i);
    }
}

ZTEST(state_machine, test_switch_and_shutdown_failures_preserve_both_diagnostics)
{
    init_conf();
    bms.full = true;
    bq769x2_emul_fail_data_mem_writes(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL, 3U);

    bms_state_machine(&bms);

    zassert_equal(BMS_STATE_SHUTDOWN, bms.state);
    zassert_true(bms.latched_error_flags & BMS_ERR_POWER_PATH_FAILURE);
    zassert_equal(-EIO, bms.last_fault_errno);
    zassert_equal(-EIO, bms.last_shutdown_errno);
}

ZTEST(state_machine, test_normal_with_both_paths_forbidden_closes_both_in_one_iteration)
{
    init_conf();
    zassert_ok(bms_ic_set_switches(bms.ic_dev, BMS_SWITCH_CHG | BMS_SWITCH_DIS, true));
    bms.state = BMS_STATE_NORMAL;
    bms.latched_error_flags = BMS_ERR_FET_OVERTEMP;
    bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL, 0U);

    bms_state_machine(&bms);

    zassert_equal(BMS_STATE_OFF, bms.state);
    zassert_equal(BIT(0) | BIT(2),
                  bq769x2_emul_get_data_mem(bms_ic_emul,
                                           BQ769X2_SUBCMD_FET_CONTROL)
                      & (BIT(0) | BIT(2)));
}

ZTEST(state_machine, test_startup_persistent_acquisition_failure_never_enables_paths)
{
    init_conf();
    bms.full = true;

    for (uint32_t i = 1U; i < CONFIG_BMS_COMPLETE_ACQUISITION_FAILURE_LIMIT; i++) {
        zassert_equal(-EIO, bms_process_measurement_cycle(&bms, -EIO, 1000U));
        zassert_equal(BMS_STATE_OFF, bms.state);
        zassert_false(bms.has_complete_snapshot);
        zassert_false(bms.soc_initialized);
        zassert_equal(i, bms.consecutive_acquisition_failures);
        zassert_false(bms.latched_error_flags & BMS_ERR_COMMUNICATION_FAILURE);
    }

    zassert_equal(-EIO, bms_process_measurement_cycle(&bms, -EIO, 1000U));
    zassert_equal(BMS_STATE_SHUTDOWN, bms.state);
    zassert_false(bms.has_complete_snapshot);
    zassert_false(bms.soc_initialized);
    zassert_true(bms.latched_error_flags & BMS_ERR_COMMUNICATION_FAILURE);
    zassert_equal(-EIO, bms.last_fault_errno);
    zassert_equal(0, bms.last_shutdown_errno);
}

ZTEST(state_machine, test_transient_startup_failure_recovers_on_first_complete_snapshot)
{
    init_conf();
    bms.full = true;

    zassert_equal(-EIO, bms_process_measurement_cycle(&bms, -EIO, 1000U));
    zassert_equal(0, bms_process_measurement_cycle(&bms, 0, 1000U));

    zassert_true(bms.has_complete_snapshot);
    zassert_true(bms.soc_initialized);
    zassert_equal(0U, bms.consecutive_acquisition_failures);
    zassert_equal(BMS_STATE_DIS, bms.state);
    zassert_false(bms.latched_error_flags & BMS_ERR_COMMUNICATION_FAILURE);
}

ZTEST(state_machine, test_runtime_consecutive_acquisition_failures_latch_fatal_error)
{
    init_conf();
    bms.full = true;
    zassert_equal(0, bms_process_measurement_cycle(&bms, 0, 1000U));
    zassert_equal(BMS_STATE_DIS, bms.state);

    for (uint32_t i = 1U; i < CONFIG_BMS_COMPLETE_ACQUISITION_FAILURE_LIMIT; i++) {
        zassert_equal(-EIO, bms_process_measurement_cycle(&bms, -EIO, 1000U));
        zassert_equal(BMS_STATE_DIS, bms.state);
        zassert_equal(i, bms.consecutive_acquisition_failures);
    }

    zassert_equal(-EIO, bms_process_measurement_cycle(&bms, -EIO, 1000U));
    zassert_equal(BMS_STATE_SHUTDOWN, bms.state);
    zassert_true(bms.latched_error_flags & BMS_ERR_COMMUNICATION_FAILURE);

    bms.full = false;
    zassert_equal(-ESHUTDOWN, bms_process_measurement_cycle(&bms, 0, 1000U));
    zassert_equal(BMS_STATE_SHUTDOWN, bms.state);
}

ZTEST(state_machine, test_successful_snapshot_resets_consecutive_failure_counter)
{
    init_conf();

    zassert_equal(-EIO, bms_process_measurement_cycle(&bms, -EIO, 1000U));
    zassert_equal(1U, bms.consecutive_acquisition_failures);
    zassert_equal(0, bms_process_measurement_cycle(&bms, 0, 1000U));
    zassert_equal(0U, bms.consecutive_acquisition_failures);
    zassert_equal(-EIO, bms_process_measurement_cycle(&bms, -EIO, 1000U));
    zassert_equal(1U, bms.consecutive_acquisition_failures);
    zassert_false(bms.latched_error_flags & BMS_ERR_COMMUNICATION_FAILURE);
}

ZTEST(state_machine, test_stale_snapshot_does_not_drive_soc_or_state)
{
    init_conf();
    bms.full = true;
    zassert_equal(0, bms_process_measurement_cycle(&bms, 0, 1000U));
    zassert_equal(BMS_STATE_DIS, bms.state);
    float soc_before = bms.soc;

    bms.full = false;
    bms.ic_data.current = 1000.0F;
    bms.ic_data.cell_voltage_avg = 0.0F;
    zassert_equal(-EIO, bms_process_measurement_cycle(&bms, -EIO, 1000U));

    zassert_equal(BMS_STATE_DIS, bms.state);
    zassert_within(soc_before, bms.soc, 0.0001F);
    zassert_false(bms.temperatures_fresh);
}

ZTEST(state_machine, test_startup_config_success_returns_without_shutdown)
{
    init_conf();

    zassert_ok(bms_startup_configure(&bms));
    zassert_not_equal(BMS_STATE_SHUTDOWN, bms.state);
    zassert_false(bms.latched_error_flags & BMS_ERR_TEMP_CONFIG_FAILURE);
}

ZTEST(state_machine, test_startup_active_failure_does_not_continue_to_configure)
{
    init_conf();
    bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_PROT_OTF_THRESHOLD, 0U);
    bq769x2_emul_fail_next_data_mem_write(bms_ic_emul, BQ769X2_CAL_CURR_CC_GAIN);

    int ret = bms_startup(&bms);

    zassert_equal(-EIO, ret);
    zassert_equal(BMS_STATE_SHUTDOWN, bms.state);
    zassert_true(bms.latched_error_flags & BMS_ERR_TEMP_CONFIG_FAILURE);
    zassert_equal(-EIO, bms.last_fault_errno);
    zassert_equal(0, bms.last_shutdown_errno);
    zassert_equal(0U,
                  bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_PROT_OTF_THRESHOLD));
}

ZTEST(state_machine, test_startup_persistent_active_and_shutdown_failure_is_bounded)
{
    prepare_enabled_fets_for_startup_failure();
    bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_PROT_OTF_THRESHOLD, 0U);
    bq769x2_emul_fail_data_mem_reads(
        bms_ic_emul, BQ769X2_SUBCMD_DEVICE_NUMBER,
        CONFIG_BMS_IC_BQ769X2_ACTIVE_MAX_ATTEMPTS + 1U);
    bq769x2_emul_fail_data_mem_writes(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL, 2U);

    int ret = bms_startup(&bms);

    zassert_equal(-EIO, ret);
    zassert_equal(
        CONFIG_BMS_IC_BQ769X2_ACTIVE_MAX_ATTEMPTS,
        bq769x2_emul_get_data_mem_read_attempts(bms_ic_emul,
                                                BQ769X2_SUBCMD_DEVICE_NUMBER));
    zassert_equal(BMS_STATE_SHUTDOWN, bms.state);
    zassert_true(bms.latched_error_flags & BMS_ERR_TEMP_CONFIG_FAILURE);
    zassert_equal(-EIO, bms.last_fault_errno);
    zassert_equal(-EIO, bms.last_shutdown_errno);
    zassert_equal(0U,
                  bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_PROT_OTF_THRESHOLD));
    zassert_false(bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL)
                  & BIT(0));
    zassert_false(bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL)
                  & BIT(2));

    bq769x2_emul_fail_data_mem_reads(bms_ic_emul, BQ769X2_SUBCMD_DEVICE_NUMBER, 0U);
}

ZTEST(state_machine, test_startup_fet_off_precondition_failure_stops_configuration)
{
    prepare_enabled_fets_for_startup_failure();
    bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_PROT_OTF_THRESHOLD, 0U);
    bq769x2_emul_fail_data_mem_writes(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL, 2U);

    int ret = bms_startup_configure(&bms);

    zassert_equal(-EIO, ret);
    zassert_equal(BMS_STATE_SHUTDOWN, bms.state);
    zassert_true(bms.latched_error_flags & BMS_ERR_TEMP_CONFIG_FAILURE);
    zassert_equal(-EIO, bms.last_fault_errno);
    zassert_equal(-EIO, bms.last_shutdown_errno);
    zassert_equal(0U,
                  bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_PROT_OTF_THRESHOLD));
    zassert_false(bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL)
                  & BIT(0));
    zassert_false(bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL)
                  & BIT(2));
}

ZTEST(state_machine, test_startup_otf_write_failure_is_fail_closed)
{
    prepare_enabled_fets_for_startup_failure();
    bq769x2_emul_fail_next_data_mem_write(bms_ic_emul, BQ769X2_PROT_OTF_THRESHOLD);

    assert_startup_failure_is_fail_closed(-EIO);
}

ZTEST(state_machine, test_startup_non_otf_write_failure_is_fail_closed)
{
    prepare_enabled_fets_for_startup_failure();
    bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_PROT_COV_THRESHOLD, 0U);
    bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_PROT_CUV_THRESHOLD, 0U);
    bq769x2_emul_fail_next_data_mem_write(bms_ic_emul, BQ769X2_PROT_CUV_THRESHOLD);

    assert_startup_failure_is_fail_closed(-EIO);
    zassert_equal(72U,
                  bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_PROT_COV_THRESHOLD));
    zassert_equal(0U,
                  bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_PROT_CUV_THRESHOLD));
}

ZTEST(state_machine, test_startup_otf_readback_mismatch_is_fail_closed)
{
    prepare_enabled_fets_for_startup_failure();
    bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_PROT_OTF_THRESHOLD, 0U);
    bq769x2_emul_drop_next_data_mem_write(bms_ic_emul, BQ769X2_PROT_OTF_THRESHOLD);

    assert_startup_failure_is_fail_closed(-EIO);
}

ZTEST(state_machine, test_startup_other_config_failure_is_fail_closed)
{
    prepare_enabled_fets_for_startup_failure();
    bms.ic_conf.pchg_start_voltage = 3.2F;
    bms.ic_conf.pchg_stop_voltage = 3.1F;

    assert_startup_failure_is_fail_closed(-EINVAL);
}

static void assert_battery_preset_preserves_thermal_shutdown(enum bms_cell_type type)
{
    const uint32_t thermal_errors =
        BMS_ERR_FET_OVERTEMP | BMS_ERR_TEMP_SENSOR_FAILURE;

    init_conf();
    bms.latched_error_flags = thermal_errors;
    bms.warning_flags = BIT(2);
    bms.thermal_recovery_ms = 12345U;
    bms.temp_monitor.disconnected_latched_mask = BIT(0);

    bms_init_config(&bms, type, 10.0F);

    zassert_equal(thermal_errors, bms.latched_error_flags);
    zassert_equal(BIT(2), bms.warning_flags);
    zassert_equal(12345U, bms.thermal_recovery_ms);
    zassert_equal(BIT(0), bms.temp_monitor.disconnected_latched_mask);
    zassert_false(bms_chg_allowed(&bms));
    zassert_false(bms_dis_allowed(&bms));
}

ZTEST(state_machine, test_nmc_preset_preserves_thermal_shutdown)
{
    assert_battery_preset_preserves_thermal_shutdown(CELL_TYPE_NMC);
}

ZTEST(state_machine, test_lfp_preset_preserves_thermal_shutdown)
{
    assert_battery_preset_preserves_thermal_shutdown(CELL_TYPE_LFP);
}

ZTEST(state_machine, test_lto_preset_preserves_thermal_shutdown)
{
    assert_battery_preset_preserves_thermal_shutdown(CELL_TYPE_LTO);
}

ZTEST(state_machine, test_runtime_init_resets_thermal_safety_state_once)
{
    init_conf();
    bms.latched_error_flags =
        BMS_ERR_FET_OVERTEMP | BMS_ERR_TEMP_SENSOR_FAILURE;
    bms.warning_flags = BIT(2);
    bms.thermal_recovery_ms = 12345U;
    bms.temp_monitor.disconnected_latched_mask = BIT(0);

    bms_init_runtime(&bms);

    zassert_equal(0U, bms.latched_error_flags);
    zassert_equal(0U, bms.warning_flags);
    zassert_equal(0U, bms.thermal_recovery_ms);
    zassert_equal(0U, bms.temp_monitor.disconnected_latched_mask);
    zassert_equal(BMS_EXT_TEMP_STARTUP, bms.temp_monitor.state[0]);
    zassert_not_equal(0U, bms.temp_monitor.config.present_confirm_ms);
}

ZTEST(state_machine, test_fet_overtemp_blocks_charge_and_discharge)
{
    init_conf();
    bms.ic_data.error_flags = BMS_ERR_FET_OVERTEMP;

    bms_temperature_update(&bms, true, 1000U);

    zassert_false(bms_chg_allowed(&bms));
    zassert_false(bms_dis_allowed(&bms));
    zassert_true(bms.latched_error_flags & BMS_ERR_FET_OVERTEMP);
}

ZTEST(state_machine, test_thermal_shutdown_requires_manual_clear_after_30_seconds)
{
    init_conf();
    bms.latched_error_flags = BMS_ERR_FET_OVERTEMP;
    bms.ic_data.mosfet_temp = 79.0F;
    bms.ic_data.shunt_temp = 79.0F;
    bms.ic_data.current = 0.5F;

    for (uint32_t now_ms = 0U; now_ms < 30000U; now_ms += 1000U) {
        bms_temperature_update(&bms, true, now_ms);
    }
    zassert_equal(-EBUSY, bms_clear_thermal_shutdown(&bms));
    zassert_true(bms.latched_error_flags & BMS_ERR_FET_OVERTEMP);

    bms_temperature_update(&bms, true, 30000U);
    zassert_true(bms.latched_error_flags & BMS_ERR_FET_OVERTEMP);
    zassert_equal(0, bms_clear_thermal_shutdown(&bms));
    zassert_false(bms.latched_error_flags & BMS_ERR_FET_OVERTEMP);
}

ZTEST(state_machine, test_thermal_recovery_rejects_hot_or_high_current_samples)
{
    init_conf();
    bms.latched_error_flags = BMS_ERR_FET_OVERTEMP;
    bms.ic_data.mosfet_temp = 80.0F;
    bms.ic_data.shunt_temp = 79.0F;
    bms.ic_data.current = 0.5F;
    bms_temperature_update(&bms, true, 0U);
    zassert_equal(-EBUSY, bms_clear_thermal_shutdown(&bms));

    bms.ic_data.mosfet_temp = 79.0F;
    bms.ic_data.current = 1.0F;
    bms_temperature_update(&bms, true, 1000U);
    zassert_equal(-EBUSY, bms_clear_thermal_shutdown(&bms));

    bms.ic_data.current = -1.0F;
    bms_temperature_update(&bms, true, 2000U);
    zassert_equal(-EBUSY, bms_clear_thermal_shutdown(&bms));
}

ZTEST(state_machine, test_thermal_recovery_requires_fresh_samples)
{
    init_conf();
    bms.latched_error_flags = BMS_ERR_FET_OVERTEMP;
    bms.ic_data.mosfet_temp = 79.0F;
    bms.ic_data.shunt_temp = 79.0F;
    bms.ic_data.current = 0.5F;

    bms_temperature_update(&bms, false, 0U);

    zassert_equal(-EBUSY, bms_clear_thermal_shutdown(&bms));
}

static void prepare_eligible_thermal_recovery(void)
{
    init_conf();
    bms.latched_error_flags = BMS_ERR_FET_OVERTEMP;
    bms.ic_data.mosfet_temp = 79.0F;
    bms.ic_data.shunt_temp = 79.0F;
    bms.ic_data.current = 0.5F;
}

ZTEST(state_machine, test_thermal_recovery_first_sample_does_not_credit_absolute_now)
{
    prepare_eligible_thermal_recovery();

    bms_temperature_update(&bms, true, 100000U);
    zassert_equal(0U, bms.thermal_recovery_ms);

    bms_temperature_update(&bms, true, 101000U);
    zassert_equal(1000U, bms.thermal_recovery_ms);
}

ZTEST(state_machine, test_thermal_recovery_catch_up_iterations_do_not_manufacture_time)
{
    prepare_eligible_thermal_recovery();

    bms_temperature_update(&bms, true, 1000U);
    bms_temperature_update(&bms, true, 31000U);
    for (int i = 0; i < 30; i++) {
        bms_temperature_update(&bms, true, 31000U);
    }

    zassert_equal(0U, bms.thermal_recovery_ms);
    zassert_equal(-EBUSY, bms_clear_thermal_shutdown(&bms));
}

ZTEST(state_machine, test_thermal_recovery_excessive_fresh_gap_restarts_interval)
{
    prepare_eligible_thermal_recovery();

    bms_temperature_update(&bms, true, 0U);
    bms_temperature_update(&bms, true, 1000U);
    zassert_equal(1000U, bms.thermal_recovery_ms);

    bms_temperature_update(&bms, true, 2001U);
    zassert_equal(0U, bms.thermal_recovery_ms);
}

ZTEST(state_machine, test_thermal_recovery_stale_sample_restarts_interval)
{
    prepare_eligible_thermal_recovery();

    bms_temperature_update(&bms, true, 0U);
    bms_temperature_update(&bms, true, 1000U);
    zassert_equal(1000U, bms.thermal_recovery_ms);

    bms_temperature_update(&bms, false, 1500U);
    bms_temperature_update(&bms, true, 2000U);
    zassert_equal(0U, bms.thermal_recovery_ms);
}

ZTEST(state_machine, test_thermal_recovery_monotonic_time_handles_uint32_wrap)
{
    prepare_eligible_thermal_recovery();

    bms_temperature_update(&bms, true, UINT32_MAX - 500U);
    bms_temperature_update(&bms, true, 499U);

    zassert_equal(1000U, bms.thermal_recovery_ms);
}

static void prepare_completed_thermal_recovery(void)
{
    init_conf();
    bms.latched_error_flags =
        BMS_ERR_FET_OVERTEMP | BMS_ERR_TEMP_SENSOR_FAILURE;
    bms.ic_data.mosfet_temp = 79.0F;
    bms.ic_data.shunt_temp = 79.0F;
    bms.ic_data.current = 0.5F;

    for (uint32_t now_ms = 0U; now_ms <= 30000U; now_ms += 1000U) {
        bms_temperature_update(&bms, true, now_ms);
    }
    zassert_equal(30000U, bms.thermal_recovery_ms);
}

ZTEST(state_machine, test_clear_rechecks_current_temperature)
{
    prepare_completed_thermal_recovery();
    bms.ic_data.mosfet_temp = 80.0F;

    zassert_equal(-EBUSY, bms_clear_thermal_shutdown(&bms));
    zassert_equal(0U, bms.thermal_recovery_ms);
    zassert_true(bms.latched_error_flags & BMS_ERR_FET_OVERTEMP);
    zassert_true(bms.latched_error_flags & BMS_ERR_TEMP_SENSOR_FAILURE);
}

ZTEST(state_machine, test_clear_rechecks_positive_current)
{
    prepare_completed_thermal_recovery();
    bms.ic_data.current = 1.0F;

    zassert_equal(-EBUSY, bms_clear_thermal_shutdown(&bms));
    zassert_equal(0U, bms.thermal_recovery_ms);
    zassert_true(bms.latched_error_flags & BMS_ERR_FET_OVERTEMP);
    zassert_true(bms.latched_error_flags & BMS_ERR_TEMP_SENSOR_FAILURE);
}

ZTEST(state_machine, test_clear_rechecks_negative_current)
{
    prepare_completed_thermal_recovery();
    bms.ic_data.current = -1.0F;

    zassert_equal(-EBUSY, bms_clear_thermal_shutdown(&bms));
    zassert_equal(0U, bms.thermal_recovery_ms);
    zassert_true(bms.latched_error_flags & BMS_ERR_FET_OVERTEMP);
    zassert_true(bms.latched_error_flags & BMS_ERR_TEMP_SENSOR_FAILURE);
}

ZTEST(state_machine, test_clear_rechecks_temperature_freshness)
{
    prepare_completed_thermal_recovery();
    bms.temperatures_fresh = false;

    zassert_equal(-EBUSY, bms_clear_thermal_shutdown(&bms));
    zassert_equal(0U, bms.thermal_recovery_ms);
    zassert_true(bms.latched_error_flags & BMS_ERR_FET_OVERTEMP);
    zassert_true(bms.latched_error_flags & BMS_ERR_TEMP_SENSOR_FAILURE);
}

ZTEST(state_machine, test_successful_clear_requires_new_recovery_for_relatched_fault)
{
    prepare_completed_thermal_recovery();

    zassert_equal(0, bms_clear_thermal_shutdown(&bms));
    bms.latched_error_flags = BMS_ERR_FET_OVERTEMP;
    bms_temperature_update(&bms, true, 31000U);

    zassert_equal(0U, bms.thermal_recovery_ms);
    zassert_equal(-EBUSY, bms_clear_thermal_shutdown(&bms));
}

ZTEST(state_machine, test_rejected_clear_restarts_recovery_after_conditions_return)
{
    prepare_completed_thermal_recovery();
    bms.ic_data.current = 2.0F;

    zassert_equal(-EBUSY, bms_clear_thermal_shutdown(&bms));
    bms.ic_data.current = 0.0F;
    bms_temperature_update(&bms, true, 31000U);

    zassert_equal(0U, bms.thermal_recovery_ms);
    zassert_equal(-EBUSY, bms_clear_thermal_shutdown(&bms));
}

ZTEST(state_machine, test_board_ntc_invalid_is_fatal)
{
    init_conf();
    bms_temperature_update(&bms, true, 500U);
    zassert_true(bms.board_temperatures_qualified);

    bms.ic_data.mosfet_temp = NAN;

    bms_temperature_update(&bms, true, 1000U);

    zassert_true(bms_effective_error_flags(&bms) & BMS_ERR_TEMP_SENSOR_FAILURE);
    zassert_false(bms_chg_allowed(&bms));
    zassert_false(bms_dis_allowed(&bms));
}

ZTEST(state_machine, test_startup_board_ntc_waits_for_first_valid_sample)
{
    init_conf();
    bms.full = true;
    bms.ic_data.mosfet_temp = -273.15F;
    bms.ic_data.shunt_temp = -273.15F;

    zassert_equal(-EAGAIN, bms_process_measurement_cycle(&bms, 0, 1000U));
    zassert_equal(BMS_STATE_OFF, bms.state);
    zassert_false(bms.board_temperatures_qualified);
    zassert_true(bms.board_temperature_qualification_tracking);
    zassert_false(bms.latched_error_flags & BMS_ERR_TEMP_SENSOR_FAILURE);

    bms.ic_data.mosfet_temp = 25.0F;
    bms.ic_data.shunt_temp = 26.0F;
    zassert_ok(bms_process_measurement_cycle(&bms, 0, 1500U));
    zassert_true(bms.board_temperatures_qualified);
    zassert_false(bms.board_temperature_qualification_tracking);
    zassert_equal(BMS_STATE_DIS, bms.state);
    zassert_false(bms.latched_error_flags & BMS_ERR_TEMP_SENSOR_FAILURE);
}

ZTEST(state_machine, test_startup_board_ntc_timeout_latches_failure)
{
    init_conf();
    bms.ic_data.mosfet_temp = -273.15F;
    bms.ic_data.shunt_temp = -273.15F;

    zassert_equal(-EAGAIN, bms_process_measurement_cycle(&bms, 0, 1000U));
    zassert_equal(-EAGAIN, bms_process_measurement_cycle(&bms, 0, 5999U));
    zassert_false(bms.latched_error_flags & BMS_ERR_TEMP_SENSOR_FAILURE);

    zassert_equal(-EAGAIN, bms_process_measurement_cycle(&bms, 0, 6000U));
    zassert_equal(BMS_STATE_OFF, bms.state);
    zassert_false(bms.board_temperatures_qualified);
    zassert_true(bms.latched_error_flags & BMS_ERR_TEMP_SENSOR_FAILURE);
}

ZTEST(state_machine, test_external_ntc_overtemp_is_warning_only)
{
    init_conf();
    bms.ic_data.used_thermistors = 1U;

    for (uint32_t now_ms = 0U; now_ms <= 5000U; now_ms += 1000U) {
        bms_temperature_update(&bms, true, now_ms);
    }
    bms.ic_data.cell_temps[0] = 50.0F;
    for (uint32_t now_ms = 6000U; now_ms <= 9000U; now_ms += 1000U) {
        bms_temperature_update(&bms, true, now_ms);
    }

    zassert_not_equal(0U, bms.warning_flags);
    zassert_equal(0U, bms_effective_error_flags(&bms));
    zassert_true(bms_chg_allowed(&bms));
    zassert_true(bms_dis_allowed(&bms));
}

ZTEST(state_machine, test_external_ntc_disconnect_is_warning_only)
{
    init_conf();
    bms.ic_data.used_thermistors = 1U;

    for (uint32_t now_ms = 0U; now_ms <= 5000U; now_ms += 1000U) {
        bms_temperature_update(&bms, true, now_ms);
    }
    bms.ic_data.cell_temps[0] = NAN;
    for (uint32_t now_ms = 6000U; now_ms <= 8000U; now_ms += 1000U) {
        bms_temperature_update(&bms, true, now_ms);
    }

    zassert_not_equal(0U, bms.warning_flags);
    zassert_equal(0U, bms_effective_error_flags(&bms));
    zassert_true(bms_chg_allowed(&bms));
    zassert_true(bms_dis_allowed(&bms));
}

ZTEST(state_machine, test_no_off2dis_if_dis_nok)
{
    init_conf();
    bms.empty = true;
    bms_state_machine(&bms);
    zassert_not_equal(BMS_STATE_DIS, bms.state);

    init_conf();
    bms.ic_data.error_flags |= BMS_ERR_DIS_OVERTEMP;
    bms_state_machine(&bms);
    zassert_not_equal(BMS_STATE_DIS, bms.state);
}

ZTEST(state_machine, test_off2dis_if_dis_ok)
{
    init_conf();
    bms.full = true;
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_DIS, bms.state);
}

ZTEST(state_machine, test_no_off2chg_if_chg_ok)
{
    init_conf();
    bms_state_machine(&bms);
    zassert_not_equal(BMS_STATE_CHG, bms.state);
}

ZTEST(state_machine, test_off2chg_if_chg_ok_and_dis_nok)
{
    init_conf();
    bms.empty = true;
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_CHG, bms.state);

    init_conf();
    bms.ic_data.error_flags |= BMS_ERR_DIS_OVERTEMP;
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_CHG, bms.state);
}

ZTEST(state_machine, test_chg2off_if_chg_nok)
{
    init_conf();
    bms.state = BMS_STATE_CHG;
    bms.full = true;
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_OFF, bms.state);

    init_conf();
    bms.state = BMS_STATE_CHG;
    bms.ic_data.error_flags |= BMS_ERR_CHG_OVERTEMP;
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_OFF, bms.state);
}

ZTEST(state_machine, test_chg2normal_if_dis_ok)
{
    init_conf();
    bms.state = BMS_STATE_CHG;
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_NORMAL, bms.state);
}

ZTEST(state_machine, test_dis2off_if_dis_nok)
{
    init_conf();
    bms.state = BMS_STATE_DIS;
    bms.empty = true;
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_OFF, bms.state);

    init_conf();
    bms.state = BMS_STATE_DIS;
    bms.ic_data.error_flags |= BMS_ERR_DIS_OVERTEMP;
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_OFF, bms.state);
}

ZTEST(state_machine, test_dis2normal_if_chg_ok)
{
    init_conf();
    bms.state = BMS_STATE_DIS;
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_NORMAL, bms.state);
}

ZTEST(state_machine, test_normal2dis_if_chg_nok)
{
    init_conf();
    bms.state = BMS_STATE_NORMAL;
    bms.full = true;
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_DIS, bms.state);

    init_conf();
    bms.state = BMS_STATE_NORMAL;
    bms.ic_data.error_flags |= BMS_ERR_CHG_OVERTEMP;
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_DIS, bms.state);
}

ZTEST(state_machine, test_normal2chg_if_dis_nok)
{
    init_conf();
    bms.state = BMS_STATE_NORMAL;
    bms.empty = true;
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_CHG, bms.state);

    init_conf();
    bms.state = BMS_STATE_NORMAL;
    bms.ic_data.error_flags |= BMS_ERR_DIS_OVERTEMP;
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_CHG, bms.state);
}

/*
ZTEST(state_machine, test_no_normal2balancing_if_nok)
{
    init_conf();
    bms.state = BMS_STATE_NORMAL;
    bms.ic_data.cell_voltages[3] += 0.011;
    bms.ic_data.cell_voltage_max = bms.ic_data.cell_voltages[3];
    bms.ic_data.cell_voltage_min = bms.ic_data.cell_voltages[2];

    // idle time not long enough
    bms.ic_data.no_idle_timestamp = time(NULL) - 5*60 + 1;
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_NORMAL, bms.state);

    // SOC too low
    bms.ic_data.current = bms.ic_conf.bal_idle_current - 0.1;
    bms.ic_data.cell_voltages[3] = bms.ic_conf.bal_cell_voltage_min + 0.1;
    bms.ic_data.cell_voltage_max = bms.ic_data.cell_voltages[3];
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_NORMAL, bms.state);
}

ZTEST(state_machine, test_normal2balancing_if_ok)
{
    init_conf();
    bms.state = BMS_STATE_NORMAL;
    bms.ic_data.no_idle_timestamp = time(NULL) - 5*60 - 1;
    bms.ic_data.cell_voltages[3] += 0.011;
    bms.ic_data.cell_voltage_max = bms.ic_data.cell_voltages[3];
    bms.ic_data.cell_voltage_min = bms.ic_data.cell_voltages[2];
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_BALANCING, bms.state);
}

ZTEST(state_machine, test_normal2balancing_if_ok)
{
    init_conf();
    bms.state = BMS_STATE_BALANCING;
    bms.ic_data.no_idle_timestamp = time(NULL);
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_NORMAL, bms.state);
}

ZTEST(state_machine, test_balancing2normal_if_done)
{
    init_conf();
    bms.state = BMS_STATE_BALANCING;
    bms.ic_data.no_idle_timestamp = time(NULL) - 5*60 - 1;
    bms.ic_data.cell_voltages[3] = 3.309;
    bms.ic_data.cell_voltage_max = bms.ic_data.cell_voltages[3];
    bms.ic_data.cell_voltages[2] = 3.3;
    bms.ic_data.cell_voltage_min = bms.ic_data.cell_voltages[2];
    bms_state_machine(&bms);
    zassert_equal(BMS_STATE_NORMAL, bms.state);
}
*/

ZTEST_SUITE(state_machine, NULL, NULL, NULL, NULL, NULL);
