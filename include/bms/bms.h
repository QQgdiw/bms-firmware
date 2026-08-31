/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_BMS_BMS_H_
#define ZEPHYR_BMS_BMS_H_

/**
 * @file
 * @brief Battery Management System (BMS) high-level API
 */

#ifdef __cplusplus
extern "C" {
#endif

#include <drivers/bms_ic.h>

#include "bms_common.h"
#include "temp_monitor.h"

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/sys/atomic.h>

/* fixed number of OCV vs. SOC points */
#define NUM_OCV_POINTS 21
#define BMS_TEMP_CONFIG_VERSION 1U

/**
 * Possible BMS states
 */
enum bms_state
{
    BMS_STATE_OFF,      ///< Off state (charging and discharging disabled)
    BMS_STATE_CHG,      ///< Charging state (discharging disabled)
    BMS_STATE_DIS,      ///< Discharging state (charging disabled)
    BMS_STATE_NORMAL,   ///< Normal operating mode (both charging and discharging enabled)
    BMS_STATE_SHUTDOWN, ///< BMS starting shutdown sequence
};

/**
 * Internal lifecycle of a serialized asynchronous safety command.
 */
enum bms_async_command_state
{
    BMS_ASYNC_COMMAND_IDLE,
    BMS_ASYNC_COMMAND_SUBMITTING,
    BMS_ASYNC_COMMAND_PENDING,
    BMS_ASYNC_COMMAND_EXECUTING,
};

/**
 * Correlatable request and completion telemetry for an asynchronous safety command.
 */
struct bms_async_command_status
{
    atomic_t state;
    atomic_t request_id;
    atomic_t completed_id;
    atomic_t result;
    atomic_t rejection_reason;
};

/**
 * Machine-readable reasons that prevent a thermal shutdown clear.
 */
enum bms_thermal_clear_block_reason
{
    BMS_THERMAL_CLEAR_BLOCK_NO_LATCH = 1U << 0,
    BMS_THERMAL_CLEAR_BLOCK_STALE_TEMPERATURE = 1U << 1,
    BMS_THERMAL_CLEAR_BLOCK_INVALID_TEMPERATURE = 1U << 2,
    BMS_THERMAL_CLEAR_BLOCK_HOT = 1U << 3,
    BMS_THERMAL_CLEAR_BLOCK_CURRENT = 1U << 4,
    BMS_THERMAL_CLEAR_BLOCK_RECOVERY_TIME = 1U << 5,
};

/**
 * Battery cell types
 */
enum bms_cell_type
{
    CELL_TYPE_LFP, ///< LiFePO4 Li-ion cells (3.3 V nominal)
    CELL_TYPE_NMC, ///< NMC/Graphite Li-ion cells (3.7 V nominal)
    CELL_TYPE_LTO, ///< NMC/Titanate (2.4 V nominal)
};

/**
 * Battery Management System context information
 */
struct bms_context
{
    /** Current state of the battery */
    enum bms_state state;

    /** Manual enable/disable setting for charging */
    bool chg_enable;
    /** Manual enable/disable setting for discharging */
    bool dis_enable;

    /** CV charging to cell_chg_voltage_limit finished */
    bool full;
    /** Battery is discharged below cell_dis_voltage_limit */
    bool empty;

    /** Calculated State of Charge (%) */
    float soc;

    /** Nominal capacity of battery pack (Ah) */
    float nominal_capacity_Ah;

    /**
     * Pointer to an array containing the Open Circuit Voltage of the cell vs. SOC. The array
     * must be spaced the same as the soc_points.
     */
    float *ocv_points;

    /** Pointer to an array containing the State of Charge points for the OCV. */
    float *soc_points;

    /** BMS IC device pointer */
    const struct device *ic_dev;

    /** BMS IC configuration applied during start-up. */
    struct bms_ic_conf ic_conf;

    /** BMS IC data read from the device. */
    struct bms_ic_data ic_data;

    /** External temperature probe monitoring state. */
    struct bms_temp_monitor temp_monitor;
    /** Severe errors that require explicit manual recovery. */
    uint32_t latched_error_flags;
    /** Non-fatal warning telemetry. */
    uint32_t warning_flags;
    /** Time spent continuously inside the thermal recovery envelope. */
    uint32_t thermal_recovery_ms;
    /** Monotonic timestamp of the latest temperature update attempt. */
    uint32_t last_temperature_update_ms;
    /** Monotonic timestamp at which the current thermal recovery interval began. */
    uint32_t thermal_recovery_start_ms;
    /** Whether last_temperature_update_ms contains a prior sample timestamp. */
    bool has_temperature_update_timestamp;
    /** Whether the immediately previous temperature sample was fresh. */
    bool last_temperature_sample_fresh;
    /** Whether a continuous eligible recovery interval is active. */
    bool thermal_recovery_tracking;
    /** Blocking-condition snapshot captured for the most recent rejected clear. */
    atomic_t thermal_clear_rejected_reasons;
    /** Freshness of the on-board temperature values used for thermal recovery. */
    bool temperatures_fresh;
    /** Thermal-clear request serialized at the temperature update boundary. */
    struct bms_async_command_status thermal_clear_command;
    /** User shutdown request serialized by the main-loop measurement boundary. */
    struct bms_async_command_status shutdown_command;
    /** Original errno that initiated the most recent fail-closed transition. */
    int32_t last_fault_errno;
    /** Result of the most recent checked power-path shutdown command. */
    int32_t last_shutdown_errno;
    /** Board temperature channels have produced at least one valid complete sample. */
    bool board_temperatures_qualified;
    /** Startup board-temperature qualification timer is active. */
    bool board_temperature_qualification_tracking;
    /** Monotonic start time of startup board-temperature qualification. */
    uint32_t board_temperature_qualification_start_ms;
    /** At least one complete BMS_IC_DATA_ALL snapshot has been accepted. */
    bool has_complete_snapshot;
    /** SOC has been initialized from the first complete snapshot. */
    bool soc_initialized;
    /** Consecutive failed complete acquisitions since the last success. */
    uint32_t consecutive_acquisition_failures;
};

/**
 * Initialize runtime safety state once during application startup.
 *
 * @param bms Pointer to BMS object.
 */
void bms_init_runtime(struct bms_context *bms);

/**
 * Initialization of struct bms_ic_conf with typical default values for the given cell type.
 *
 * @param bms Pointer to BMS object.
 * @param type One of enum CellType (defined as int so that it can be set via Kconfig).
 * @param capacity_Ah Nominal capacity of the battery pack.
 */
void bms_init_config(struct bms_context *bms, enum bms_cell_type type, float capacity_Ah);

/**
 * Main BMS state machine
 *
 * @param bms Pointer to BMS object.
 */
void bms_state_machine(struct bms_context *bms);

/**
 * Request both MOSFETs off and enter the shutdown state.
 *
 * @param bms Pointer to BMS object.
 *
 * @returns 0 if both switch-off commands were delivered, otherwise the first negative errno.
 *          SHUTDOWN stops the state machine even when command delivery fails; it is not a physical
 *          FET readback confirmation.
 */
int bms_shutdown(struct bms_context *bms);

/**
 * Latch a fatal software error and enter the checked shutdown path.
 *
 * @param bms BMS context.
 * @param error_flag Software error flag identifying the failed operation.
 * @param fault_errno Original negative errno that initiated fail-closed handling.
 * @return Result of commanding both power paths off.
 */
int bms_fail_closed(struct bms_context *bms, uint32_t error_flag, int fault_errno);

/**
 * Process one complete BMS acquisition result at the control boundary.
 *
 * Failed or stale acquisitions update freshness only and never run SOC or the
 * normal state machine. The first successful complete snapshot initializes SOC.
 *
 * @param bms BMS context.
 * @param acquisition_result Result of BMS_IC_DATA_ALL (zero on success).
 * @param now_ms Current monotonic timestamp in milliseconds.
 * @return 0 when the fresh snapshot was processed, the acquisition errno on
 *         failure, or -ESHUTDOWN after a communication fault has latched.
 */
int bms_process_measurement_cycle(struct bms_context *bms, int acquisition_result,
                                  uint32_t now_ms);

/**
 * Update SOC based on most recent current measurement
 *
 * Function should be called each time after a new current measurement was obtained.
 *
 * @param bms Pointer to BMS object.
 */
void bms_soc_update(struct bms_context *bms);

/**
 * Reset SOC to specified value or calculate based on average cell open circuit voltage
 *
 * @param bms Pointer to BMS object.
 * @param percent 0-100 %, -1 for calculation based on OCV
 */
void bms_soc_reset(struct bms_context *bms, int percent);

/**
 * Charging error flags check
 *
 * @returns true if any charging error flag is set
 */
bool bms_chg_error(uint32_t error_flags);

/**
 * Discharging error flags check
 *
 * @returns true if any discharging error flag is set
 */
bool bms_dis_error(uint32_t error_flags);

/**
 * Check if charging is allowed
 *
 * @returns true if no charging error flags are set
 */
bool bms_chg_allowed(struct bms_context *bms);

/**
 * Check if discharging is allowed
 *
 * @param bms Pointer to BMS object.
 *
 * @returns true if no discharging error flags are set
 */
bool bms_dis_allowed(struct bms_context *bms);

/**
 * Combine current BMS IC errors with latched severe errors.
 */
uint32_t bms_effective_error_flags(const struct bms_context *bms);

/**
 * Update external probe warnings and severe on-board thermal protection.
 *
 * @param bms Pointer to BMS object.
 * @param temperatures_fresh Whether the current temperature sample was read successfully.
 * @param now_ms Current monotonic timestamp in milliseconds.
 */
void bms_temperature_update(struct bms_context *bms, bool temperatures_fresh,
                            uint32_t now_ms);

/**
 * Manually clear severe thermal latches after the recovery interval.
 *
 * @returns 0 on success, -EBUSY while recovery conditions are not met.
 */
int bms_clear_thermal_shutdown(struct bms_context *bms);

/**
 * Return a bit mask describing every condition that currently prevents thermal clear.
 */
uint32_t bms_thermal_clear_block_reasons(const struct bms_context *bms);

/**
 * Request thermal shutdown recovery from a concurrent command context.
 *
 * The request is consumed by bms_temperature_update(), after the latest BMS IC read has
 * completed in the main loop.
 *
 * @returns A positive request ID when accepted, or a negative errno when submission is rejected.
 */
int32_t bms_request_thermal_shutdown_clear(struct bms_context *bms);

/**
 * Request a checked power-path shutdown from a concurrent command context.
 *
 * @returns A positive request ID when accepted, or a negative errno when submission is rejected.
 */
int32_t bms_request_shutdown(struct bms_context *bms);

/**
 * Restore temperature settings added after the legacy NVM schema.
 */
int bms_temp_config_migrate(struct bms_context *bms, uint16_t stored_version);

/**
 * Validate external probe and FET overtemperature settings without hardware side effects.
 */
int bms_validate_temperature_config(const struct bms_context *bms);

/**
 * Validate and apply the complete BMS IC startup configuration.
 *
 * Any validation or hardware configuration failure shuts down both FETs and is returned
 * unchanged to the caller.
 */
int bms_startup_configure(struct bms_context *bms);

/**
 * Activate the BMS IC and apply the fail-closed startup configuration sequence.
 */
int bms_startup(struct bms_context *bms);

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_BMS_BMS_H_ */
