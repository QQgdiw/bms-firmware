/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <bms/bms.h>
#include <dt-bindings/bms_ic/bq769x2.h>
#include <zephyr/drivers/emul.h>
#include <zephyr/ztest.h>

#include "bq769x2_emul.h"
#include "bq769x2_registers.h"

#include "bms_setup.h"

#include <math.h>
#include <stdio.h>
#include <time.h>

static const struct emul *bms_ic_emul = EMUL_DT_GET(DT_ALIAS(bms_ic));

extern struct bms_context bms;

ZTEST(bq769x2_functions, test_parallel_fet_precharge_settings)
{
    bms.ic_conf.pchg_start_voltage = 2.8F;
    bms.ic_conf.pchg_stop_voltage = 3.1F;
    bms.ic_conf.cell_ov_limit = 4.2F;
    bms.ic_conf.cell_ov_reset = 4.1F;
    bms.ic_conf.cell_uv_limit = 2.5F;
    bms.ic_conf.cell_uv_reset = 3.1F;
    bms.ic_conf.cell_ov_delay_ms = 2000;
    bms.ic_conf.cell_uv_delay_ms = 2000;
    int err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_VOLTAGE_REGS);
    zassert_equal(BMS_IC_CONF_VOLTAGE_REGS, err, "parallel config err=%d", err);
    zassert_equal(0x1C, bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SET_FET_OPTIONS));
    zassert_equal(0xF0, bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SET_FET_PCHG_START_V));
    zassert_equal(0x0A, bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SET_FET_PCHG_START_V + 1));
    zassert_equal(0x1C, bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SET_FET_PCHG_STOP_V));
    zassert_equal(0x0C, bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SET_FET_PCHG_STOP_V + 1));
}

ZTEST(bq769x2_functions, test_rejects_invalid_precharge_thresholds_before_config_update)
{
    struct {
        float start;
        float stop;
    } invalid[] = {
        {-0.1F, 3.1F},
        {3.2F, 3.1F},
        {3.1F, 32.768F},
        {NAN, 3.1F},
        {3.1F, NAN},
    };

    for (size_t i = 0; i < ARRAY_SIZE(invalid); i++) {
        bms.ic_conf.pchg_start_voltage = invalid[i].start;
        bms.ic_conf.pchg_stop_voltage = invalid[i].stop;
        bq769x2_emul_set_direct_mem(bms_ic_emul, BQ769X2_CMD_BATTERY_STATUS, 0);

        int err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_VOLTAGE_REGS);

        zassert_equal(-EINVAL, err, "case %u returned %d", i, err);
        zassert_equal(0, bq769x2_emul_get_direct_mem(bms_ic_emul,
                                                      BQ769X2_CMD_BATTERY_STATUS),
                      "case %u left CONFIG_UPDATE enabled", i);
    }

    bms.ic_conf.pchg_start_voltage = 2.8F;
    bms.ic_conf.pchg_stop_voltage = 3.1F;
    int err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_VOLTAGE_REGS);
    zassert_equal(BMS_IC_CONF_VOLTAGE_REGS, err, "valid recovery config err=%d", err);
}

static const float shunt_res_mohm = DT_PROP(DT_ALIAS(bms_ic), shunt_resistor_uohm) / 1000.0F;

/*
 * Below tests use actual register numbers (instead of defines from registers.h) in order to
 * double-check the register defines vs. datasheet. Also magic numbers for min/max/default
 * values are obtained from the datasheet
 */

ZTEST(bq769x2_functions, test_apply_dis_scp)
{
    int err;

    // default
    bms.ic_conf.dis_sc_limit = 10.0F / shunt_res_mohm; // reg value 0 = 10 mV
    bms.ic_conf.dis_sc_delay_us = (2 - 1) * 15;        // 15 us (reg value 1 = no delay)
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_CURRENT_LIMITS);
    zassert_equal(BMS_IC_CONF_CURRENT_LIMITS, err);
    zassert_equal(10.0F / shunt_res_mohm, bms.ic_conf.dis_sc_limit);
    zassert_equal((2 - 1) * 15, bms.ic_conf.dis_sc_delay_us);
    zassert_equal(0, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9286));
    zassert_equal(2, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9287));

    // min
    bms.ic_conf.dis_sc_delay_us = (1 - 1) * 15; // 15 us (reg value 1 = no delay)
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_CURRENT_LIMITS);
    zassert_equal(BMS_IC_CONF_CURRENT_LIMITS, err);
    zassert_equal((1 - 1) * 15, bms.ic_conf.dis_sc_delay_us);
    zassert_equal(1, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9287));

    // too little
    bms.ic_conf.dis_sc_limit = 5.0F / shunt_res_mohm;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_CURRENT_LIMITS);
    zassert_equal(BMS_IC_CONF_CURRENT_LIMITS, err);
    zassert_equal(10.0F / shunt_res_mohm, bms.ic_conf.dis_sc_limit);
    zassert_equal(0, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9286));

    // max
    bms.ic_conf.dis_sc_limit = 500.0F / shunt_res_mohm; // reg value 015 = 500 mV
    bms.ic_conf.dis_sc_delay_us = (31 - 1) * 15;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_CURRENT_LIMITS);
    zassert_equal(BMS_IC_CONF_CURRENT_LIMITS, err);
    zassert_equal(500.0F / shunt_res_mohm, bms.ic_conf.dis_sc_limit);
    zassert_equal((31 - 1) * 15, bms.ic_conf.dis_sc_delay_us);
    zassert_equal(15, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9286));
    zassert_equal(31, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9287));

    // too much
    bms.ic_conf.dis_sc_limit = 600.0F / shunt_res_mohm;
    bms.ic_conf.dis_sc_delay_us = (32 - 1) * 15;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_CURRENT_LIMITS);
    zassert_equal(BMS_IC_CONF_CURRENT_LIMITS, err);
    zassert_equal(500.0F / shunt_res_mohm, bms.ic_conf.dis_sc_limit);
    zassert_equal((31 - 1) * 15, bms.ic_conf.dis_sc_delay_us);
    zassert_equal(15, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9286));
    zassert_equal(31, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9287));
}

ZTEST(bq769x2_functions, test_apply_chg_ocp)
{
    int err;

    // clear protection enable flag
    bq769x2_emul_set_data_mem(bms_ic_emul, 0x9261,
                              bq769x2_emul_get_data_mem(bms_ic_emul, 0x9261) & ~(1U << 4));

    // default
    bms.ic_conf.chg_oc_limit = 2 * 2.0F / shunt_res_mohm;
    bms.ic_conf.chg_oc_delay_ms = lroundf(6.6F + 4 * 3.3F); // 6.6 ms offset
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_CURRENT_LIMITS);
    zassert_equal(BMS_IC_CONF_CURRENT_LIMITS, err);
    zassert_equal(4.0F / shunt_res_mohm, bms.ic_conf.chg_oc_limit);
    zassert_equal(lroundf(6.6F + 4 * 3.3F), bms.ic_conf.chg_oc_delay_ms);
    zassert_equal(2, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9280));
    zassert_equal(4, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9281));

    // min
    bms.ic_conf.chg_oc_delay_ms = 6.6F + 1 * 3.3F;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_CURRENT_LIMITS);
    zassert_equal(BMS_IC_CONF_CURRENT_LIMITS, err);
    zassert_equal(10, bms.ic_conf.chg_oc_delay_ms);
    zassert_equal(1, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9281));

    // too little
    bms.ic_conf.chg_oc_limit = 1 * 2.0F / shunt_res_mohm;
    bms.ic_conf.chg_oc_delay_ms = 3.3F;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_CURRENT_LIMITS);
    zassert_equal(BMS_IC_CONF_CURRENT_LIMITS, err);
    zassert_equal(4.0F / shunt_res_mohm, bms.ic_conf.chg_oc_limit);
    zassert_equal(10.0F, bms.ic_conf.chg_oc_delay_ms);
    zassert_equal(2, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9280));
    zassert_equal(1, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9281));

    // max
    bms.ic_conf.chg_oc_limit = 62 * 2.0F / shunt_res_mohm;
    bms.ic_conf.chg_oc_delay_ms = 6.6F + 127 * 3.3F;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_CURRENT_LIMITS);
    zassert_equal(BMS_IC_CONF_CURRENT_LIMITS, err);
    zassert_equal(62 * 2.0F / shunt_res_mohm, bms.ic_conf.chg_oc_limit);
    zassert_equal(lroundf(6.6F + 127 * 3.3F), bms.ic_conf.chg_oc_delay_ms);
    zassert_equal(62, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9280));
    zassert_equal(127, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9281));

    // too much
    bms.ic_conf.chg_oc_limit = 100 * 2.0F / shunt_res_mohm;
    bms.ic_conf.chg_oc_delay_ms = 6.6F + 150 * 3.3F;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_CURRENT_LIMITS);
    zassert_equal(BMS_IC_CONF_CURRENT_LIMITS, err);
    zassert_equal(62 * 2.0F / shunt_res_mohm, bms.ic_conf.chg_oc_limit);
    zassert_equal(lroundf(6.6F + 127 * 3.3F), bms.ic_conf.chg_oc_delay_ms);
    zassert_equal(62, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9280));
    zassert_equal(127, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9281));

    // check if the protection was enabled
    zassert_true(bq769x2_emul_get_data_mem(bms_ic_emul, 0x9261) & (1U << 4));
}

ZTEST(bq769x2_functions, test_apply_dis_ocp)
{
    int err;

    // clear protection enable flag
    bq769x2_emul_set_data_mem(bms_ic_emul, 0x9261,
                              bq769x2_emul_get_data_mem(bms_ic_emul, 0x9261) & ~(1U << 5));

    // default
    bms.ic_conf.dis_oc_limit = 4 * 2.0F / shunt_res_mohm;
    bms.ic_conf.dis_oc_delay_ms = 6.6F + 1 * 3.3F; // 6.6 ms offset
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_CURRENT_LIMITS);
    zassert_equal(BMS_IC_CONF_CURRENT_LIMITS, err);
    zassert_equal(8.0F / shunt_res_mohm, bms.ic_conf.dis_oc_limit);
    zassert_equal(10.0F, bms.ic_conf.dis_oc_delay_ms);
    zassert_equal(4, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9282));
    zassert_equal(1, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9283));

    // min
    bms.ic_conf.dis_oc_limit = 2 * 2.0F / shunt_res_mohm;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_CURRENT_LIMITS);
    zassert_equal(BMS_IC_CONF_CURRENT_LIMITS, err);
    zassert_equal(4.0F / shunt_res_mohm, bms.ic_conf.dis_oc_limit);
    zassert_equal(2, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9282));

    // too little
    bms.ic_conf.dis_oc_limit = 1 * 2.0F / shunt_res_mohm;
    bms.ic_conf.dis_oc_delay_ms = 3.3F;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_CURRENT_LIMITS);
    zassert_equal(BMS_IC_CONF_CURRENT_LIMITS, err);
    zassert_equal(4.0F / shunt_res_mohm, bms.ic_conf.dis_oc_limit);
    zassert_equal(10.0F, bms.ic_conf.dis_oc_delay_ms);
    zassert_equal(2, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9282));
    zassert_equal(1, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9283));

    // max
    bms.ic_conf.dis_oc_limit = 100 * 2.0F / shunt_res_mohm;
    bms.ic_conf.dis_oc_delay_ms = 6.6F + 127 * 3.3F;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_CURRENT_LIMITS);
    zassert_equal(BMS_IC_CONF_CURRENT_LIMITS, err);
    zassert_equal(200.0F / shunt_res_mohm, bms.ic_conf.dis_oc_limit);
    zassert_equal(lroundf(6.6F + 127 * 3.3F), bms.ic_conf.dis_oc_delay_ms);
    zassert_equal(100, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9282));
    zassert_equal(127, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9283));

    // too much
    bms.ic_conf.dis_oc_limit = 120 * 2.0F / shunt_res_mohm;
    bms.ic_conf.dis_oc_delay_ms = 6.6F + 150 * 3.3F;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_CURRENT_LIMITS);
    zassert_equal(BMS_IC_CONF_CURRENT_LIMITS, err);
    zassert_equal(200.0F / shunt_res_mohm, bms.ic_conf.dis_oc_limit);
    zassert_equal(lroundf(6.6F + 127 * 3.3F), bms.ic_conf.dis_oc_delay_ms);
    zassert_equal(100, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9282));
    zassert_equal(127, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9283));

    // check if the protection was enabled
    zassert_true(bq769x2_emul_get_data_mem(bms_ic_emul, 0x9261) & (1U << 5));
}

ZTEST(bq769x2_functions, test_apply_cell_uvp)
{
    int err;

    // default
    bms.ic_conf.cell_uv_limit = 50 * 50.6F / 1000.0F;
    bms.ic_conf.cell_uv_reset = 52 * 50.6F / 1000.0F;
    bms.ic_conf.cell_uv_delay_ms = 74 * 3.3F;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_VOLTAGE_LIMITS);
    zassert_equal(BMS_IC_CONF_VOLTAGE_LIMITS, err);
    zassert_equal(50 * 50.6F / 1000.0F, bms.ic_conf.cell_uv_limit);
    zassert_equal(52 * 50.6F / 1000.0F, bms.ic_conf.cell_uv_reset);
    zassert_equal(roundf(74 * 3.3F), bms.ic_conf.cell_uv_delay_ms);
    zassert_equal(50, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9275));
    zassert_equal(74, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9276));
    zassert_equal(0, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9277));
    zassert_equal(2, bq769x2_emul_get_data_mem(bms_ic_emul, 0x927B));

    // min
    bms.ic_conf.cell_uv_limit = 20 * 50.6F / 1000.0F;
    bms.ic_conf.cell_uv_reset = 22 * 50.6F / 1000.0F;
    bms.ic_conf.cell_uv_delay_ms = 1 * 3.3F;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_VOLTAGE_LIMITS);
    zassert_equal(BMS_IC_CONF_VOLTAGE_LIMITS, err);
    zassert_equal(20 * 50.6F / 1000.0F, bms.ic_conf.cell_uv_limit);
    zassert_equal(22 * 50.6F / 1000.0F, bms.ic_conf.cell_uv_reset);
    zassert_equal(roundf(1 * 3.3F), bms.ic_conf.cell_uv_delay_ms);
    zassert_equal(20, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9275));
    zassert_equal(1, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9276));
    zassert_equal(0, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9277));
    zassert_equal(2, bq769x2_emul_get_data_mem(bms_ic_emul, 0x927B));

    // too little
    bms.ic_conf.cell_uv_limit = 19 * 50.6F / 1000.0F;
    bms.ic_conf.cell_uv_reset = 18 * 50.6F / 1000.0F;
    bms.ic_conf.cell_uv_delay_ms = 0.0F;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_VOLTAGE_LIMITS);
    zassert_equal(BMS_IC_CONF_VOLTAGE_LIMITS, err);
    zassert_equal(20 * 50.6F / 1000.0F, bms.ic_conf.cell_uv_limit);
    zassert_equal(22 * 50.6F / 1000.0F, bms.ic_conf.cell_uv_reset);
    zassert_equal(roundf(1 * 3.3F), bms.ic_conf.cell_uv_delay_ms);
    zassert_equal(20, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9275));
    zassert_equal(1, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9276));
    zassert_equal(0, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9277));
    zassert_equal(2, bq769x2_emul_get_data_mem(bms_ic_emul, 0x927B));

    // max
    bms.ic_conf.cell_uv_limit = 90 * 50.6F / 1000.0F;
    bms.ic_conf.cell_uv_reset = 110 * 50.6F / 1000.0F;
    bms.ic_conf.cell_uv_delay_ms = 2047 * 3.3F;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_VOLTAGE_LIMITS);
    zassert_equal(BMS_IC_CONF_VOLTAGE_LIMITS, err);
    zassert_equal(90 * 50.6F / 1000.0F, bms.ic_conf.cell_uv_limit);
    zassert_equal(110 * 50.6F / 1000.0F, bms.ic_conf.cell_uv_reset);
    zassert_equal(roundf(2047 * 3.3F), bms.ic_conf.cell_uv_delay_ms);
    zassert_equal(90, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9275));
    zassert_equal(2047U & 0xFF, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9276));
    zassert_equal(2047U >> 8, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9277));
    zassert_equal(20, bq769x2_emul_get_data_mem(bms_ic_emul, 0x927B));

    // too much
    bms.ic_conf.cell_uv_limit = 91 * 50.6F / 1000.0F;
    bms.ic_conf.cell_uv_reset = 112 * 50.6F / 1000.0F;
    bms.ic_conf.cell_uv_delay_ms = 2048 * 3.3F;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_VOLTAGE_LIMITS);
    zassert_equal(BMS_IC_CONF_VOLTAGE_LIMITS, err);
    zassert_equal(90 * 50.6F / 1000.0F, bms.ic_conf.cell_uv_limit);
    zassert_equal(110 * 50.6F / 1000.0F, bms.ic_conf.cell_uv_reset);
    zassert_equal(roundf(2047 * 3.3F), bms.ic_conf.cell_uv_delay_ms);
    zassert_equal(90, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9275));
    zassert_equal(2047U & 0xFF, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9276));
    zassert_equal(2047U >> 8, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9277));
    zassert_equal(20, bq769x2_emul_get_data_mem(bms_ic_emul, 0x927B));
}

ZTEST(bq769x2_functions, test_apply_cell_ovp)
{
    int err;

    // default
    bms.ic_conf.cell_ov_limit = 86 * 50.6F / 1000.0F;
    bms.ic_conf.cell_ov_reset = 84 * 50.6F / 1000.0F;
    bms.ic_conf.cell_ov_delay_ms = 74 * 3.3F;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_VOLTAGE_LIMITS);
    zassert_equal(BMS_IC_CONF_VOLTAGE_LIMITS, err);
    zassert_equal(86 * 50.6F / 1000.0F, bms.ic_conf.cell_ov_limit);
    zassert_equal(84 * 50.6F / 1000.0F, bms.ic_conf.cell_ov_reset);
    zassert_equal(roundf(74 * 3.3F), bms.ic_conf.cell_ov_delay_ms);
    zassert_equal(86, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9278));
    zassert_equal(74, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9279));
    zassert_equal(0, bq769x2_emul_get_data_mem(bms_ic_emul, 0x927A));
    zassert_equal(2, bq769x2_emul_get_data_mem(bms_ic_emul, 0x927C));

    // min
    bms.ic_conf.cell_ov_limit = 20 * 50.6F / 1000.0F;
    bms.ic_conf.cell_ov_reset = 18 * 50.6F / 1000.0F;
    bms.ic_conf.cell_ov_delay_ms = 1 * 3.3F;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_VOLTAGE_LIMITS);
    zassert_equal(BMS_IC_CONF_VOLTAGE_LIMITS, err);
    zassert_equal(20 * 50.6F / 1000.0F, bms.ic_conf.cell_ov_limit);
    zassert_equal(18 * 50.6F / 1000.0F, bms.ic_conf.cell_ov_reset);
    zassert_equal(roundf(1 * 3.3F), bms.ic_conf.cell_ov_delay_ms);
    zassert_equal(20, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9278));
    zassert_equal(1, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9279));
    zassert_equal(0, bq769x2_emul_get_data_mem(bms_ic_emul, 0x927A));
    zassert_equal(2, bq769x2_emul_get_data_mem(bms_ic_emul, 0x927C));

    // too little
    bms.ic_conf.cell_ov_limit = 19 * 50.6F / 1000.0F;
    bms.ic_conf.cell_ov_reset = 20 * 50.6F / 1000.0F;
    bms.ic_conf.cell_ov_delay_ms = 0.0F;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_VOLTAGE_LIMITS);
    zassert_equal(BMS_IC_CONF_VOLTAGE_LIMITS, err);
    zassert_equal(20 * 50.6F / 1000.0F, bms.ic_conf.cell_ov_limit);
    zassert_equal(18 * 50.6F / 1000.0F, bms.ic_conf.cell_ov_reset);
    zassert_equal(roundf(1 * 3.3F), bms.ic_conf.cell_ov_delay_ms);
    zassert_equal(20, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9278));
    zassert_equal(1, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9279));
    zassert_equal(0, bq769x2_emul_get_data_mem(bms_ic_emul, 0x927A));
    zassert_equal(2, bq769x2_emul_get_data_mem(bms_ic_emul, 0x927C));

    // max
    bms.ic_conf.cell_ov_limit = 110 * 50.6F / 1000.0F;
    bms.ic_conf.cell_ov_reset = 90 * 50.6F / 1000.0F;
    bms.ic_conf.cell_ov_delay_ms = 2047 * 3.3F;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_VOLTAGE_LIMITS);
    zassert_equal(BMS_IC_CONF_VOLTAGE_LIMITS, err);
    zassert_equal(110 * 50.6F / 1000.0F, bms.ic_conf.cell_ov_limit);
    zassert_equal(90 * 50.6F / 1000.0F, bms.ic_conf.cell_ov_reset);
    zassert_equal(roundf(2047 * 3.3F), bms.ic_conf.cell_ov_delay_ms);
    zassert_equal(110, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9278));
    zassert_equal(2047U & 0xFF, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9279));
    zassert_equal(2047U >> 8, bq769x2_emul_get_data_mem(bms_ic_emul, 0x927A));
    zassert_equal(20, bq769x2_emul_get_data_mem(bms_ic_emul, 0x927C));

    // too much
    bms.ic_conf.cell_ov_limit = 111 * 50.6F / 1000.0F;
    bms.ic_conf.cell_ov_reset = 112 * 50.6F / 1000.0F;
    bms.ic_conf.cell_ov_delay_ms = 2048 * 3.3F;
    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_VOLTAGE_LIMITS);
    zassert_equal(BMS_IC_CONF_VOLTAGE_LIMITS, err);
    zassert_equal(110 * 50.6F / 1000.0F, bms.ic_conf.cell_ov_limit);
    zassert_equal(108 * 50.6F / 1000.0F, bms.ic_conf.cell_ov_reset);
    zassert_equal(roundf(2047 * 3.3F), bms.ic_conf.cell_ov_delay_ms);
    zassert_equal(110, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9278));
    zassert_equal(2047U & 0xFF, bq769x2_emul_get_data_mem(bms_ic_emul, 0x9279));
    zassert_equal(2047U >> 8, bq769x2_emul_get_data_mem(bms_ic_emul, 0x927A));
    zassert_equal(2, bq769x2_emul_get_data_mem(bms_ic_emul, 0x927C));
}

ZTEST(bq769x2_functions, test_apply_fet_overtemp_protection)
{
    bms.ic_conf.fet_ot_limit = 100.0F;
    bms.ic_conf.fet_ot_recovery = 80.0F;
    bms.ic_conf.fet_ot_delay_s = 2U;

    int ret = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_TEMP_LIMITS);

    zassert_equal(BMS_IC_CONF_TEMP_LIMITS, ret);
    zassert_equal(100, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92A0));
    zassert_equal(2, bq769x2_emul_get_data_mem(bms_ic_emul, 0x92A1));
    zassert_equal(80, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92A2));
    zassert_true(bq769x2_emul_get_data_mem(bms_ic_emul, 0x9262) & BIT(7));
}

ZTEST(bq769x2_functions, test_reject_invalid_fet_overtemp_protection)
{
    bms.ic_conf.fet_ot_limit = 79.0F;
    bms.ic_conf.fet_ot_recovery = 80.0F;
    bms.ic_conf.fet_ot_delay_s = 0U;

    zassert_equal(-EINVAL,
                  bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_TEMP_LIMITS));
}

ZTEST(bq769x2_functions, test_reject_fractional_fet_overtemp_values)
{
    static const struct {
        float limit;
        float recovery;
    } cases[] = {
        {100.5F, 80.0F},
        {100.0F, 80.5F},
        {-100.5F, 80.0F},
    };

    for (size_t i = 0U; i < ARRAY_SIZE(cases); i++) {
        bms.ic_conf.fet_ot_limit = cases[i].limit;
        bms.ic_conf.fet_ot_recovery = cases[i].recovery;
        bms.ic_conf.fet_ot_delay_s = 2U;

        zassert_equal(-EINVAL,
                      bms_ic_configure(bms.ic_dev, &bms.ic_conf,
                                       BMS_IC_CONF_TEMP_LIMITS),
                      "case %u accepted fractional OTF", i);
    }
}

ZTEST(bq769x2_functions, test_reject_nonfinite_legacy_temperature_before_write)
{
    static const float values[] = {NAN, INFINITY, -INFINITY};

    for (size_t field = 0U; field < 5U; field++) {
        for (size_t value = 0U; value < ARRAY_SIZE(values); value++) {
            bms.ic_conf.dis_ot_limit = 60.0F;
            bms.ic_conf.dis_ut_limit = 0.0F;
            bms.ic_conf.chg_ot_limit = 55.0F;
            bms.ic_conf.chg_ut_limit = 0.0F;
            bms.ic_conf.temp_limit_hyst = 5.0F;
            bms.ic_conf.fet_ot_limit = 100.0F;
            bms.ic_conf.fet_ot_recovery = 80.0F;
            bms.ic_conf.fet_ot_delay_s = 2U;

            switch (field) {
                case 0:
                    bms.ic_conf.dis_ot_limit = values[value];
                    break;
                case 1:
                    bms.ic_conf.dis_ut_limit = values[value];
                    break;
                case 2:
                    bms.ic_conf.chg_ot_limit = values[value];
                    break;
                case 3:
                    bms.ic_conf.chg_ut_limit = values[value];
                    break;
                default:
                    bms.ic_conf.temp_limit_hyst = values[value];
                    break;
            }

            bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_PROT_OTC_THRESHOLD,
                                      0x5AU);
            zassert_equal(-EINVAL,
                          bms_ic_configure(bms.ic_dev, &bms.ic_conf,
                                           BMS_IC_CONF_TEMP_LIMITS),
                          "field %u case %u accepted", field, value);
            zassert_equal(0x5AU,
                          bq769x2_emul_get_data_mem(
                              bms_ic_emul, BQ769X2_PROT_OTC_THRESHOLD),
                          "field %u case %u wrote data memory", field, value);
        }
    }
}

ZTEST(bq769x2_functions, test_reject_unsupported_legacy_temperature_before_write)
{
    static const struct {
        float dis_ot;
        float dis_ut;
        float chg_ot;
        float chg_ut;
        float hyst;
    } cases[] = {
        {120.1F, 0.0F, 55.0F, 0.0F, 5.0F},
        {60.0F, -40.1F, 55.0F, 0.0F, 5.0F},
        {60.0F, 0.0F, -0.1F, -40.0F, 5.0F},
        {60.0F, 0.0F, 120.0F, 100.1F, 5.0F},
        {60.0F, 0.0F, 55.0F, 0.0F, 0.9F},
        {60.0F, 0.0F, 55.0F, 0.0F, 20.1F},
        {19.0F, 0.0F, 55.0F, 0.0F, 5.0F},
        {60.0F, 0.0F, 19.0F, 0.0F, 5.0F},
    };

    for (size_t i = 0U; i < ARRAY_SIZE(cases); i++) {
        bms.ic_conf.dis_ot_limit = cases[i].dis_ot;
        bms.ic_conf.dis_ut_limit = cases[i].dis_ut;
        bms.ic_conf.chg_ot_limit = cases[i].chg_ot;
        bms.ic_conf.chg_ut_limit = cases[i].chg_ut;
        bms.ic_conf.temp_limit_hyst = cases[i].hyst;
        bms.ic_conf.fet_ot_limit = 100.0F;
        bms.ic_conf.fet_ot_recovery = 80.0F;
        bms.ic_conf.fet_ot_delay_s = 2U;
        bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_PROT_OTC_THRESHOLD,
                                  0x5AU);

        zassert_equal(-EINVAL,
                      bms_ic_configure(bms.ic_dev, &bms.ic_conf,
                                       BMS_IC_CONF_TEMP_LIMITS),
                      "case %u accepted unsupported tuple", i);
        zassert_equal(0x5AU,
                      bq769x2_emul_get_data_mem(
                          bms_ic_emul, BQ769X2_PROT_OTC_THRESHOLD),
                      "case %u wrote data memory", i);
    }
}

ZTEST(bq769x2_functions, test_multifunction_pin_silent_drops_fail_activation)
{
    static const uint8_t pins[] = {
        BQ769X2_PIN_TS1,
        BQ769X2_PIN_DFETOFF,
        BQ769X2_PIN_DCHG,
    };

    for (size_t i = 0U; i < ARRAY_SIZE(pins); i++) {
        uint16_t address = BQ769X2_SET_CONF_CFETOFF + pins[i];

        bq769x2_emul_set_data_mem(bms_ic_emul, address, 0U);
        bq769x2_emul_drop_next_data_mem_write(bms_ic_emul, address);

        zassert_equal(-EIO, bms_ic_set_mode(bms.ic_dev, BMS_IC_MODE_ACTIVE),
                      "pin %u silent drop was accepted", pins[i]);
        zassert_ok(bms_ic_set_mode(bms.ic_dev, BMS_IC_MODE_ACTIVE),
                   "pin %u recovery activation failed", pins[i]);
    }
}

ZTEST(bq769x2_functions, test_fet_overtemp_readback_mismatch_fails)
{
    bms.ic_conf.fet_ot_limit = 100.0F;
    bms.ic_conf.fet_ot_recovery = 80.0F;
    bms.ic_conf.fet_ot_delay_s = 2U;
    bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_PROT_OTF_THRESHOLD, 0U);
    bq769x2_emul_drop_next_data_mem_write(bms_ic_emul, BQ769X2_PROT_OTF_THRESHOLD);

    zassert_equal(-EIO,
                  bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_TEMP_LIMITS));
}

ZTEST(bq769x2_functions, test_apply_temp_limits)
{
    int err;

    bq769x2_emul_set_data_mem(bms_ic_emul, 0x9262, 0);

    // default
    bms.ic_conf.dis_ot_limit = 60;
    bms.ic_conf.dis_ut_limit = 0;
    bms.ic_conf.chg_ot_limit = 55;
    bms.ic_conf.chg_ut_limit = 0;
    bms.ic_conf.temp_limit_hyst = 5;
    bms.ic_conf.fet_ot_limit = 100.0F;
    bms.ic_conf.fet_ot_recovery = 80.0F;
    bms.ic_conf.fet_ot_delay_s = 2U;

    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_TEMP_LIMITS);
    zassert_equal(BMS_IC_CONF_TEMP_LIMITS, err);

    zassert_equal(5, bms.ic_conf.temp_limit_hyst);

    zassert_equal(60, bms.ic_conf.dis_ot_limit);
    zassert_equal(60, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x929D));
    zassert_equal(55, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x929F));

    zassert_equal(0, bms.ic_conf.dis_ut_limit);
    zassert_equal(0, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92A9));
    zassert_equal(5, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92AB));

    zassert_equal(55, bms.ic_conf.chg_ot_limit);
    zassert_equal(55, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x929A));
    zassert_equal(50, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x929C));

    zassert_equal(0, bms.ic_conf.chg_ut_limit);
    zassert_equal(0, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92A6));
    zassert_equal(5, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92A8));

    // min
    bms.ic_conf.dis_ot_limit = 0;
    bms.ic_conf.dis_ut_limit = -40;
    bms.ic_conf.chg_ot_limit = 0;
    bms.ic_conf.chg_ut_limit = -40;
    bms.ic_conf.temp_limit_hyst = 1;

    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_TEMP_LIMITS);
    zassert_equal(BMS_IC_CONF_TEMP_LIMITS, err);

    zassert_equal(1, bms.ic_conf.temp_limit_hyst);

    zassert_equal(0, bms.ic_conf.dis_ot_limit);
    zassert_equal(0, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x929D));
    zassert_equal(-1, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x929F));

    zassert_equal(-40, bms.ic_conf.dis_ut_limit);
    zassert_equal(-40, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92A9));
    zassert_equal(-39, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92AB));

    zassert_equal(0, bms.ic_conf.chg_ot_limit);
    zassert_equal(0, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x929A));
    zassert_equal(-1, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x929C));

    zassert_equal(-40, bms.ic_conf.chg_ut_limit);
    zassert_equal(-40, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92A6));
    zassert_equal(-39, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92A8));

    // too little
    bms.ic_conf.dis_ot_limit = -50;
    bms.ic_conf.dis_ut_limit = -50;
    bms.ic_conf.chg_ot_limit = -50;
    bms.ic_conf.chg_ut_limit = -50;
    bms.ic_conf.temp_limit_hyst = 0;

    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_TEMP_LIMITS);
    zassert_equal(-EINVAL, err);

    bms.ic_conf.dis_ot_limit = 0;
    bms.ic_conf.dis_ut_limit = -50;
    bms.ic_conf.chg_ot_limit = 0;
    bms.ic_conf.chg_ut_limit = -50;
    bms.ic_conf.temp_limit_hyst = 0;

    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_TEMP_LIMITS);
    zassert_equal(-EINVAL, err);

    // max
    bms.ic_conf.dis_ot_limit = 120;
    bms.ic_conf.dis_ut_limit = 100;
    bms.ic_conf.chg_ot_limit = 120;
    bms.ic_conf.chg_ut_limit = 100;
    bms.ic_conf.temp_limit_hyst = 20;

    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_TEMP_LIMITS);
    zassert_equal(BMS_IC_CONF_TEMP_LIMITS, err);

    zassert_equal(20, bms.ic_conf.temp_limit_hyst);

    zassert_equal(120, bms.ic_conf.dis_ot_limit);
    zassert_equal(120, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x929D));
    zassert_equal(100, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x929F));

    zassert_equal(100, bms.ic_conf.dis_ut_limit);
    zassert_equal(100, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92A9));
    zassert_equal(120, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92AB));

    zassert_equal(120, bms.ic_conf.chg_ot_limit);
    zassert_equal(120, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x929A));
    zassert_equal(100, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x929C));

    zassert_equal(100, bms.ic_conf.chg_ut_limit);
    zassert_equal(100, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92A6));
    zassert_equal(120, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92A8));

    // too much
    bms.ic_conf.dis_ot_limit = 130;
    bms.ic_conf.dis_ut_limit = 100;
    bms.ic_conf.chg_ot_limit = 130;
    bms.ic_conf.chg_ut_limit = 100;
    bms.ic_conf.temp_limit_hyst = 30;

    err = bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_TEMP_LIMITS);
    zassert_equal(-EINVAL, err);

    zassert_equal(120, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x929D));
    zassert_equal(100, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x929F));
    zassert_equal(100, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92A9));
    zassert_equal(120, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92AB));
    zassert_equal(120, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x929A));
    zassert_equal(100, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x929C));
    zassert_equal(100, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92A6));
    zassert_equal(120, (int8_t)bq769x2_emul_get_data_mem(bms_ic_emul, 0x92A8));

    // check if the protection was enabled
    zassert_equal((1U << 0) | (1U << 1) | (1U << 4) | (1U << 5) | BIT(7),
                  bq769x2_emul_get_data_mem(bms_ic_emul, 0x9262));

    bms.ic_conf.dis_ot_limit = 60.0F;
    bms.ic_conf.dis_ut_limit = 0.0F;
    bms.ic_conf.chg_ot_limit = 55.0F;
    bms.ic_conf.chg_ut_limit = 0.0F;
    bms.ic_conf.temp_limit_hyst = 5.0F;
}

ZTEST(bq769x2_functions, test_read_shunt_temp)
{
    /* 25°C = 298.15 K = 2981 in 0.1K units */
    int16_t raw = 2981;
    bq769x2_emul_set_direct_mem(bms_ic_emul, 0x6C, raw & 0xFF);
    bq769x2_emul_set_direct_mem(bms_ic_emul, 0x6D, (raw >> 8) & 0xFF);

    int err = bms_ic_read_data(bms.ic_dev, BMS_IC_DATA_TEMPERATURES);
    zassert_equal(0, err);
    zassert_within(25.0F, bms.ic_data.shunt_temp, 0.1F);
}

ZTEST(bq769x2_functions, test_failed_fet_control_write_does_not_commit_switch_state)
{
    zassert_ok(
        bms_ic_set_switches(bms.ic_dev, BMS_SWITCH_CHG | BMS_SWITCH_DIS, true));
    bq769x2_emul_fail_next_data_mem_write(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL);

    zassert_equal(-EIO, bms_ic_set_switches(bms.ic_dev, BMS_SWITCH_DIS, false));
    zassert_ok(bms_ic_set_switches(bms.ic_dev, BMS_SWITCH_CHG, false));

    uint8_t fet_control =
        bq769x2_emul_get_data_mem(bms_ic_emul, BQ769X2_SUBCMD_FET_CONTROL);
    zassert_false(fet_control & BIT(0));
    zassert_true(fet_control & BIT(2));
}

ZTEST(bq769x2_functions, test_active_retries_transient_device_number_failures)
{
    bq769x2_emul_fail_data_mem_reads(
        bms_ic_emul, BQ769X2_SUBCMD_DEVICE_NUMBER,
        CONFIG_BMS_IC_BQ769X2_ACTIVE_MAX_ATTEMPTS - 1U);

    zassert_ok(bms_ic_set_mode(bms.ic_dev, BMS_IC_MODE_ACTIVE));
    zassert_equal(
        CONFIG_BMS_IC_BQ769X2_ACTIVE_MAX_ATTEMPTS,
        bq769x2_emul_get_data_mem_read_attempts(bms_ic_emul,
                                                BQ769X2_SUBCMD_DEVICE_NUMBER));
}

ZTEST(bq769x2_functions, test_active_device_number_failure_is_bounded)
{
    bq769x2_emul_fail_data_mem_reads(
        bms_ic_emul, BQ769X2_SUBCMD_DEVICE_NUMBER,
        CONFIG_BMS_IC_BQ769X2_ACTIVE_MAX_ATTEMPTS + 1U);

    zassert_equal(-EIO, bms_ic_set_mode(bms.ic_dev, BMS_IC_MODE_ACTIVE));
    zassert_equal(
        CONFIG_BMS_IC_BQ769X2_ACTIVE_MAX_ATTEMPTS,
        bq769x2_emul_get_data_mem_read_attempts(bms_ic_emul,
                                                BQ769X2_SUBCMD_DEVICE_NUMBER));

    bq769x2_emul_fail_data_mem_reads(bms_ic_emul, BQ769X2_SUBCMD_DEVICE_NUMBER, 0U);
}

static void *bq769x2_setup(void)
{
    common_setup_bms_defaults(&bms);

    return NULL;
}

ZTEST_SUITE(bq769x2_functions, NULL, bq769x2_setup, NULL, NULL, NULL);
