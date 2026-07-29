/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "data_objects.h"

#include <zephyr/kernel.h>

#include <zephyr/drivers/hwinfo.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/reboot.h>

#include <thingset/sdk.h>
#include <thingset/storage.h>

#include <bms/bms.h>

#include <stdio.h>

extern struct bms_context bms;
extern float ocv_points[NUM_OCV_POINTS];
extern float soc_points[NUM_OCV_POINTS];

static char manufacturer[] = "Libre Solar";
static char device_type[] = DT_PROP(DT_PATH(pcb), type);
static char hardware_version[] = DT_PROP(DT_PATH(pcb), version_str);
static char firmware_version[] = FIRMWARE_VERSION_ID;

// struct to define ThingSet array node
static THINGSET_DEFINE_FLOAT_ARRAY(cell_voltages_arr, 3, bms.ic_data.cell_voltages,
                                   ARRAY_SIZE(bms.ic_data.cell_voltages));

static THINGSET_DEFINE_FLOAT_ARRAY(cell_temps_arr, 1, bms.ic_data.cell_temps,
                                   CONFIG_BMS_IC_MAX_THERMISTORS);

static bool cell_temps_fresh[CONFIG_BMS_IC_MAX_THERMISTORS];
static THINGSET_DEFINE_BOOL_ARRAY(cell_temps_fresh_arr, cell_temps_fresh,
                                  CONFIG_BMS_IC_MAX_THERMISTORS);

static THINGSET_DEFINE_FLOAT_ARRAY(ocv_points_arr, 3, ocv_points, ARRAY_SIZE(ocv_points));

static THINGSET_DEFINE_FLOAT_ARRAY(soc_points_arr, 1, soc_points, ARRAY_SIZE(soc_points));

// used for xInitConf functions
static float new_capacity = 0;
static uint16_t temp_config_schema_version;
static uint32_t effective_error_flags;
static bool thermal_shutdown_latched;
static bool ic_temp_fresh;
static bool mosfet_temp_fresh;
static bool shunt_temp_fresh;
static bool thermal_clear_ready;
static uint32_t thermal_clear_block_reasons;
static uint32_t thermal_clear_rejected_reasons;
static uint32_t thermal_clear_request_id;
static bool thermal_clear_pending;
static uint32_t thermal_clear_completed_id;
static int32_t thermal_clear_result;
static int32_t thermal_clear_rejection;
static uint32_t shutdown_request_id;
static bool shutdown_pending;
static uint32_t shutdown_completed_id;
static int32_t shutdown_result;
static int32_t shutdown_rejection;

struct temperature_config_snapshot {
    struct bms_temp_monitor_config monitor_config;
    struct bms_ic_conf ic_config;
    bool valid;
};

static struct temperature_config_snapshot last_known_good_temp_config;
static struct temperature_config_snapshot staged_temp_config;

struct conf_transaction_snapshot {
    float nominal_capacity_Ah;
    struct bms_ic_conf ic_config;
    struct bms_temp_monitor_config monitor_config;
    float ocv_points[NUM_OCV_POINTS];
    float soc_points[NUM_OCV_POINTS];
    uint16_t temp_config_schema_version;
    struct temperature_config_snapshot staged_temp_config;
    bool valid;
};

static struct conf_transaction_snapshot conf_transaction;

static void copy_legacy_ic_temperature_config(struct bms_ic_conf *destination,
                                              const struct bms_ic_conf *source)
{
    destination->dis_ot_limit = source->dis_ot_limit;
    destination->dis_ut_limit = source->dis_ut_limit;
    destination->chg_ot_limit = source->chg_ot_limit;
    destination->chg_ut_limit = source->chg_ut_limit;
    destination->temp_limit_hyst = source->temp_limit_hyst;
}

static void copy_ic_temperature_config(struct bms_ic_conf *destination,
                                       const struct bms_ic_conf *source)
{
    copy_legacy_ic_temperature_config(destination, source);
    destination->fet_ot_limit = source->fet_ot_limit;
    destination->fet_ot_recovery = source->fet_ot_recovery;
    destination->fet_ot_delay_s = source->fet_ot_delay_s;
}

static void capture_temperature_config(struct temperature_config_snapshot *snapshot)
{
    snapshot->monitor_config = bms.temp_monitor.config;
    snapshot->ic_config = bms.ic_conf;
    snapshot->valid = true;
}

static void restore_temperature_config(const struct temperature_config_snapshot *snapshot)
{
    bms.temp_monitor.config = snapshot->monitor_config;
    copy_ic_temperature_config(&bms.ic_conf, &snapshot->ic_config);
}

static bool temperature_config_changed(const struct temperature_config_snapshot *before)
{
    const struct bms_temp_monitor_config *monitor_before = &before->monitor_config;
    const struct bms_temp_monitor_config *monitor_after = &staged_temp_config.monitor_config;
    const struct bms_ic_conf *ic_before = &before->ic_config;
    const struct bms_ic_conf *ic_after = &staged_temp_config.ic_config;

    return monitor_after->warn_degC != monitor_before->warn_degC
           || monitor_after->recover_degC != monitor_before->recover_degC
           || ic_after->dis_ot_limit != ic_before->dis_ot_limit
           || ic_after->dis_ut_limit != ic_before->dis_ut_limit
           || ic_after->chg_ot_limit != ic_before->chg_ot_limit
           || ic_after->chg_ut_limit != ic_before->chg_ut_limit
           || ic_after->temp_limit_hyst != ic_before->temp_limit_hyst
           || ic_after->fet_ot_limit != ic_before->fet_ot_limit
           || ic_after->fet_ot_recovery != ic_before->fet_ot_recovery
           || ic_after->fet_ot_delay_s != ic_before->fet_ot_delay_s;
}

static bool non_temperature_config_changed(const struct conf_transaction_snapshot *before)
{
    const struct bms_ic_conf *ic_before = &before->ic_config;
    const struct bms_ic_conf *ic_after = &bms.ic_conf;

    if (bms.nominal_capacity_Ah != before->nominal_capacity_Ah
        || temp_config_schema_version != before->temp_config_schema_version
        || ic_after->cell_ov_limit != ic_before->cell_ov_limit
        || ic_after->cell_ov_reset != ic_before->cell_ov_reset
        || ic_after->cell_ov_delay_ms != ic_before->cell_ov_delay_ms
        || ic_after->cell_uv_limit != ic_before->cell_uv_limit
        || ic_after->cell_uv_reset != ic_before->cell_uv_reset
        || ic_after->cell_uv_delay_ms != ic_before->cell_uv_delay_ms
        || ic_after->bal_cell_voltage_diff != ic_before->bal_cell_voltage_diff
        || ic_after->bal_cell_voltage_min != ic_before->bal_cell_voltage_min
        || ic_after->bal_idle_delay != ic_before->bal_idle_delay
        || ic_after->bal_idle_current != ic_before->bal_idle_current) {
        return true;
    }

#ifdef CONFIG_BMS_IC_CURRENT_MONITORING
    if (ic_after->dis_sc_limit != ic_before->dis_sc_limit
        || ic_after->dis_sc_delay_us != ic_before->dis_sc_delay_us
        || ic_after->dis_oc_limit != ic_before->dis_oc_limit
        || ic_after->dis_oc_delay_ms != ic_before->dis_oc_delay_ms
        || ic_after->chg_oc_limit != ic_before->chg_oc_limit
        || ic_after->chg_oc_delay_ms != ic_before->chg_oc_delay_ms) {
        return true;
    }
#endif

    for (size_t i = 0U; i < NUM_OCV_POINTS; i++) {
        if (ocv_points[i] != before->ocv_points[i]
            || soc_points[i] != before->soc_points[i]) {
            return true;
        }
    }

    return false;
}

static void capture_conf_transaction(void)
{
    conf_transaction.nominal_capacity_Ah = bms.nominal_capacity_Ah;
    conf_transaction.ic_config = bms.ic_conf;
    conf_transaction.monitor_config = bms.temp_monitor.config;
    conf_transaction.temp_config_schema_version = temp_config_schema_version;
    conf_transaction.staged_temp_config = last_known_good_temp_config;

    for (size_t i = 0U; i < NUM_OCV_POINTS; i++) {
        conf_transaction.ocv_points[i] = ocv_points[i];
        conf_transaction.soc_points[i] = soc_points[i];
    }

    conf_transaction.valid = true;
}

static void restore_conf_transaction(const struct conf_transaction_snapshot *snapshot)
{
    bms.nominal_capacity_Ah = snapshot->nominal_capacity_Ah;
    bms.ic_conf = snapshot->ic_config;
    bms.temp_monitor.config = snapshot->monitor_config;
    temp_config_schema_version = snapshot->temp_config_schema_version;
    staged_temp_config = snapshot->staged_temp_config;

    for (size_t i = 0U; i < NUM_OCV_POINTS; i++) {
        ocv_points[i] = snapshot->ocv_points[i];
        soc_points[i] = snapshot->soc_points[i];
    }
}

__weak int data_objects_bms_ic_configure(const struct device *dev, struct bms_ic_conf *conf,
                                         uint32_t flags)
{
    return bms_ic_configure(dev, conf, flags);
}

__weak void data_objects_storage_save_queued(bool force)
{
#ifdef CONFIG_THINGSET_STORAGE
    thingset_storage_save_queued(force);
#else
    ARG_UNUSED(force);
#endif
}

int data_objects_capture_temperature_config(void)
{
    int ret = bms_validate_temperature_config(&bms);

    if (ret != 0) {
        return ret;
    }

    capture_temperature_config(&last_known_good_temp_config);
    staged_temp_config = last_known_good_temp_config;
    return 0;
}

/**
 * ThingSet data objects (see https://github.com/ThingSet)
 */

// DEVICE INFORMATION /////////////////////////////////////////////////////

THINGSET_ADD_GROUP(TS_ID_ROOT, APP_ID_DEVICE, "Device", THINGSET_NO_CALLBACK);

THINGSET_ADD_ITEM_STRING(APP_ID_DEVICE, APP_ID_DEVICE_MANUFACTURER, "cManufacturer", manufacturer,
                         sizeof(manufacturer), THINGSET_ANY_R, 0);

THINGSET_ADD_ITEM_STRING(APP_ID_DEVICE, APP_ID_DEVICE_TYPE, "cDeviceType", device_type,
                         sizeof(device_type), THINGSET_ANY_R, 0);

THINGSET_ADD_ITEM_STRING(APP_ID_DEVICE, APP_ID_DEVICE_HW_VER, "cHardwareVersion", hardware_version,
                         sizeof(hardware_version), THINGSET_ANY_R, 0);

THINGSET_ADD_ITEM_STRING(APP_ID_DEVICE, APP_ID_DEVICE_FW_VER, "cFirmwareVersion", firmware_version,
                         sizeof(firmware_version), THINGSET_ANY_R, 0);

THINGSET_ADD_FN_INT32(APP_ID_DEVICE, APP_ID_DEVICE_SHUTDOWN, "xShutdown", &shutdown,
                      THINGSET_ANY_RW);

THINGSET_ADD_FN_VOID(APP_ID_DEVICE, APP_ID_DEVICE_RESET, "xReset", &reset_device, THINGSET_ANY_RW);

THINGSET_ADD_FN_VOID(APP_ID_DEVICE, APP_ID_DEVICE_PRINT_REGS, "xDebugPrintRegisters",
                     &print_registers, THINGSET_ANY_RW);

// CONFIGURATION //////////////////////////////////////////////////////////

THINGSET_ADD_GROUP(TS_ID_ROOT, APP_ID_CONF, "Conf", &data_objects_update_conf);

// general battery settings

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_NOMINAL_CAPACITY, "sNominalCapacity_Ah",
                        &bms.nominal_capacity_Ah, 1, THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

THINGSET_ADD_ITEM_ARRAY(APP_ID_CONF, APP_ID_CONF_OCV_POINTS, "sOcvPoints_V", &ocv_points_arr,
                        THINGSET_ANY_R | THINGSET_ANY_W, TS_SUBSET_NVM);

THINGSET_ADD_ITEM_ARRAY(APP_ID_CONF, APP_ID_CONF_SOC_POINTS, "sSocPoints_pct", &soc_points_arr,
                        THINGSET_ANY_R | THINGSET_ANY_W, TS_SUBSET_NVM);

THINGSET_ADD_ITEM_UINT16(APP_ID_CONF, APP_ID_CONF_TEMP_SCHEMA_VERSION, "sTempSchemaVersion",
                         &temp_config_schema_version, THINGSET_ANY_R | THINGSET_ANY_W,
                         TS_SUBSET_NVM);

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_EXT_TEMP_WARN, "sExtTempWarn_degC",
                        &staged_temp_config.monitor_config.warn_degC, 1,
                        THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_EXT_TEMP_RECOVER, "sExtTempRecover_degC",
                        &staged_temp_config.monitor_config.recover_degC, 1,
                        THINGSET_ANY_R | THINGSET_ANY_W, TS_SUBSET_NVM);

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_FET_OT_LIMIT, "sFetOTLimit_degC",
                        &staged_temp_config.ic_config.fet_ot_limit, 1,
                        THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_FET_OT_RECOVERY, "sFetOTRecovery_degC",
                        &staged_temp_config.ic_config.fet_ot_recovery, 1,
                        THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

THINGSET_ADD_ITEM_UINT8(APP_ID_CONF, APP_ID_CONF_FET_OT_DELAY, "sFetOTDelay_s",
                        &staged_temp_config.ic_config.fet_ot_delay_s,
                        THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

// current limits

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_SHORT_CIRCUIT_CURRENT, "sShortCircuitLimit_A",
                        &bms.ic_conf.dis_sc_limit, 1, THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

THINGSET_ADD_ITEM_UINT32(APP_ID_CONF, APP_ID_CONF_SHORT_CIRCUIT_DELAY, "sShortCircuitDelay_us",
                         &bms.ic_conf.dis_sc_delay_us, THINGSET_ANY_R | THINGSET_ANY_W,
                         TS_SUBSET_NVM);

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_DIS_OVERCURRENT, "sDisOvercurrent_A",
                        &bms.ic_conf.dis_oc_limit, 1, THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

THINGSET_ADD_ITEM_UINT32(APP_ID_CONF, APP_ID_CONF_DIS_OVERCURRENT_DELAY, "sDisOvercurrentDelay_ms",
                         &bms.ic_conf.dis_oc_delay_ms, THINGSET_ANY_R | THINGSET_ANY_W,
                         TS_SUBSET_NVM);

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_CHG_OVERCURRENT, "sChgOvercurrent_A",
                        &bms.ic_conf.chg_oc_limit, 1, THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

THINGSET_ADD_ITEM_UINT32(APP_ID_CONF, APP_ID_CONF_CHG_OVERCURRENT_DELAY, "sChgOvercurrentDelay_ms",
                         &bms.ic_conf.chg_oc_delay_ms, THINGSET_ANY_R | THINGSET_ANY_W,
                         TS_SUBSET_NVM);

// temperature limits

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_DIS_MAX_TEMP, "sDisMaxTemp_degC",
                        &staged_temp_config.ic_config.dis_ot_limit, 1,
                        THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_DIS_MIN_TEMP, "sDisMinTemp_degC",
                        &staged_temp_config.ic_config.dis_ut_limit, 1,
                        THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_CHG_MAX_TEMP, "sChgMaxTemp_degC",
                        &staged_temp_config.ic_config.chg_ot_limit, 1,
                        THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_CHG_MIN_TEMP, "sChgMinTemp_degC",
                        &staged_temp_config.ic_config.chg_ut_limit, 1,
                        THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_TEMP_HYST, "sTempLimitHysteresis_degC",
                        &staged_temp_config.ic_config.temp_limit_hyst, 1,
                        THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

// voltage limits

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_CELL_OVERVOLTAGE, "sCellOvervoltage_V",
                        &bms.ic_conf.cell_ov_limit, 1, THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_CELL_OVERVOLTAGE_RESET, "sCellOvervoltageReset_V",
                        &bms.ic_conf.cell_ov_reset, 1, THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

THINGSET_ADD_ITEM_UINT32(APP_ID_CONF, APP_ID_CONF_CELL_OVERVOLTAGE_DELAY,
                         "sCellOvervoltageDelay_ms", &bms.ic_conf.cell_ov_delay_ms,
                         THINGSET_ANY_R | THINGSET_ANY_W, TS_SUBSET_NVM);

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_CELL_UNDERVOLTAGE, "sCellUndervoltage_V",
                        &bms.ic_conf.cell_uv_limit, 1, THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_CELL_UNDERVOLTAGE_RESET,
                        "sCellUndervoltageReset_V", &bms.ic_conf.cell_uv_reset, 1,
                        THINGSET_ANY_R | THINGSET_ANY_W, TS_SUBSET_NVM);

THINGSET_ADD_ITEM_UINT32(APP_ID_CONF, APP_ID_CONF_CELL_UNDERVOLTAGE_DELAY,
                         "sCellUndervoltageDelay_ms", &bms.ic_conf.cell_uv_delay_ms,
                         THINGSET_ANY_R | THINGSET_ANY_W, TS_SUBSET_NVM);

// balancing

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_BAL_TARGET_DIFF, "sBalTargetVoltageDiff_V",
                        &bms.ic_conf.bal_cell_voltage_diff, 3, THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_BAL_MIN_VOLTAGE, "sBalMinVoltage_V",
                        &bms.ic_conf.bal_cell_voltage_min, 1, THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

THINGSET_ADD_ITEM_UINT16(APP_ID_CONF, APP_ID_CONF_BAL_IDLE_DELAY, "sBalIdleDelay_s",
                         &bms.ic_conf.bal_idle_delay, THINGSET_ANY_R | THINGSET_ANY_W,
                         TS_SUBSET_NVM);

THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF, APP_ID_CONF_BAL_IDLE_CURRENT, "sBalIdleCurrent_A",
                        &bms.ic_conf.bal_idle_current, 1, THINGSET_ANY_R | THINGSET_ANY_W,
                        TS_SUBSET_NVM);

THINGSET_ADD_FN_INT32(APP_ID_CONF, APP_ID_CONF_PRESET_NMC, "xPresetNMC", &bat_preset_nmc,
                      THINGSET_ANY_RW);
THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF_PRESET_NMC, APP_ID_CONF_PRESET_NMC_CAPACITY, "fCapacity_Ah",
                        &new_capacity, 1, THINGSET_ANY_RW, 0);

THINGSET_ADD_FN_INT32(APP_ID_CONF, APP_ID_CONF_PRESET_LFP, "xPresetLFP", &bat_preset_lfp,
                      THINGSET_ANY_RW);
THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF_PRESET_LFP, APP_ID_CONF_PRESET_LFP_CAPACITY, "fCapacity_Ah",
                        &new_capacity, 1, THINGSET_ANY_RW, 0);

THINGSET_ADD_FN_INT32(APP_ID_CONF, APP_ID_CONF_PRESET_LTO, "xPresetLTO", &bat_preset_lto,
                      THINGSET_ANY_RW);
THINGSET_ADD_ITEM_FLOAT(APP_ID_CONF_PRESET_LTO, APP_ID_CONF_PRESET_LTO_CAPACITY, "fCapacity_Ah",
                        &new_capacity, 1, THINGSET_ANY_RW, 0);

// MEAS DATA ////////////////////////////////////////////////////////////

THINGSET_ADD_GROUP(TS_ID_ROOT, APP_ID_MEAS, "Meas", &data_objects_update_meas);

THINGSET_ADD_ITEM_FLOAT(APP_ID_MEAS, APP_ID_MEAS_PACK_VOLTAGE, "rPackVoltage_V",
                        &bms.ic_data.total_voltage, 2, THINGSET_ANY_R, TS_SUBSET_LIVE);

#ifdef CONFIG_BMS_IC_SWITCHES
THINGSET_ADD_ITEM_FLOAT(APP_ID_MEAS, APP_ID_MEAS_STACK_VOLTAGE, "rStackVoltage_V",
                        &bms.ic_data.external_voltage, 2, THINGSET_ANY_R, TS_SUBSET_LIVE);
#endif

#ifdef CONFIG_BMS_IC_SWITCHES
THINGSET_ADD_ITEM_FLOAT(APP_ID_MEAS, APP_ID_MEAS_PACK_CURRENT, "rPackCurrent_A",
                        &bms.ic_data.current, 2, THINGSET_ANY_R, TS_SUBSET_LIVE);
#endif

THINGSET_ADD_ITEM_ARRAY(APP_ID_MEAS, APP_ID_MEAS_CELL_TEMPS, "rCellTemps_degC", &cell_temps_arr,
                        THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_ARRAY(APP_ID_MEAS, APP_ID_MEAS_CELL_TEMPS_FRESH, "rCellTempsFresh",
                        &cell_temps_fresh_arr, THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_FLOAT(APP_ID_MEAS, APP_ID_MEAS_IC_TEMP, "rICTemp_degC", &bms.ic_data.ic_temp, 1,
                        THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_BOOL(APP_ID_MEAS, APP_ID_MEAS_IC_TEMP_FRESH, "rICTempFresh",
                       &ic_temp_fresh, THINGSET_ANY_R, TS_SUBSET_LIVE);

// THINGSET_ADD_ITEM_FLOAT(APP_ID_MEAS, APP_ID_MEAS_MCU_TEMP, "rMCUTemp_degC", &mcu_temp, 1,
//      THINGSET_ANY_R, TS_SUBSET_LIVE);

#ifdef CONFIG_BMS_IC_SWITCHES
THINGSET_ADD_ITEM_FLOAT(APP_ID_MEAS, APP_ID_MEAS_MOSFET_TEMP, "rMOSFETTemp_degC",
                        &bms.ic_data.mosfet_temp, 1, THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_BOOL(APP_ID_MEAS, APP_ID_MEAS_MOSFET_TEMP_FRESH,
                       "rMOSFETTempFresh", &mosfet_temp_fresh, THINGSET_ANY_R,
                       TS_SUBSET_LIVE);
#endif

#ifdef CONFIG_BMS_IC_SHUNT_TEMP
THINGSET_ADD_ITEM_FLOAT(APP_ID_MEAS, APP_ID_MEAS_SHUNT_TEMP, "rShuntTemp_degC",
                        &bms.ic_data.shunt_temp, 1, THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_BOOL(APP_ID_MEAS, APP_ID_MEAS_SHUNT_TEMP_FRESH,
                       "rShuntTempFresh", &shunt_temp_fresh, THINGSET_ANY_R,
                       TS_SUBSET_LIVE);
#endif

THINGSET_ADD_ITEM_FLOAT(APP_ID_MEAS, APP_ID_MEAS_SOC, "rSOC_pct", &bms.soc, 1, THINGSET_ANY_R,
                        TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_UINT32(APP_ID_MEAS, APP_ID_MEAS_ERROR_FLAGS, "rErrorFlags",
                         &bms.ic_data.error_flags, THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_UINT8(APP_ID_MEAS, APP_ID_MEAS_BMS_STATE, "rBmsState", (uint8_t *)&bms.state,
                        THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_ARRAY(APP_ID_MEAS, APP_ID_MEAS_CELL_VOLTAGES, "rCellVoltages_V",
                        &cell_voltages_arr, THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_FLOAT(APP_ID_MEAS, APP_ID_MEAS_CELL_AVG_VOLTAGE, "rCellAvgVoltage_V",
                        &bms.ic_data.cell_voltage_avg, 3, THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_FLOAT(APP_ID_MEAS, APP_ID_MEAS_CELL_MIN_VOLTAGE, "rCellMinVoltage_V",
                        &bms.ic_data.cell_voltage_min, 3, THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_FLOAT(APP_ID_MEAS, APP_ID_MEAS_CELL_MAX_VOLTAGE, "rCellMaxVoltage_V",
                        &bms.ic_data.cell_voltage_max, 3, THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_UINT32(APP_ID_MEAS, APP_ID_MEAS_BALANCING_STATUS, "rBalancingStatus",
                         &bms.ic_data.balancing_status, THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_UINT32(APP_ID_MEAS, APP_ID_MEAS_EXT_TEMP_PRESENT, "rExtTempPresentMask",
                         &bms.temp_monitor.present_mask, THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_UINT32(APP_ID_MEAS, APP_ID_MEAS_EXT_TEMP_INVALID, "rExtTempInvalidMask",
                         &bms.temp_monitor.invalid_mask, THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_UINT32(APP_ID_MEAS, APP_ID_MEAS_EXT_TEMP_HISTORY, "rExtTempHistoryMask",
                         &bms.temp_monitor.disconnected_latched_mask, THINGSET_ANY_R,
                         TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_UINT32(APP_ID_MEAS, APP_ID_MEAS_EXT_TEMP_OVERTEMP, "rExtTempOvertempMask",
                         &bms.temp_monitor.overtemp_mask, THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_FLOAT(APP_ID_MEAS, APP_ID_MEAS_EXT_TEMP_MIN, "rExtTempMin_degC",
                        &bms.temp_monitor.temp_min_degC, 1, THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_FLOAT(APP_ID_MEAS, APP_ID_MEAS_EXT_TEMP_MAX, "rExtTempMax_degC",
                        &bms.temp_monitor.temp_max_degC, 1, THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_FLOAT(APP_ID_MEAS, APP_ID_MEAS_EXT_TEMP_AVG, "rExtTempAvg_degC",
                        &bms.temp_monitor.temp_avg_degC, 1, THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_UINT32(APP_ID_MEAS, APP_ID_MEAS_EFFECTIVE_ERRORS, "rEffectiveErrorFlags",
                         &effective_error_flags, THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_BOOL(APP_ID_MEAS, APP_ID_MEAS_THERMAL_LATCH, "rThermalShutdownLatched",
                       &thermal_shutdown_latched, THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_BOOL(APP_ID_MEAS, APP_ID_MEAS_THERMAL_CLEAR_READY,
                       "rThermalClearReady", &thermal_clear_ready,
                       THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_UINT32(APP_ID_MEAS, APP_ID_MEAS_THERMAL_RECOVERY_MS,
                         "rThermalRecoveryElapsed_ms", &bms.thermal_recovery_ms,
                         THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_UINT32(APP_ID_MEAS, APP_ID_MEAS_THERMAL_CLEAR_BLOCK,
                         "rThermalClearBlockReasons", &thermal_clear_block_reasons,
                         THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_UINT32(APP_ID_MEAS, APP_ID_MEAS_THERMAL_CLEAR_REJECTED,
                         "rThermalClearRejectedReasons",
                         &thermal_clear_rejected_reasons, THINGSET_ANY_R,
                         TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_INT32(APP_ID_MEAS, APP_ID_MEAS_LAST_FAULT_ERRNO,
                        "rLastFaultErrno", &bms.last_fault_errno,
                        THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_INT32(APP_ID_MEAS, APP_ID_MEAS_LAST_SHUTDOWN_ERRNO,
                        "rLastShutdownErrno", &bms.last_shutdown_errno,
                        THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_UINT32(APP_ID_MEAS, APP_ID_MEAS_THERMAL_CLEAR_REQUEST,
                         "rThermalClearRequestId", &thermal_clear_request_id,
                         THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_BOOL(APP_ID_MEAS, APP_ID_MEAS_THERMAL_CLEAR_PENDING,
                       "rThermalClearPending", &thermal_clear_pending,
                       THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_UINT32(APP_ID_MEAS, APP_ID_MEAS_THERMAL_CLEAR_COMPLETED,
                         "rThermalClearCompletedId", &thermal_clear_completed_id,
                         THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_INT32(APP_ID_MEAS, APP_ID_MEAS_THERMAL_CLEAR_RESULT,
                        "rThermalClearResult", &thermal_clear_result,
                        THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_INT32(APP_ID_MEAS, APP_ID_MEAS_THERMAL_CLEAR_REJECTION,
                        "rThermalClearRejection", &thermal_clear_rejection,
                        THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_UINT32(APP_ID_MEAS, APP_ID_MEAS_SHUTDOWN_REQUEST,
                         "rShutdownRequestId", &shutdown_request_id,
                         THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_BOOL(APP_ID_MEAS, APP_ID_MEAS_SHUTDOWN_PENDING,
                       "rShutdownPending", &shutdown_pending,
                       THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_UINT32(APP_ID_MEAS, APP_ID_MEAS_SHUTDOWN_COMPLETED,
                         "rShutdownCompletedId", &shutdown_completed_id,
                         THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_INT32(APP_ID_MEAS, APP_ID_MEAS_SHUTDOWN_RESULT,
                        "rShutdownResult", &shutdown_result,
                        THINGSET_ANY_R, TS_SUBSET_LIVE);

THINGSET_ADD_ITEM_INT32(APP_ID_MEAS, APP_ID_MEAS_SHUTDOWN_REJECTION,
                        "rShutdownRejection", &shutdown_rejection,
                        THINGSET_ANY_R, TS_SUBSET_LIVE);

// INPUT DATA /////////////////////////////////////////////////////////////

THINGSET_ADD_GROUP(TS_ID_ROOT, APP_ID_INPUT, "Input", THINGSET_NO_CALLBACK);

THINGSET_ADD_ITEM_BOOL(APP_ID_INPUT, APP_ID_INPUT_CHG_ENABLE, "wChgEnable", &bms.chg_enable,
                       THINGSET_ANY_R | THINGSET_ANY_W, 0);

THINGSET_ADD_ITEM_BOOL(APP_ID_INPUT, APP_ID_INPUT_DIS_ENABLE, "wDisEnable", &bms.dis_enable,
                       THINGSET_ANY_R | THINGSET_ANY_W, 0);

THINGSET_ADD_FN_INT32(APP_ID_INPUT, APP_ID_INPUT_CLEAR_THERMAL, "xClearThermalShutdown",
                      &clear_thermal_shutdown, THINGSET_ANY_RW);

int data_objects_update_conf(enum thingset_callback_reason reason,
                             const struct thingset_data_object *obj)
{
    struct conf_transaction_snapshot before;
    struct bms_context validation_context = {0};
    struct bms_ic_conf candidate_ic_config;
    struct bms_ic_conf rollback_ic_config;
    uint32_t configure_mask;
    bool temperature_changed;
    bool non_temperature_changed;
    int rollback_ret;
    int ret;

    ARG_UNUSED(obj);

    if (reason == THINGSET_CALLBACK_PRE_WRITE) {
        capture_conf_transaction();
        return 0;
    }

    if (reason != THINGSET_CALLBACK_POST_WRITE) {
        return 0;
    }

    if (!conf_transaction.valid || !last_known_good_temp_config.valid) {
        return -EACCES;
    }

    before = conf_transaction;
    conf_transaction.valid = false;
    temperature_changed = temperature_config_changed(&before.staged_temp_config);
    non_temperature_changed = non_temperature_config_changed(&before);

    if (!temperature_changed && !non_temperature_changed) {
        data_objects_storage_save_queued(true);
        return 0;
    }

    validation_context.temp_monitor.config = staged_temp_config.monitor_config;
    validation_context.ic_conf = staged_temp_config.ic_config;
    ret = bms_validate_temperature_config(&validation_context);
    if (ret != 0) {
        restore_conf_transaction(&before);
        return ret;
    }

    candidate_ic_config = bms.ic_conf;
    copy_ic_temperature_config(&candidate_ic_config, &staged_temp_config.ic_config);
    configure_mask = non_temperature_changed ? BMS_IC_CONF_ALL
                                             : BMS_IC_CONF_TEMP_LIMITS;
    ret = data_objects_bms_ic_configure(bms.ic_dev, &candidate_ic_config, configure_mask);
    if (ret < 0) {
        rollback_ic_config = before.ic_config;
        rollback_ret = data_objects_bms_ic_configure(bms.ic_dev, &rollback_ic_config,
                                                     configure_mask);
        restore_conf_transaction(&before);
        if (rollback_ret < 0) {
            (void)bms_fail_closed(&bms, BMS_ERR_TEMP_CONFIG_FAILURE, ret);
            return rollback_ret;
        }

        return ret;
    }

    bms.ic_conf = candidate_ic_config;
    bms.temp_monitor.config = staged_temp_config.monitor_config;
    capture_temperature_config(&last_known_good_temp_config);
    staged_temp_config = last_known_good_temp_config;
    data_objects_storage_save_queued(true);

    return 0;
}

int data_objects_update_meas(enum thingset_callback_reason reason,
                             const struct thingset_data_object *obj)
{
    if (reason == THINGSET_CALLBACK_PRE_READ) {
        cell_temps_arr.num_elements =
            MIN(bms.ic_data.used_thermistors, cell_temps_arr.max_elements);
        cell_temps_fresh_arr.num_elements = cell_temps_arr.num_elements;
        for (size_t i = 0U; i < cell_temps_fresh_arr.num_elements; i++) {
            cell_temps_fresh[i] = bms.temperatures_fresh;
        }
        ic_temp_fresh = bms.temperatures_fresh;
        mosfet_temp_fresh = bms.temperatures_fresh;
        shunt_temp_fresh = bms.temperatures_fresh;
        effective_error_flags = bms_effective_error_flags(&bms);
        thermal_shutdown_latched =
            (bms.latched_error_flags &
             (BMS_ERR_FET_OVERTEMP | BMS_ERR_TEMP_SENSOR_FAILURE)) != 0U;
        thermal_clear_block_reasons = bms_thermal_clear_block_reasons(&bms);
        thermal_clear_ready = thermal_clear_block_reasons == 0U;
        thermal_clear_rejected_reasons =
            (uint32_t)atomic_get(&bms.thermal_clear_rejected_reasons);
        thermal_clear_request_id =
            (uint32_t)atomic_get(&bms.thermal_clear_command.request_id);
        thermal_clear_pending =
            atomic_get(&bms.thermal_clear_command.state) != BMS_ASYNC_COMMAND_IDLE;
        thermal_clear_completed_id =
            (uint32_t)atomic_get(&bms.thermal_clear_command.completed_id);
        thermal_clear_result =
            (int32_t)atomic_get(&bms.thermal_clear_command.result);
        thermal_clear_rejection =
            (int32_t)atomic_get(&bms.thermal_clear_command.rejection_reason);
        shutdown_request_id =
            (uint32_t)atomic_get(&bms.shutdown_command.request_id);
        shutdown_pending =
            atomic_get(&bms.shutdown_command.state) != BMS_ASYNC_COMMAND_IDLE;
        shutdown_completed_id =
            (uint32_t)atomic_get(&bms.shutdown_command.completed_id);
        shutdown_result =
            (int32_t)atomic_get(&bms.shutdown_command.result);
        shutdown_rejection =
            (int32_t)atomic_get(&bms.shutdown_command.rejection_reason);
    }

    return 0;
}

int data_objects_migrate_temperature_config(void)
{
    struct bms_temp_monitor monitor_before = bms.temp_monitor;
    struct bms_ic_conf ic_config_before = bms.ic_conf;
    struct temperature_config_snapshot staged_before = staged_temp_config;
    uint16_t schema_version_before = temp_config_schema_version;
    bool save_migrated_config = temp_config_schema_version != BMS_TEMP_CONFIG_VERSION;
    int ret;

    if (!save_migrated_config) {
        restore_temperature_config(&staged_temp_config);
        ret = bms_validate_temperature_config(&bms);
        if (ret != 0) {
            goto rollback;
        }
    }

    if (save_migrated_config) {
        copy_legacy_ic_temperature_config(&bms.ic_conf, &staged_temp_config.ic_config);
        ret = bms_temp_config_migrate(&bms, 0U);
        if (ret != 0) {
            goto rollback;
        }
        capture_temperature_config(&staged_temp_config);
    }

    temp_config_schema_version = BMS_TEMP_CONFIG_VERSION;
    ret = data_objects_capture_temperature_config();
    if (ret != 0) {
        return ret;
    }

    if (save_migrated_config) {
        data_objects_storage_save_queued(true);
    }

    return 0;

rollback:
    bms.temp_monitor = monitor_before;
    bms.ic_conf = ic_config_before;
    staged_temp_config = staged_before;
    temp_config_schema_version = schema_version_before;
    return ret;
}

static int data_objects_init_temperature_staging(void)
{
    capture_temperature_config(&staged_temp_config);
    return 0;
}

SYS_INIT(data_objects_init_temperature_staging, APPLICATION, 1);
SYS_INIT(data_objects_migrate_temperature_config, APPLICATION, 41);

int32_t bat_preset(enum bms_cell_type type)
{
    int ret;

    bms_init_config(&bms, type, new_capacity);

    ret = data_objects_bms_ic_configure(bms.ic_dev, &bms.ic_conf, BMS_IC_CONF_ALL);

    if (ret > 0) {
        if (data_objects_capture_temperature_config() != 0) {
            return -EINVAL;
        }
        data_objects_storage_save_queued(true);
    }

    // Always return 1 in case of success, as the flags returned by bms_ic_configure can be
    // confusing for end users in the App. Actually applied config can be retrieved via ThingSet.
    return ret > 0 ? 1 : ret;
}

int32_t bat_preset_nmc()
{
    return bat_preset(CELL_TYPE_NMC);
}

int32_t bat_preset_lfp()
{
    return bat_preset(CELL_TYPE_LFP);
}

int32_t bat_preset_lto()
{
    return bat_preset(CELL_TYPE_LTO);
}

void print_registers()
{
    bms_ic_debug_print_mem(bms.ic_dev);
}

void reset_device()
{
    sys_reboot(SYS_REBOOT_COLD);
}

int32_t shutdown()
{
    return bms_request_shutdown(&bms);
}

int32_t clear_thermal_shutdown()
{
    return bms_request_thermal_shutdown_clear(&bms);
}
