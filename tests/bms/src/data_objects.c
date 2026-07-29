/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <math.h>
#include <string.h>

#include <zephyr/ztest.h>

#include <bms/bms.h>
#include <zephyr/drivers/emul.h>
#include <thingset/sdk.h>

#include "bq769x2_emul.h"
#include "bq769x2_registers.h"

#include "../../../app/src/data_objects.h"

extern struct bms_context bms;
extern struct thingset_data_object obj_0x58;
extern struct thingset_data_object obj_0xC0;
extern struct thingset_data_object obj_0xC1;
extern struct thingset_data_object obj_0xC3;
extern struct thingset_data_object obj_0x60;
extern struct thingset_data_object obj_0x59;
extern struct thingset_data_object obj_0x5A;
extern struct thingset_data_object obj_0x5B;
extern struct thingset_data_object obj_0x5C;

static const struct emul *bms_ic_emul = EMUL_DT_GET(DT_ALIAS(bms_ic));

static struct bms_ic_conf configure_inputs[2];
static uint32_t configure_flags[2];
static int configure_results[2];
static unsigned int configure_call_count;
static unsigned int storage_save_count;
static struct bms_ic_conf ic_effective;

int data_objects_bms_ic_configure(const struct device *dev, struct bms_ic_conf *conf,
                                  uint32_t flags)
{
    unsigned int call = configure_call_count++;
    int ret = configure_results[call];

    configure_flags[call] = flags;
    configure_inputs[call] = *conf;

    if (ret < 0) {
        if (call == 0U) {
            ic_effective = *conf;
        }
        return ret;
    }

    ic_effective = *conf;
    return ret;
}

void data_objects_storage_save_queued(bool force)
{
    zassert_true(force);
    storage_save_count++;
}

static void prepare_transaction_test(void)
{
    bms_init_runtime(&bms);
    bms_init_config(&bms, CELL_TYPE_NMC, 10.0F);
    bms.temp_monitor.present_mask = BIT(0) | BIT(2);
    bms.temp_monitor.invalid_mask = BIT(1);
    bms.temp_monitor.disconnected_latched_mask = BIT(3);
    bms.temp_monitor.overtemp_mask = BIT(2);
    bms.temp_monitor.valid_ms[0] = 4321U;
    bms.temp_monitor.sample_count[0] = 2U;
    bms.temp_monitor.samples[0][0] = 31.0F;
    bms.temp_monitor.samples[0][1] = 32.0F;

    memset(configure_inputs, 0, sizeof(configure_inputs));
    memset(configure_flags, 0, sizeof(configure_flags));
    configure_results[0] = BMS_IC_CONF_TEMP_LIMITS;
    configure_results[1] = BMS_IC_CONF_TEMP_LIMITS;
    configure_call_count = 0U;
    storage_save_count = 0U;
    ic_effective = bms.ic_conf;
    zassert_equal(0, data_objects_capture_temperature_config());
    zassert_equal(0, data_objects_update_conf(THINGSET_CALLBACK_PRE_WRITE, NULL));
}

static int process_conf_map(const char *request, char *response, size_t response_size)
{
    int response_length = thingset_process_message(&ts, (const uint8_t *)request,
                                                   strlen(request), (uint8_t *)response,
                                                   response_size - 1U);

    zassert_true(response_length > 0);
    response[response_length] = '\0';
    return response_length;
}

ZTEST(data_objects, test_invalid_write_preserves_live_monitor_runtime)
{
    struct bms_temp_monitor monitor_before;
    struct bms_ic_conf ic_before;

    prepare_transaction_test();
    monitor_before = bms.temp_monitor;
    ic_before = ic_effective;

    *obj_0xC1.data.f32 = NAN;
    zassert_within(45.0F, bms.temp_monitor.config.warn_degC, 0.001F);
    zassert_equal(-EINVAL,
                  data_objects_update_conf(THINGSET_CALLBACK_POST_WRITE, &obj_0xC1));

    zassert_mem_equal(&monitor_before, &bms.temp_monitor, sizeof(monitor_before));
    zassert_equal(0U, configure_call_count);
    zassert_equal(0U, storage_save_count);
    zassert_mem_equal(&ic_before, &ic_effective, sizeof(ic_before));
}

ZTEST(data_objects, test_fractional_otf_value_is_rejected_without_false_precision)
{
    struct bms_ic_conf ic_before;

    prepare_transaction_test();
    ic_before = ic_effective;

    *obj_0xC3.data.f32 = 100.9F;
    zassert_within(100.0F, bms.ic_conf.fet_ot_limit, 0.001F);
    zassert_equal(-EINVAL,
                  data_objects_update_conf(THINGSET_CALLBACK_POST_WRITE, &obj_0xC3));
    zassert_within(100.0F, bms.ic_conf.fet_ot_limit, 0.001F);
    zassert_equal(0U, configure_call_count);
    zassert_equal(0U, storage_save_count);
    zassert_mem_equal(&ic_before, &ic_effective, sizeof(ic_before));
}

ZTEST(data_objects, test_ic_failure_reapplies_last_known_good_before_returning)
{
    struct bms_temp_monitor monitor_before;
    struct bms_ic_conf ic_before;

    prepare_transaction_test();
    monitor_before = bms.temp_monitor;
    ic_before = ic_effective;
    configure_results[0] = -EIO;

    *obj_0xC3.data.f32 = 110.0F;
    zassert_equal(-EIO,
                  data_objects_update_conf(THINGSET_CALLBACK_POST_WRITE, &obj_0xC3));

    zassert_mem_equal(&monitor_before, &bms.temp_monitor, sizeof(monitor_before));
    zassert_within(100.0F, bms.ic_conf.fet_ot_limit, 0.001F);
    zassert_equal(2U, configure_call_count);
    zassert_within(110.0F, configure_inputs[0].fet_ot_limit, 0.001F);
    zassert_within(100.0F, configure_inputs[1].fet_ot_limit, 0.001F);
    zassert_mem_equal(&ic_before, &ic_effective, sizeof(ic_before));
    zassert_equal(0U, storage_save_count);
}

ZTEST(data_objects, test_rollback_failure_latches_fail_closed_error)
{
    prepare_transaction_test();
    bms.state = BMS_STATE_NORMAL;
    zassert_ok(bms_ic_set_switches(bms.ic_dev, BMS_SWITCH_CHG | BMS_SWITCH_DIS, true));
    configure_results[0] = -EIO;
    configure_results[1] = -ENODEV;

    *obj_0xC3.data.f32 = 110.0F;
    zassert_equal(-ENODEV,
                  data_objects_update_conf(THINGSET_CALLBACK_POST_WRITE, &obj_0xC3));

    zassert_equal(2U, configure_call_count);
    zassert_true(bms.latched_error_flags & BMS_ERR_TEMP_CONFIG_FAILURE);
    zassert_false(bms_chg_allowed(&bms));
    zassert_false(bms_dis_allowed(&bms));
    zassert_equal(BMS_STATE_SHUTDOWN, bms.state);
    zassert_equal(-EIO, bms.last_fault_errno);
    zassert_equal(0, bms.last_shutdown_errno);
    zassert_equal(0U, storage_save_count);
}

ZTEST(data_objects, test_success_commits_ic_effective_tuple_and_schedules_nvm_save)
{
    prepare_transaction_test();

    *obj_0xC3.data.f32 = 110.0F;
    zassert_equal(0,
                  data_objects_update_conf(THINGSET_CALLBACK_POST_WRITE, &obj_0xC3));

    zassert_equal(1U, configure_call_count);
    zassert_within(ic_effective.fet_ot_limit, bms.ic_conf.fet_ot_limit, 0.001F);
    zassert_within(ic_effective.fet_ot_recovery, bms.ic_conf.fet_ot_recovery, 0.001F);
    zassert_equal(ic_effective.fet_ot_delay_s, bms.ic_conf.fet_ot_delay_s);
    zassert_equal(1U, storage_save_count);
}

ZTEST(data_objects, test_legacy_nvm_staging_preserves_existing_temperature_settings)
{
    prepare_transaction_test();
    bms.nominal_capacity_Ah = 12.0F;
    *obj_0xC0.data.u16 = 0U;
    *obj_0x58.data.f32 = 52.0F;

    zassert_equal(0, data_objects_migrate_temperature_config());

    zassert_within(52.0F, bms.ic_conf.dis_ot_limit, 0.001F);
    zassert_within(100.0F, bms.ic_conf.fet_ot_limit, 0.001F);
    zassert_within(12.0F, bms.nominal_capacity_Ah, 0.001F);
    zassert_equal(BMS_TEMP_CONFIG_VERSION, *obj_0xC0.data.u16);
    zassert_equal(1U, storage_save_count);
}

ZTEST(data_objects, test_parser_rejects_fractional_otf_in_mixed_map_regardless_of_order)
{
    static const char *const requests[] = {
        "=Conf {\"sFetOTLimit_degC\":100.9,\"sCellOvervoltage_V\":4.1}",
        "=Conf {\"sCellOvervoltage_V\":4.1,\"sFetOTLimit_degC\":100.9}",
    };

    for (size_t i = 0U; i < ARRAY_SIZE(requests); i++) {
        struct bms_temp_monitor monitor_before;
        struct bms_ic_conf ic_before;
        char response[32];

        prepare_transaction_test();
        monitor_before = bms.temp_monitor;
        ic_before = ic_effective;

        process_conf_map(requests[i], response, sizeof(response));

        zassert_not_equal(0, strcmp(":84", response));
        zassert_mem_equal(&monitor_before, &bms.temp_monitor, sizeof(monitor_before));
        zassert_within(4.25F, bms.ic_conf.cell_ov_limit, 0.001F);
        zassert_within(100.0F, bms.ic_conf.fet_ot_limit, 0.001F);
        zassert_within(100.0F, *obj_0xC3.data.f32, 0.001F);
        zassert_equal(0U, configure_call_count);
        zassert_equal(0U, storage_save_count);
        zassert_mem_equal(&ic_before, &ic_effective, sizeof(ic_before));
    }
}

ZTEST(data_objects, test_parser_rejects_invalid_legacy_temperature_tuple_without_side_effects)
{
    static const char *const requests[] = {
        "=Conf {\"sDisMaxTemp_degC\":nan}",
        "=Conf {\"sDisMinTemp_degC\":inf}",
        "=Conf {\"sChgMaxTemp_degC\":-inf}",
        "=Conf {\"sDisMaxTemp_degC\":121.0}",
        "=Conf {\"sDisMinTemp_degC\":-41.0}",
        "=Conf {\"sChgMaxTemp_degC\":-0.1}",
        "=Conf {\"sChgMinTemp_degC\":101.0}",
        "=Conf {\"sTempLimitHysteresis_degC\":0.0}",
        "=Conf {\"sTempLimitHysteresis_degC\":21.0}",
        "=Conf {\"sDisMaxTemp_degC\":19.0,\"sDisMinTemp_degC\":0.0}",
        "=Conf {\"sChgMaxTemp_degC\":19.0,\"sChgMinTemp_degC\":0.0}",
    };

    for (size_t i = 0U; i < ARRAY_SIZE(requests); i++) {
        struct bms_temp_monitor monitor_before;
        struct bms_ic_conf ic_before;
        char response[32];

        prepare_transaction_test();
        monitor_before = bms.temp_monitor;
        ic_before = ic_effective;

        process_conf_map(requests[i], response, sizeof(response));

        zassert_not_equal(0, strcmp(":84", response), "case %u accepted", i);
        zassert_mem_equal(&monitor_before, &bms.temp_monitor, sizeof(monitor_before));
        zassert_mem_equal(&ic_before, &bms.ic_conf, sizeof(ic_before));
        zassert_mem_equal(&ic_before, &ic_effective, sizeof(ic_before));
        zassert_equal(0U, configure_call_count, "case %u wrote IC", i);
        zassert_equal(0U, storage_save_count, "case %u queued NVM", i);
    }
}

ZTEST(data_objects, test_migration_rejects_corrupt_legacy_temperature_without_commit)
{
    static const struct {
        uint8_t object_index;
        float value;
    } cases[] = {
        {0U, NAN},
        {1U, INFINITY},
        {2U, -INFINITY},
        {3U, 101.0F},
        {4U, 0.0F},
    };

    for (size_t i = 0U; i < ARRAY_SIZE(cases); i++) {
        struct bms_ic_conf before;
        float *fields[] = {
            obj_0x58.data.f32,
            obj_0x59.data.f32,
            obj_0x5A.data.f32,
            obj_0x5B.data.f32,
            obj_0x5C.data.f32,
        };

        prepare_transaction_test();
        before = bms.ic_conf;
        *obj_0xC0.data.u16 = 0U;
        *fields[cases[i].object_index] = cases[i].value;

        zassert_equal(-EINVAL, data_objects_migrate_temperature_config(),
                      "case %u migrated corrupt data", i);
        zassert_mem_equal(&before, &bms.ic_conf, sizeof(before));
        zassert_mem_equal(&before, &ic_effective, sizeof(before));
        zassert_equal(0U, configure_call_count, "case %u wrote IC", i);
        zassert_equal(0U, storage_save_count, "case %u queued NVM", i);
    }
}

ZTEST(data_objects, test_migration_rejects_invalid_legacy_temperature_relationships)
{
    static const bool discharge_case[] = {true, false};

    for (size_t i = 0U; i < ARRAY_SIZE(discharge_case); i++) {
        struct bms_ic_conf before;

        prepare_transaction_test();
        before = bms.ic_conf;
        *obj_0xC0.data.u16 = 0U;
        if (discharge_case[i]) {
            *obj_0x58.data.f32 = 19.0F;
            *obj_0x59.data.f32 = 0.0F;
        }
        else {
            *obj_0x5A.data.f32 = 19.0F;
            *obj_0x5B.data.f32 = 0.0F;
        }

        zassert_equal(-EINVAL, data_objects_migrate_temperature_config());
        zassert_mem_equal(&before, &bms.ic_conf, sizeof(before));
        zassert_mem_equal(&before, &ic_effective, sizeof(before));
        zassert_equal(0U, configure_call_count);
        zassert_equal(0U, storage_save_count);
    }
}

ZTEST(data_objects, test_parser_commits_legal_mixed_map_regardless_of_order)
{
    static const char *const requests[] = {
        "=Conf {\"sFetOTLimit_degC\":110.0,\"sCellOvervoltage_V\":4.1}",
        "=Conf {\"sCellOvervoltage_V\":4.1,\"sFetOTLimit_degC\":110.0}",
    };

    for (size_t i = 0U; i < ARRAY_SIZE(requests); i++) {
        char response[32];

        prepare_transaction_test();
        configure_results[0] = BMS_IC_CONF_ALL;

        process_conf_map(requests[i], response, sizeof(response));

        zassert_equal(0, strcmp(":84", response));
        zassert_equal(1U, configure_call_count);
        zassert_equal(BMS_IC_CONF_ALL, configure_flags[0]);
        zassert_within(4.1F, configure_inputs[0].cell_ov_limit, 0.001F);
        zassert_within(110.0F, configure_inputs[0].fet_ot_limit, 0.001F);
        zassert_within(4.1F, bms.ic_conf.cell_ov_limit, 0.001F);
        zassert_within(110.0F, bms.ic_conf.fet_ot_limit, 0.001F);
        zassert_within(110.0F, *obj_0xC3.data.f32, 0.001F);
        zassert_within(4.1F, ic_effective.cell_ov_limit, 0.001F);
        zassert_within(110.0F, ic_effective.fet_ot_limit, 0.001F);
        zassert_equal(1U, storage_save_count);
    }
}

ZTEST(data_objects, test_parser_mixed_map_ic_failure_rolls_back_full_config)
{
    struct bms_temp_monitor monitor_before;
    struct bms_ic_conf ic_before;
    char response[32];

    prepare_transaction_test();
    monitor_before = bms.temp_monitor;
    ic_before = ic_effective;
    configure_results[0] = -EIO;
    configure_results[1] = BMS_IC_CONF_ALL;

    process_conf_map(
        "=Conf {\"sFetOTLimit_degC\":110.0,\"sCellOvervoltage_V\":4.1}",
        response, sizeof(response));

    zassert_not_equal(0, strcmp(":84", response));
    zassert_equal(2U, configure_call_count);
    zassert_equal(BMS_IC_CONF_ALL, configure_flags[0]);
    zassert_equal(BMS_IC_CONF_ALL, configure_flags[1]);
    zassert_within(4.1F, configure_inputs[0].cell_ov_limit, 0.001F);
    zassert_within(110.0F, configure_inputs[0].fet_ot_limit, 0.001F);
    zassert_within(4.25F, configure_inputs[1].cell_ov_limit, 0.001F);
    zassert_within(100.0F, configure_inputs[1].fet_ot_limit, 0.001F);
    zassert_mem_equal(&monitor_before, &bms.temp_monitor, sizeof(monitor_before));
    zassert_within(4.25F, bms.ic_conf.cell_ov_limit, 0.001F);
    zassert_within(100.0F, bms.ic_conf.fet_ot_limit, 0.001F);
    zassert_within(100.0F, *obj_0xC3.data.f32, 0.001F);
    zassert_mem_equal(&ic_before, &ic_effective, sizeof(ic_before));
    zassert_equal(0U, storage_save_count);
}

ZTEST(data_objects, test_parser_mixed_map_rollback_failure_latches_fail_closed)
{
    char response[32];

    prepare_transaction_test();
    bms.state = BMS_STATE_NORMAL;
    zassert_ok(bms_ic_set_switches(bms.ic_dev, BMS_SWITCH_CHG | BMS_SWITCH_DIS, true));
    configure_results[0] = -EIO;
    configure_results[1] = -ENODEV;

    process_conf_map(
        "=Conf {\"sCellOvervoltage_V\":4.1,\"sFetOTLimit_degC\":110.0}",
        response, sizeof(response));

    zassert_not_equal(0, strcmp(":84", response));
    zassert_equal(2U, configure_call_count);
    zassert_equal(BMS_IC_CONF_ALL, configure_flags[0]);
    zassert_equal(BMS_IC_CONF_ALL, configure_flags[1]);
    zassert_true(bms.latched_error_flags & BMS_ERR_TEMP_CONFIG_FAILURE);
    zassert_false(bms_chg_allowed(&bms));
    zassert_false(bms_dis_allowed(&bms));
    zassert_equal(BMS_STATE_SHUTDOWN, bms.state);
    zassert_equal(-EIO, bms.last_fault_errno);
    zassert_equal(0, bms.last_shutdown_errno);
    zassert_equal(0U, storage_save_count);
}

ZTEST(data_objects, test_cell_temperature_protocol_uses_runtime_thermistor_count)
{
    char response[96];

    prepare_transaction_test();
    bms.ic_data.used_thermistors = 2U;
    bms.ic_data.cell_temps[0] = 11.0F;
    bms.ic_data.cell_temps[1] = 22.0F;
    bms.ic_data.cell_temps[2] = 33.0F;
    bms.ic_data.cell_temps[3] = 44.0F;
    bms.ic_data.cell_temps[4] = 55.0F;

    process_conf_map("?Meas [\"rCellTemps_degC\"]", response, sizeof(response));
    zassert_equal(0, strcmp(":85 [[11.0,22.0]]", response));

    bms.ic_data.used_thermistors = 5U;
    process_conf_map("?Meas [\"rCellTemps_degC\"]", response, sizeof(response));
    zassert_equal(0, strcmp(":85 [[11.0,22.0,33.0,44.0,55.0]]", response));
}

ZTEST(data_objects, test_clear_command_reports_accepted_pending_and_rejected_completion)
{
    char response[160];

    prepare_transaction_test();
    bms.latched_error_flags = BMS_ERR_FET_OVERTEMP;
    bms.temperatures_fresh = false;

    process_conf_map("!Input/xClearThermalShutdown", response, sizeof(response));
    zassert_equal(0, strcmp(":84 1", response));

    process_conf_map(
        "?Meas [\"rThermalClearRequestId\",\"rThermalClearPending\","
        "\"rThermalClearCompletedId\",\"rThermalClearResult\","
        "\"rThermalClearRejection\"]",
        response, sizeof(response));
    zassert_equal(0, strcmp(":85 [1,true,0,-115,0]", response),
                  "unexpected status response: %s", response);

    bms_temperature_update(&bms, false, 0U);

    process_conf_map(
        "?Meas [\"rThermalClearRequestId\",\"rThermalClearPending\","
        "\"rThermalClearCompletedId\",\"rThermalClearResult\","
        "\"rThermalClearRejection\"]",
        response, sizeof(response));
    zassert_equal(0, strcmp(":85 [1,false,1,-16,-16]", response));
    zassert_true(bms.latched_error_flags & BMS_ERR_FET_OVERTEMP);
}

ZTEST(data_objects, test_duplicate_clear_command_reports_submission_rejection)
{
    char response[160];

    prepare_transaction_test();

    process_conf_map("!Input/xClearThermalShutdown", response, sizeof(response));
    zassert_equal(0, strcmp(":84 1", response));
    process_conf_map("!Input/xClearThermalShutdown", response, sizeof(response));
    zassert_equal(0, strcmp(":84 -16", response));

    process_conf_map(
        "?Meas [\"rThermalClearRequestId\",\"rThermalClearPending\","
        "\"rThermalClearCompletedId\",\"rThermalClearResult\","
        "\"rThermalClearRejection\"]",
        response, sizeof(response));
    zassert_equal(0, strcmp(":85 [1,true,0,-115,-16]", response),
                  "unexpected status response: %s", response);
}

ZTEST(data_objects, test_shutdown_command_reports_checked_execution_success)
{
    char response[160];

    prepare_transaction_test();
    bms.state = BMS_STATE_NORMAL;
    zassert_ok(bms_ic_set_switches(bms.ic_dev, BMS_SWITCH_CHG | BMS_SWITCH_DIS, true));

    process_conf_map("!Device/xShutdown", response, sizeof(response));
    zassert_equal(0, strcmp(":84 1", response));
    zassert_false(bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL)
                  & BIT(0));
    zassert_false(bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL)
                  & BIT(2));

    process_conf_map(
        "?Meas [\"rShutdownRequestId\",\"rShutdownPending\","
        "\"rShutdownCompletedId\",\"rShutdownResult\",\"rShutdownRejection\"]",
        response, sizeof(response));
    zassert_equal(0, strcmp(":85 [1,true,0,-115,0]", response),
                  "unexpected status response: %s", response);

    zassert_ok(bms_process_measurement_cycle(&bms, 0, 0U));

    process_conf_map(
        "?Meas [\"rShutdownRequestId\",\"rShutdownPending\","
        "\"rShutdownCompletedId\",\"rShutdownResult\",\"rShutdownRejection\"]",
        response, sizeof(response));
    zassert_equal(0, strcmp(":85 [1,false,1,0,0]", response));
    zassert_equal(BMS_STATE_SHUTDOWN, bms.state);
    zassert_true(bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL)
                 & BIT(0));
    zassert_true(bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL)
                 & BIT(2));
}

ZTEST(data_objects, test_shutdown_command_reports_checked_execution_failure)
{
    int command_response_matches;
    char response[160];

    prepare_transaction_test();
    bms.state = BMS_STATE_NORMAL;
    zassert_ok(bms_ic_set_switches(bms.ic_dev, BMS_SWITCH_CHG | BMS_SWITCH_DIS, true));
    bq769x2_emul_fail_data_mem_writes(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL, 2U);

    process_conf_map("!Device/xShutdown", response, sizeof(response));
    command_response_matches = strcmp(":84 1", response);
    (void)bms_process_measurement_cycle(&bms, 0, 0U);
    bq769x2_emul_fail_data_mem_writes(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL, 0U);

    zassert_equal(0, command_response_matches);
    process_conf_map(
        "?Meas [\"rShutdownRequestId\",\"rShutdownPending\","
        "\"rShutdownCompletedId\",\"rShutdownResult\",\"rShutdownRejection\"]",
        response, sizeof(response));
    zassert_equal(0, strcmp(":85 [1,false,1,-5,0]", response),
                  "unexpected status response: %s", response);
    zassert_equal(BMS_STATE_SHUTDOWN, bms.state);
    zassert_equal(-EIO, bms.last_shutdown_errno);
}

ZTEST(data_objects, test_temperature_protocol_marks_each_reported_value_fresh_or_stale)
{
    char response[192];

    prepare_transaction_test();
    bms.ic_data.used_thermistors = 2U;
    bms.ic_data.cell_temps[0] = 11.0F;
    bms.ic_data.cell_temps[1] = 22.0F;
    bms.temperatures_fresh = false;

    process_conf_map(
        "?Meas [\"rCellTemps_degC\",\"rCellTempsFresh\",\"rICTempFresh\","
        "\"rMOSFETTempFresh\",\"rShuntTempFresh\"]",
        response, sizeof(response));
    zassert_equal(0, strcmp(":85 [[11.0,22.0],[false,false],false,false,false]",
                            response));

    bms.temperatures_fresh = true;
    process_conf_map(
        "?Meas [\"rCellTemps_degC\",\"rCellTempsFresh\",\"rICTempFresh\","
        "\"rMOSFETTempFresh\",\"rShuntTempFresh\"]",
        response, sizeof(response));
    zassert_equal(0, strcmp(":85 [[11.0,22.0],[true,true],true,true,true]",
                            response));
}

ZTEST(data_objects, test_thermal_clear_protocol_reports_readiness_and_elapsed_time)
{
    char response[128];

    prepare_transaction_test();
    bms.latched_error_flags = BMS_ERR_FET_OVERTEMP;
    bms.temperatures_fresh = true;
    bms.ic_data.mosfet_temp = 25.0F;
    bms.ic_data.shunt_temp = 25.0F;
    bms.ic_data.current = 0.0F;
    bms.thermal_recovery_ms = 29999U;

    process_conf_map(
        "?Meas [\"rThermalClearReady\",\"rThermalRecoveryElapsed_ms\","
        "\"rThermalClearBlockReasons\"]",
        response, sizeof(response));
    zassert_equal(0, strcmp(":85 [false,29999,32]", response));

    bms.thermal_recovery_ms = 30000U;
    process_conf_map(
        "?Meas [\"rThermalClearReady\",\"rThermalRecoveryElapsed_ms\","
        "\"rThermalClearBlockReasons\"]",
        response, sizeof(response));
    zassert_equal(0, strcmp(":85 [true,30000,0]", response));
}

ZTEST(data_objects, test_thermal_clear_protocol_explains_rejected_current)
{
    char response[160];

    prepare_transaction_test();
    bms.latched_error_flags = BMS_ERR_FET_OVERTEMP;
    bms.ic_data.mosfet_temp = 25.0F;
    bms.ic_data.shunt_temp = 25.0F;
    bms.ic_data.current = 2.0F;
    bms.thermal_recovery_ms = 30000U;

    process_conf_map("!Input/xClearThermalShutdown", response, sizeof(response));
    zassert_equal(0, strcmp(":84 1", response));
    bms_temperature_update(&bms, true, 0U);

    process_conf_map(
        "?Meas [\"rThermalClearReady\",\"rThermalRecoveryElapsed_ms\","
        "\"rThermalClearBlockReasons\",\"rThermalClearRejectedReasons\","
        "\"rThermalClearResult\",\"rThermalClearRejection\"]",
        response, sizeof(response));
    zassert_equal(0, strcmp(":85 [false,0,48,48,-16,-16]", response));

    bms.ic_data.current = 0.0F;
    process_conf_map(
        "?Meas [\"rThermalClearBlockReasons\",\"rThermalClearRejectedReasons\"]",
        response, sizeof(response));
    zassert_equal(0, strcmp(":85 [32,48]", response));
}

ZTEST(data_objects, test_safety_diagnostics_protocol_reports_checked_errnos)
{
    char response[96];

    prepare_transaction_test();
    bms.last_fault_errno = -EIO;
    bms.last_shutdown_errno = -ENODEV;

    process_conf_map(
        "?Meas [\"rLastFaultErrno\",\"rLastShutdownErrno\"]",
        response, sizeof(response));
    zassert_equal(0, strcmp(":85 [-5,-19]", response));
}

ZTEST_SUITE(data_objects, NULL, NULL, NULL, NULL, NULL);
