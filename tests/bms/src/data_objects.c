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

#include "../../../app/src/data_objects.h"

extern struct bms_context bms;
extern struct thingset_data_object obj_0x58;
extern struct thingset_data_object obj_0xC0;
extern struct thingset_data_object obj_0xC1;
extern struct thingset_data_object obj_0xC3;

static struct bms_ic_conf configure_inputs[2];
static int configure_results[2];
static unsigned int configure_call_count;
static unsigned int storage_save_count;
static struct bms_ic_conf ic_effective;

int data_objects_bms_ic_configure(const struct device *dev, struct bms_ic_conf *conf,
                                  uint32_t flags)
{
    unsigned int call = configure_call_count++;
    int ret = configure_results[call];

    zassert_equal(BMS_IC_CONF_TEMP_LIMITS, flags);
    configure_inputs[call] = *conf;

    if (ret < 0) {
        if (call == 0U) {
            ic_effective.fet_ot_limit = conf->fet_ot_limit;
        }
        return ret;
    }

    ic_effective.fet_ot_limit = conf->fet_ot_limit;
    ic_effective.fet_ot_recovery = conf->fet_ot_recovery;
    ic_effective.fet_ot_delay_s = conf->fet_ot_delay_s;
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
    configure_results[0] = BMS_IC_CONF_TEMP_LIMITS;
    configure_results[1] = BMS_IC_CONF_TEMP_LIMITS;
    configure_call_count = 0U;
    storage_save_count = 0U;
    ic_effective = bms.ic_conf;
    zassert_equal(0, data_objects_capture_temperature_config());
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
    configure_results[0] = -EIO;
    configure_results[1] = -ENODEV;

    *obj_0xC3.data.f32 = 110.0F;
    zassert_equal(-ENODEV,
                  data_objects_update_conf(THINGSET_CALLBACK_POST_WRITE, &obj_0xC3));

    zassert_equal(2U, configure_call_count);
    zassert_true(bms.latched_error_flags & BMS_ERR_TEMP_CONFIG_FAILURE);
    zassert_false(bms_chg_allowed(&bms));
    zassert_false(bms_dis_allowed(&bms));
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

ZTEST_SUITE(data_objects, NULL, NULL, NULL, NULL, NULL);
