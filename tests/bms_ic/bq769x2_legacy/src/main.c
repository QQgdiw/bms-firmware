/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <bms/bms.h>
#include <zephyr/drivers/emul.h>
#include <zephyr/ztest.h>

#include "bms_setup.h"
#include "bq769x2_emul.h"
#include "bq769x2_registers.h"

extern struct bms_context bms;

static const struct emul *bms_ic_emul = EMUL_DT_GET(DT_ALIAS(bms_ic));

ZTEST(bq769x2_legacy, test_legacy_temp_config_does_not_write_otf_data_memory)
{
    const uint8_t threshold = 0x35U;
    const uint8_t delay = 0x36U;
    const uint8_t recovery = 0x37U;
    const uint8_t protection_b = 0x12U;

    bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_PROT_OTF_THRESHOLD, threshold);
    bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_PROT_OTF_DELAY, delay);
    bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_PROT_OTF_RECOVERY, recovery);
    bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_SET_PROT_ENABLED_B,
                              protection_b);

    zassert_equal(BMS_IC_CONF_TEMP_LIMITS,
                  bms_ic_configure(bms.ic_dev, &bms.ic_conf,
                                   BMS_IC_CONF_TEMP_LIMITS));
    zassert_equal(threshold,
                  bq769x2_emul_get_data_mem(bms_ic_emul,
                                           BQ769X2_PROT_OTF_THRESHOLD));
    zassert_equal(delay,
                  bq769x2_emul_get_data_mem(bms_ic_emul,
                                           BQ769X2_PROT_OTF_DELAY));
    zassert_equal(recovery,
                  bq769x2_emul_get_data_mem(bms_ic_emul,
                                           BQ769X2_PROT_OTF_RECOVERY));
    zassert_equal(protection_b & BIT(7),
                  bq769x2_emul_get_data_mem(bms_ic_emul,
                                           BQ769X2_SET_PROT_ENABLED_B)
                      & BIT(7));
}

ZTEST(bq769x2_legacy, test_legacy_voltage_config_does_not_write_pchg_thresholds)
{
    const uint16_t start_mv = 0x1234U;
    const uint16_t stop_mv = 0x5678U;

    bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_SET_FET_PCHG_START_V,
                              start_mv & 0xFFU);
    bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_SET_FET_PCHG_START_V + 1U,
                              start_mv >> 8);
    bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_SET_FET_PCHG_STOP_V,
                              stop_mv & 0xFFU);
    bq769x2_emul_set_data_mem(bms_ic_emul, BQ769X2_SET_FET_PCHG_STOP_V + 1U,
                              stop_mv >> 8);

    zassert_equal(BMS_IC_CONF_VOLTAGE_REGS,
                  bms_ic_configure(bms.ic_dev, &bms.ic_conf,
                                   BMS_IC_CONF_VOLTAGE_REGS));
    zassert_equal(start_mv & 0xFFU,
                  bq769x2_emul_get_data_mem(
                      bms_ic_emul, BQ769X2_SET_FET_PCHG_START_V));
    zassert_equal(start_mv >> 8,
                  bq769x2_emul_get_data_mem(
                      bms_ic_emul, BQ769X2_SET_FET_PCHG_START_V + 1U));
    zassert_equal(stop_mv & 0xFFU,
                  bq769x2_emul_get_data_mem(
                      bms_ic_emul, BQ769X2_SET_FET_PCHG_STOP_V));
    zassert_equal(stop_mv >> 8,
                  bq769x2_emul_get_data_mem(
                      bms_ic_emul, BQ769X2_SET_FET_PCHG_STOP_V + 1U));
}

static void *setup_suite(void)
{
    common_setup_bms_defaults();
    return NULL;
}

ZTEST_SUITE(bq769x2_legacy, NULL, setup_suite, NULL, NULL, NULL);
