/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <bms/bms.h>
#include <bms/bms_common.h>

#include "helper.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>

LOG_MODULE_REGISTER(bms, CONFIG_LOG_DEFAULT_LEVEL);

#define BMS_BOARD_TEMP_VALID_MIN_DEGC (-40.0F)
#define BMS_BOARD_TEMP_VALID_MAX_DEGC 125.0F
#define BMS_THERMAL_RECOVERY_DEGC      80.0F
#define BMS_THERMAL_RECOVERY_CURRENT_A 1.0F
#define BMS_THERMAL_RECOVERY_TIME_MS   30000U
#define BMS_BOARD_TEMP_QUALIFICATION_TIMEOUT_MS 5000U
/* Permit one missed nominal poll; longer fresh-sample gaps break continuity. */
#define BMS_THERMAL_MAX_FRESH_GAP_MS   (2U * CONFIG_BMS_IC_POLLING_INTERVAL_MS)

static const float ocv_lfp[NUM_OCV_POINTS] = {
    3.392F, 3.314F, 3.309F, 3.308F, 3.304F, 3.296F, 3.283F, 3.275F, 3.271F, 3.268F, 3.265F,
    3.264F, 3.262F, 3.252F, 3.240F, 3.226F, 3.213F, 3.190F, 3.177F, 3.132F, 2.833F,
};

static const float ocv_nmc[NUM_OCV_POINTS] = {
    4.198F, 4.135F, 4.089F, 4.056F, 4.026F, 3.993F, 3.962F, 3.924F, 3.883F, 3.858F, 3.838F,
    3.819F, 3.803F, 3.787F, 3.764F, 3.745F, 3.726F, 3.702F, 3.684F, 3.588F, 2.800F,
};

// Source: DOI:10.3390/batteries5010031 (https://www.mdpi.com/2313-0105/5/1/31)
static const float ocv_lto[NUM_OCV_POINTS] = {
    2.800F, 2.513F, 2.458F, 2.415F, 2.376F, 2.340F, 2.309F, 2.282F, 2.259F, 2.240F, 2.224F,
    2.210F, 2.198F, 2.187F, 2.177F, 2.166F, 2.154F, 2.141F, 2.125F, 2.105F, 2.000F,
};

static const float soc_default[NUM_OCV_POINTS] = {
    100.0F, 95.0F, 90.0F, 85.0F, 80.0F, 75.0F, 70.0F, 65.0F, 60.0F, 55.0F, 50.0F,
    45.0F,  40.0F, 35.0F, 30.0F, 25.0F, 20.0F, 15.0F, 10.0F, 5.0F,  0.0F,
};

// actually used OCV vs. SOC curve
float ocv_points[NUM_OCV_POINTS] = { 0 };
float soc_points[NUM_OCV_POINTS] = { 0 };

static void async_command_init(struct bms_async_command_status *command)
{
    atomic_set(&command->state, BMS_ASYNC_COMMAND_IDLE);
    atomic_clear(&command->request_id);
    atomic_clear(&command->completed_id);
    atomic_set(&command->result, -ENODATA);
    atomic_clear(&command->rejection_reason);
}

static int32_t async_command_request(struct bms_async_command_status *command)
{
    atomic_val_t current_id;
    atomic_val_t next_id;

    if (!atomic_cas(&command->state, BMS_ASYNC_COMMAND_IDLE,
                    BMS_ASYNC_COMMAND_SUBMITTING)) {
        atomic_set(&command->rejection_reason, -EBUSY);
        return -EBUSY;
    }

    current_id = atomic_get(&command->request_id);
    next_id = current_id <= 0 || current_id >= INT32_MAX ? 1 : current_id + 1;
    atomic_set(&command->request_id, next_id);
    atomic_set(&command->result, -EINPROGRESS);
    atomic_clear(&command->rejection_reason);
    atomic_set(&command->state, BMS_ASYNC_COMMAND_PENDING);

    return (int32_t)next_id;
}

static bool async_command_begin(struct bms_async_command_status *command,
                                uint32_t *request_id)
{
    if (!atomic_cas(&command->state, BMS_ASYNC_COMMAND_PENDING,
                    BMS_ASYNC_COMMAND_EXECUTING)) {
        return false;
    }

    *request_id = (uint32_t)atomic_get(&command->request_id);
    return true;
}

static void async_command_complete(struct bms_async_command_status *command,
                                   uint32_t request_id, int result,
                                   int rejection_reason)
{
    atomic_set(&command->result, result);
    atomic_set(&command->rejection_reason, rejection_reason);
    atomic_set(&command->completed_id, (atomic_val_t)request_id);
    atomic_set(&command->state, BMS_ASYNC_COMMAND_IDLE);
}

void bms_init_runtime(struct bms_context *bms)
{
    bms_temp_monitor_init(&bms->temp_monitor);
    bms->latched_error_flags = 0U;
    bms->warning_flags = 0U;
    bms->thermal_recovery_ms = 0U;
    bms->last_temperature_update_ms = 0U;
    bms->thermal_recovery_start_ms = 0U;
    bms->has_temperature_update_timestamp = false;
    bms->last_temperature_sample_fresh = false;
    bms->thermal_recovery_tracking = false;
    atomic_clear(&bms->thermal_clear_rejected_reasons);
    bms->temperatures_fresh = false;
    bms->last_fault_errno = 0;
    bms->last_shutdown_errno = 0;
    bms->board_temperatures_qualified = false;
    bms->board_temperature_qualification_tracking = false;
    bms->board_temperature_qualification_start_ms = 0U;
    bms->has_complete_snapshot = false;
    bms->soc_initialized = false;
    bms->consecutive_acquisition_failures = 0U;
    async_command_init(&bms->thermal_clear_command);
    async_command_init(&bms->shutdown_command);
}

void bms_init_config(struct bms_context *bms, enum bms_cell_type type, float nominal_capacity_Ah)
{
    bms->nominal_capacity_Ah = nominal_capacity_Ah;

    bms->chg_enable = true;
    bms->dis_enable = true;

    bms->ic_conf.auto_balancing = true;
    bms->ic_conf.bal_idle_delay = 1800;         // default: 30 minutes
    bms->ic_conf.bal_idle_current = 0.1F;       // A
    bms->ic_conf.bal_cell_voltage_diff = 0.01F; // 10 mV

#ifdef CONFIG_BMS_IC_CURRENT_MONITORING
    /* 1C should be safe for all batteries */
    bms->ic_conf.dis_oc_limit = bms->nominal_capacity_Ah;
    bms->ic_conf.chg_oc_limit = bms->nominal_capacity_Ah;

    bms->ic_conf.dis_oc_delay_ms = 320;
    bms->ic_conf.chg_oc_delay_ms = 320;

    bms->ic_conf.dis_sc_limit = bms->ic_conf.dis_oc_limit * 2;
    bms->ic_conf.dis_sc_delay_us = 200;
#endif /* CONFIG_BMS_IC_CURRENT_MONITORING */

    bms->ic_conf.dis_ut_limit = -20;
    bms->ic_conf.dis_ot_limit = 45;
    bms->ic_conf.chg_ut_limit = 0;
    bms->ic_conf.chg_ot_limit = 45;
    bms->ic_conf.temp_limit_hyst = 5;
    bms->ic_conf.fet_ot_limit = 100.0F;
    bms->ic_conf.fet_ot_recovery = 80.0F;
    bms->ic_conf.fet_ot_delay_s = 2U;

    bms->ic_conf.cell_ov_delay_ms = 2000;
    bms->ic_conf.cell_uv_delay_ms = 2000;

    bms->ocv_points = ocv_points;
    bms->soc_points = soc_points;

    memcpy(soc_points, soc_default, sizeof(soc_points));

    switch (type) {
        case CELL_TYPE_LFP:
            bms->ic_conf.cell_ov_limit = 3.80F;
            bms->ic_conf.cell_chg_voltage_limit = 3.55F;
            bms->ic_conf.cell_ov_reset = 3.40F;
            bms->ic_conf.bal_cell_voltage_min = 3.30F;
            bms->ic_conf.cell_uv_reset = 3.10F;
            bms->ic_conf.cell_dis_voltage_limit = 2.80F;
            /*
             * most cells survive even 2.0V, but we should keep some margin for further
             * self-discharge
             */
            bms->ic_conf.cell_uv_limit = 2.50F;
            memcpy(ocv_points, ocv_lfp, sizeof(ocv_points));
            break;
        case CELL_TYPE_NMC:
            bms->ic_conf.cell_ov_limit = 4.25F;
            bms->ic_conf.cell_chg_voltage_limit = 4.20F;
            bms->ic_conf.cell_ov_reset = 4.05F;
            bms->ic_conf.bal_cell_voltage_min = 3.80F;
            bms->ic_conf.cell_uv_reset = 3.50F;
            bms->ic_conf.cell_dis_voltage_limit = 3.20F;
            bms->ic_conf.cell_uv_limit = 3.00F;
            memcpy(ocv_points, ocv_nmc, sizeof(ocv_points));
            break;
        case CELL_TYPE_LTO:
            bms->ic_conf.cell_ov_limit = 2.85F;
            bms->ic_conf.cell_chg_voltage_limit = 2.80F;
            bms->ic_conf.cell_ov_reset = 2.70F;
            bms->ic_conf.bal_cell_voltage_min = 2.50F;
            bms->ic_conf.cell_uv_reset = 2.10F;
            bms->ic_conf.cell_dis_voltage_limit = 2.00F;
            bms->ic_conf.cell_uv_limit = 1.90F;
            memcpy(ocv_points, ocv_lto, sizeof(ocv_points));
            break;
    }

    bms->ic_conf.pchg_start_voltage = bms->ic_conf.cell_dis_voltage_limit;
    bms->ic_conf.pchg_stop_voltage = bms->ic_conf.cell_uv_reset;

    /* trigger alert for all possible errors by default */
    bms->ic_conf.alert_mask = BMS_ERR_ALL;
}

static bool set_switches_checked(struct bms_context *bms, uint8_t switches, bool enable)
{
    int ret = bms_ic_set_switches(bms->ic_dev, switches, enable);

    if (ret < 0) {
        LOG_ERR("Power path command failed (switches 0x%02x, enable %d, err %d)",
                switches, enable, ret);
        (void)bms_fail_closed(bms, BMS_ERR_POWER_PATH_FAILURE, ret);
        return false;
    }

    return true;
}

__weak void bms_state_machine(struct bms_context *bms)
{
    switch (bms->state) {
        case BMS_STATE_OFF:
            if (bms_dis_allowed(bms)) {
                if (!set_switches_checked(bms, BMS_SWITCH_DIS, true)) {
                    break;
                }
                bms->state = BMS_STATE_DIS;
                LOG_INF("OFF -> DIS (error flags: 0x%08x)", bms->ic_data.error_flags);
            }
            else if (bms_chg_allowed(bms)) {
                if (!set_switches_checked(bms, BMS_SWITCH_CHG, true)) {
                    break;
                }
                bms->state = BMS_STATE_CHG;
                LOG_INF("OFF -> CHG (error flags: 0x%08x)", bms->ic_data.error_flags);
            }
            break;
        case BMS_STATE_CHG:
            if (!bms_chg_allowed(bms)) {
                /* DIS switch may be on because of ideal diode control */
                if (!set_switches_checked(bms, BMS_SWITCH_CHG | BMS_SWITCH_DIS,
                                          false)) {
                    break;
                }
                bms->state = BMS_STATE_OFF;
                LOG_INF("CHG -> OFF (error flags: 0x%08x)", bms->ic_data.error_flags);
            }
            else if (bms_dis_allowed(bms)) {
                if (!set_switches_checked(bms, BMS_SWITCH_DIS, true)) {
                    break;
                }
                bms->state = BMS_STATE_NORMAL;
                LOG_INF("CHG -> NORMAL (error flags: 0x%08x)", bms->ic_data.error_flags);
            }
#ifndef CONFIG_BMS_IC_BQ769X2 /* bq769x2 has built-in ideal diode control */
            else {
                /* ideal diode control for discharge MOSFET (with hysteresis) */
                if (bms->ic_data.current > 0.5F) {
                    (void)set_switches_checked(bms, BMS_SWITCH_DIS, true);
                }
                else if (bms->ic_data.current < 0.1F) {
                    (void)set_switches_checked(bms, BMS_SWITCH_DIS, false);
                }
            }
#endif
            break;
        case BMS_STATE_DIS:
            if (!bms_dis_allowed(bms)) {
                /* CHG_FET may be on because of ideal diode control */
                if (!set_switches_checked(bms, BMS_SWITCH_DIS | BMS_SWITCH_CHG,
                                          false)) {
                    break;
                }
                bms->state = BMS_STATE_OFF;
                LOG_INF("DIS -> OFF (error flags: 0x%08x)", bms->ic_data.error_flags);
            }
            else if (bms_chg_allowed(bms)) {
                if (!set_switches_checked(bms, BMS_SWITCH_CHG, true)) {
                    break;
                }
                bms->state = BMS_STATE_NORMAL;
                LOG_INF("DIS -> NORMAL (error flags: 0x%08x)", bms->ic_data.error_flags);
            }
#ifndef CONFIG_BMS_IC_BQ769X2 /* bq769x2 has built-in ideal diode control */
            else {
                /* ideal diode control for charge MOSFET (with hysteresis) */
                if (bms->ic_data.current < -0.5F) {
                    (void)set_switches_checked(bms, BMS_SWITCH_CHG, true);
                }
                else if (bms->ic_data.current > -0.1F) {
                    (void)set_switches_checked(bms, BMS_SWITCH_CHG, false);
                }
            }
#endif
            break;
        case BMS_STATE_NORMAL:
            if (!bms_dis_allowed(bms) && !bms_chg_allowed(bms)) {
                if (!set_switches_checked(bms, BMS_SWITCH_DIS | BMS_SWITCH_CHG,
                                          false)) {
                    break;
                }
                bms->state = BMS_STATE_OFF;
                LOG_INF("NORMAL -> OFF (error flags: 0x%08x)",
                        bms->ic_data.error_flags);
            }
            else if (!bms_dis_allowed(bms)) {
                if (!set_switches_checked(bms, BMS_SWITCH_DIS, false)) {
                    break;
                }
                bms->state = BMS_STATE_CHG;
                LOG_INF("NORMAL -> CHG (error flags: 0x%08x)", bms->ic_data.error_flags);
            }
            else if (!bms_chg_allowed(bms)) {
                if (!set_switches_checked(bms, BMS_SWITCH_CHG, false)) {
                    break;
                }
                bms->state = BMS_STATE_DIS;
                LOG_INF("NORMAL -> DIS (error flags: 0x%08x)", bms->ic_data.error_flags);
            }
            break;
        case BMS_STATE_SHUTDOWN:
            /* do nothing and wait until shutdown is completed */
            break;
    }
}

int bms_shutdown(struct bms_context *bms)
{
    int ret;
    int chg_ret;

    if (bms == NULL) {
        return -EINVAL;
    }

    LOG_DBG("BMS shutdown requested: state=%d", bms->state);

    ret = bms_ic_set_switches(bms->ic_dev, BMS_SWITCH_DIS, false);
    chg_ret = bms_ic_set_switches(bms->ic_dev, BMS_SWITCH_CHG, false);
    bms->state = BMS_STATE_SHUTDOWN;
    bms->last_shutdown_errno = ret < 0 ? ret : chg_ret;

    return bms->last_shutdown_errno;
}

int bms_fail_closed(struct bms_context *bms, uint32_t error_flag, int fault_errno)
{
    if (bms == NULL || fault_errno >= 0) {
        return -EINVAL;
    }

    bms->latched_error_flags |= error_flag;
    bms->last_fault_errno = fault_errno;

    LOG_ERR("Fail-closed: flags=0x%08x errno=%d", error_flag, fault_errno);

    return bms_shutdown(bms);
}

static void process_shutdown_command(struct bms_context *bms)
{
    uint32_t request_id;
    int result;

    if (!async_command_begin(&bms->shutdown_command, &request_id)) {
        return;
    }

    result = bms_shutdown(bms);
    async_command_complete(&bms->shutdown_command, request_id, result, 0);
}

int bms_process_measurement_cycle(struct bms_context *bms, int acquisition_result,
                                  uint32_t now_ms)
{
    int fault_errno;

    if (bms == NULL) {
        return -EINVAL;
    }

    process_shutdown_command(bms);
    bms_temperature_update(bms, acquisition_result == 0, now_ms);

    if (bms->latched_error_flags & BMS_ERR_COMMUNICATION_FAILURE) {
        return -ESHUTDOWN;
    }

    if (acquisition_result != 0) {
        fault_errno = acquisition_result < 0 ? acquisition_result : -EIO;
        if (bms->consecutive_acquisition_failures < UINT32_MAX) {
            bms->consecutive_acquisition_failures++;
        }

        if (bms->consecutive_acquisition_failures
            >= CONFIG_BMS_COMPLETE_ACQUISITION_FAILURE_LIMIT) {
            (void)bms_fail_closed(bms, BMS_ERR_COMMUNICATION_FAILURE, fault_errno);
        }

        return fault_errno;
    }

    bms->has_complete_snapshot = true;
    bms->consecutive_acquisition_failures = 0U;

    if (!bms->soc_initialized) {
        bms_soc_reset(bms, -1);
        bms->soc_initialized = true;
    }
    else {
        bms_soc_update(bms);
    }

    if (!bms->board_temperatures_qualified) {
        return -EAGAIN;
    }

    bms_state_machine(bms);
    return 0;
}

bool bms_chg_error(uint32_t error_flags)
{
    return error_flags
           & (BMS_ERR_CELL_OVERVOLTAGE | BMS_ERR_CHG_OVERCURRENT | BMS_ERR_OPEN_WIRE
              | BMS_ERR_CHG_UNDERTEMP | BMS_ERR_CHG_OVERTEMP | BMS_ERR_INT_OVERTEMP
              | BMS_ERR_CELL_FAILURE | BMS_ERR_CHG_OFF | BMS_ERR_FET_OVERTEMP
              | BMS_ERR_TEMP_SENSOR_FAILURE | BMS_ERR_TEMP_CONFIG_FAILURE
              | BMS_ERR_POWER_PATH_FAILURE | BMS_ERR_COMMUNICATION_FAILURE);
}

bool bms_dis_error(uint32_t error_flags)
{
    return error_flags
           & (BMS_ERR_CELL_UNDERVOLTAGE | BMS_ERR_SHORT_CIRCUIT | BMS_ERR_DIS_OVERCURRENT
              | BMS_ERR_OPEN_WIRE | BMS_ERR_DIS_UNDERTEMP | BMS_ERR_DIS_OVERTEMP
              | BMS_ERR_INT_OVERTEMP | BMS_ERR_CELL_FAILURE | BMS_ERR_DIS_OFF
              | BMS_ERR_FET_OVERTEMP | BMS_ERR_TEMP_SENSOR_FAILURE
              | BMS_ERR_TEMP_CONFIG_FAILURE | BMS_ERR_POWER_PATH_FAILURE
              | BMS_ERR_COMMUNICATION_FAILURE);
}

uint32_t bms_effective_error_flags(const struct bms_context *bms)
{
    return bms->ic_data.error_flags | bms->latched_error_flags;
}

static bool valid_board_temperature(float temperature)
{
    return isfinite(temperature) && temperature >= BMS_BOARD_TEMP_VALID_MIN_DEGC
           && temperature <= BMS_BOARD_TEMP_VALID_MAX_DEGC;
}

static bool board_temperatures_valid(const struct bms_context *bms)
{
    bool valid = true;

#ifdef CONFIG_BMS_IC_SWITCHES
    valid = valid && valid_board_temperature(bms->ic_data.mosfet_temp);
#endif
#ifdef CONFIG_BMS_IC_SHUNT_TEMP
    valid = valid && valid_board_temperature(bms->ic_data.shunt_temp);
#endif

    return valid;
}

static bool board_temperatures_cool(const struct bms_context *bms)
{
    bool temperatures_cool = true;

#ifdef CONFIG_BMS_IC_SWITCHES
    temperatures_cool =
        temperatures_cool && bms->ic_data.mosfet_temp < BMS_THERMAL_RECOVERY_DEGC;
#endif
#ifdef CONFIG_BMS_IC_SHUNT_TEMP
    temperatures_cool =
        temperatures_cool && bms->ic_data.shunt_temp < BMS_THERMAL_RECOVERY_DEGC;
#endif

    return temperatures_cool;
}

static bool pack_current_is_low(const struct bms_context *bms)
{
    bool current_is_low = false;

#ifdef CONFIG_BMS_IC_CURRENT_MONITORING
    current_is_low = fabsf(bms->ic_data.current) < BMS_THERMAL_RECOVERY_CURRENT_A;
#endif

    return current_is_low;
}

uint32_t bms_thermal_clear_block_reasons(const struct bms_context *bms)
{
    uint32_t reasons = 0U;

    if (bms == NULL) {
        return UINT32_MAX;
    }

    if (!(bms->latched_error_flags
          & (BMS_ERR_FET_OVERTEMP | BMS_ERR_TEMP_SENSOR_FAILURE))) {
        reasons |= BMS_THERMAL_CLEAR_BLOCK_NO_LATCH;
    }
    if (!bms->temperatures_fresh) {
        reasons |= BMS_THERMAL_CLEAR_BLOCK_STALE_TEMPERATURE;
    }
    if (!board_temperatures_valid(bms)) {
        reasons |= BMS_THERMAL_CLEAR_BLOCK_INVALID_TEMPERATURE;
    }
    if (!board_temperatures_cool(bms)) {
        reasons |= BMS_THERMAL_CLEAR_BLOCK_HOT;
    }
    if (!pack_current_is_low(bms)) {
        reasons |= BMS_THERMAL_CLEAR_BLOCK_CURRENT;
    }
    if (bms->thermal_recovery_ms < BMS_THERMAL_RECOVERY_TIME_MS) {
        reasons |= BMS_THERMAL_CLEAR_BLOCK_RECOVERY_TIME;
    }

    return reasons;
}

static bool thermal_recovery_eligible(const struct bms_context *bms)
{
    return (bms_thermal_clear_block_reasons(bms)
            & ~BMS_THERMAL_CLEAR_BLOCK_RECOVERY_TIME)
           == 0U;
}

void bms_temperature_update(struct bms_context *bms, bool temperatures_fresh,
                            uint32_t now_ms)
{
    uint32_t sample_gap_ms = 0U;
    bool continuous_fresh = false;

    if (bms->has_temperature_update_timestamp) {
        sample_gap_ms = now_ms - bms->last_temperature_update_ms;
        continuous_fresh =
            temperatures_fresh && bms->last_temperature_sample_fresh
            && sample_gap_ms <= BMS_THERMAL_MAX_FRESH_GAP_MS;
    }

    bms->last_temperature_update_ms = now_ms;
    bms->has_temperature_update_timestamp = true;
    bms->last_temperature_sample_fresh = temperatures_fresh;
    bms->temperatures_fresh = temperatures_fresh;
    bms_temp_monitor_update(&bms->temp_monitor, bms->ic_data.cell_temps,
                            bms->ic_data.used_thermistors, temperatures_fresh,
                            continuous_fresh ? sample_gap_ms : 0U);
    bms->warning_flags =
        bms->temp_monitor.overtemp_mask | bms->temp_monitor.disconnected_latched_mask;

    if (bms->ic_data.error_flags & BMS_ERR_FET_OVERTEMP) {
        bms->latched_error_flags |= BMS_ERR_FET_OVERTEMP;
    }

    if (!bms->board_temperatures_qualified) {
        if (temperatures_fresh && board_temperatures_valid(bms)) {
            uint32_t qualification_ms =
                bms->board_temperature_qualification_tracking
                    ? now_ms - bms->board_temperature_qualification_start_ms
                    : 0U;

            bms->board_temperatures_qualified = true;
            bms->board_temperature_qualification_tracking = false;
            LOG_INF("Board temperatures qualified after %u ms", qualification_ms);
        }
        else if (temperatures_fresh) {
            if (!bms->board_temperature_qualification_tracking) {
                bms->board_temperature_qualification_tracking = true;
                bms->board_temperature_qualification_start_ms = now_ms;
                LOG_WRN("Board temperatures not ready; holding BMS OFF for up to %u ms",
                        BMS_BOARD_TEMP_QUALIFICATION_TIMEOUT_MS);
            }
            else if (!(bms->latched_error_flags & BMS_ERR_TEMP_SENSOR_FAILURE)
                     && now_ms - bms->board_temperature_qualification_start_ms
                            >= BMS_BOARD_TEMP_QUALIFICATION_TIMEOUT_MS) {
                bms->latched_error_flags |= BMS_ERR_TEMP_SENSOR_FAILURE;
                LOG_ERR("Board temperature qualification failed after %u ms",
                        BMS_BOARD_TEMP_QUALIFICATION_TIMEOUT_MS);
            }
        }
    }
    else if (temperatures_fresh && !board_temperatures_valid(bms)) {
        bms->latched_error_flags |= BMS_ERR_TEMP_SENSOR_FAILURE;
    }

    if (thermal_recovery_eligible(bms)) {
        if (!bms->thermal_recovery_tracking || !continuous_fresh) {
            bms->thermal_recovery_tracking = true;
            bms->thermal_recovery_start_ms = now_ms;
            bms->thermal_recovery_ms = 0U;
        }
        else if (bms->thermal_recovery_ms < BMS_THERMAL_RECOVERY_TIME_MS) {
            bms->thermal_recovery_ms =
                MIN(now_ms - bms->thermal_recovery_start_ms,
                    BMS_THERMAL_RECOVERY_TIME_MS);
        }
    }
    else {
        bms->thermal_recovery_tracking = false;
        bms->thermal_recovery_ms = 0U;
    }

    uint32_t request_id;
    if (async_command_begin(&bms->thermal_clear_command, &request_id)) {
        uint32_t blocked_reasons = bms_thermal_clear_block_reasons(bms);
        int result = bms_clear_thermal_shutdown(bms);
        int rejection_reason = result == -EBUSY ? result : 0;

        atomic_set(&bms->thermal_clear_rejected_reasons,
                   result == -EBUSY ? (atomic_val_t)blocked_reasons : 0);
        async_command_complete(&bms->thermal_clear_command, request_id, result,
                               rejection_reason);
    }
}

int bms_clear_thermal_shutdown(struct bms_context *bms)
{
    if (!thermal_recovery_eligible(bms)) {
        bms->thermal_recovery_tracking = false;
        bms->thermal_recovery_start_ms = 0U;
        bms->thermal_recovery_ms = 0U;
        return -EBUSY;
    }

    if (bms->thermal_recovery_ms < BMS_THERMAL_RECOVERY_TIME_MS) {
        return -EBUSY;
    }

    bms->latched_error_flags &=
        ~(BMS_ERR_FET_OVERTEMP | BMS_ERR_TEMP_SENSOR_FAILURE);
    bms->thermal_recovery_tracking = false;
    bms->thermal_recovery_start_ms = 0U;
    bms->thermal_recovery_ms = 0U;

    return 0;
}

int32_t bms_request_thermal_shutdown_clear(struct bms_context *bms)
{
    if (bms == NULL) {
        return -EINVAL;
    }

    int32_t request_id = async_command_request(&bms->thermal_clear_command);

    if (request_id > 0) {
        atomic_clear(&bms->thermal_clear_rejected_reasons);
    }

    return request_id;
}

int32_t bms_request_shutdown(struct bms_context *bms)
{
    if (bms == NULL) {
        return -EINVAL;
    }

    return async_command_request(&bms->shutdown_command);
}

int bms_validate_temperature_config(const struct bms_context *bms)
{
    int ret;

    if (bms == NULL) {
        return -EINVAL;
    }

    ret = bms_temp_monitor_validate_config(&bms->temp_monitor.config);
    if (ret != 0) {
        return ret;
    }

    if (!isfinite(bms->ic_conf.dis_ot_limit)
        || !isfinite(bms->ic_conf.dis_ut_limit)
        || !isfinite(bms->ic_conf.chg_ot_limit)
        || !isfinite(bms->ic_conf.chg_ut_limit)
        || !isfinite(bms->ic_conf.temp_limit_hyst)
        || bms->ic_conf.dis_ot_limit < 0.0F
        || bms->ic_conf.dis_ot_limit > 120.0F
        || bms->ic_conf.chg_ot_limit < 0.0F
        || bms->ic_conf.chg_ot_limit > 120.0F
        || bms->ic_conf.dis_ut_limit < -40.0F
        || bms->ic_conf.dis_ut_limit > 100.0F
        || bms->ic_conf.chg_ut_limit < -40.0F
        || bms->ic_conf.chg_ut_limit > 100.0F
        || bms->ic_conf.temp_limit_hyst < 1.0F
        || bms->ic_conf.temp_limit_hyst > 20.0F
        || bms->ic_conf.dis_ot_limit < bms->ic_conf.dis_ut_limit + 20.0F
        || bms->ic_conf.chg_ot_limit < bms->ic_conf.chg_ut_limit + 20.0F) {
        return -EINVAL;
    }

    if (!isfinite(bms->ic_conf.fet_ot_limit) || !isfinite(bms->ic_conf.fet_ot_recovery) ||
        truncf(bms->ic_conf.fet_ot_limit) != bms->ic_conf.fet_ot_limit ||
        truncf(bms->ic_conf.fet_ot_recovery) != bms->ic_conf.fet_ot_recovery ||
        bms->ic_conf.fet_ot_limit < 80.0F || bms->ic_conf.fet_ot_limit > 120.0F ||
        bms->ic_conf.fet_ot_recovery < 60.0F ||
        bms->ic_conf.fet_ot_recovery > bms->ic_conf.fet_ot_limit - 10.0F ||
        bms->ic_conf.fet_ot_delay_s < 1U || bms->ic_conf.fet_ot_delay_s > 10U) {
        return -EINVAL;
    }

    return 0;
}

int bms_startup_configure(struct bms_context *bms)
{
    int ret;

    if (bms == NULL) {
        return -EINVAL;
    }

    /*
     * Establish a known-off command baseline before any configuration write. Configuration does
     * not enable FETs, so this baseline remains valid if a later redundant shutdown command fails.
     */
    ret = bms_shutdown(bms);
    if (ret < 0) {
        bms->latched_error_flags |= BMS_ERR_TEMP_CONFIG_FAILURE;
        bms->last_fault_errno = ret;
        return ret;
    }

    ret = bms_validate_temperature_config(bms);

    if (ret == 0) {
        ret = bms_ic_configure(bms->ic_dev, &bms->ic_conf, BMS_IC_CONF_ALL);
    }

    if (ret < 0) {
        (void)bms_fail_closed(bms, BMS_ERR_TEMP_CONFIG_FAILURE, ret);
        return ret;
    }

    bms->state = BMS_STATE_OFF;
    return 0;
}

int bms_startup(struct bms_context *bms)
{
    int ret;
    int shutdown_ret;

    if (bms == NULL) {
        return -EINVAL;
    }

    LOG_INF("BMS startup: activating IC");

    ret = bms_ic_set_mode(bms->ic_dev, BMS_IC_MODE_ACTIVE);
    LOG_INF("BMS startup: activate result=%d", ret);
    if (ret < 0) {
        shutdown_ret =
            bms_fail_closed(bms, BMS_ERR_TEMP_CONFIG_FAILURE, ret);
        return shutdown_ret < 0 ? shutdown_ret : ret;
    }

    ret = bms_startup_configure(bms);
    LOG_INF("BMS startup: configure result=%d", ret);
    return ret;
}

int bms_temp_config_migrate(struct bms_context *bms, uint16_t stored_version)
{
    if (bms == NULL) {
        return -EINVAL;
    }

    if (stored_version != BMS_TEMP_CONFIG_VERSION) {
        bms_temp_monitor_init(&bms->temp_monitor);
        bms->ic_conf.fet_ot_limit = 100.0F;
        bms->ic_conf.fet_ot_recovery = 80.0F;
        bms->ic_conf.fet_ot_delay_s = 2U;
    }

    return bms_validate_temperature_config(bms);
}

bool bms_chg_allowed(struct bms_context *bms)
{
    return !bms_chg_error(bms_effective_error_flags(bms) & ~BMS_ERR_CHG_OFF) && !bms->full
           && bms->chg_enable;
}

bool bms_dis_allowed(struct bms_context *bms)
{
    return !bms_dis_error(bms_effective_error_flags(bms) & ~BMS_ERR_DIS_OFF) && !bms->empty
           && bms->dis_enable;
}
