/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "bq769x2_interface.h"
#include "bq769x2_priv.h"
#include "bq769x2_registers.h"

#include <string.h>

#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(bq769x2_if, CONFIG_BMS_IC_LOG_LEVEL);

/*
 * Specification of max. attempts and delays for reading data from the device. Worst case command
 * IROM_SIG() takes approx 8500 us to complete according to reference manual Table 9-2.
 */
#define BQ769X2_READ_MAX_ATTEMPTS (100)
#define BQ769X2_READ_DELAY_US     (100)

#define BQ769X2_VDIV_RAW_TO_MV 10

static const uint16_t bq769x2_default_unseal_keys[] = { 0x0414, 0x3672 };
static const uint16_t bq769x2_default_full_access_keys[] = { 0xFFFF, 0xFFFF };

int bq769x2_direct_read_u1(const struct device *dev, const uint8_t reg_addr, uint8_t *value)
{
    const struct bms_ic_bq769x2_config *config = dev->config;

    int err = config->read_bytes(dev, reg_addr, value, 1);
    if (err) {
        LOG_ERR("direct_read_u1 failed");
    }

    return err;
}

int bq769x2_direct_read_u2(const struct device *dev, const uint8_t reg_addr, uint16_t *value)
{
    const struct bms_ic_bq769x2_config *config = dev->config;
    uint8_t buf[2];

    int err = config->read_bytes(dev, reg_addr, buf, 2);
    if (err) {
        LOG_ERR("direct_read_u2 failed");
    }
    else {
        *value = buf[0] | buf[1] << 8; /* little-endian byte order */
    }

    return err;
}

int bq769x2_direct_read_i2(const struct device *dev, const uint8_t reg_addr, int16_t *value)
{
    uint16_t u16;

    int err = bq769x2_direct_read_u2(dev, reg_addr, &u16);
    if (!err) {
        *value = *(int16_t *)&u16;
    }

    return err;
}

static int bq769x2_data_read(const struct device *dev, const uint16_t addr, uint8_t *bytes,
                             const size_t num_bytes)
{
    const struct bms_ic_bq769x2_config *config = dev->config;
    static uint8_t buf_data[0x20];
    int err;

    /* write the subcommand we want to read data from */
    uint8_t buf_addr[2] = { addr & 0x00FF, addr >> 8 };
    err = config->write_bytes(dev, BQ769X2_CMD_SUBCMD_LOWER, buf_addr, 2);
    if (err) {
        goto err;
    }

    /* wait until data is ready (commands need at least 50 us to complete) */
    k_usleep(50);
    int attempts = 1;
    while (true) {
        err = config->read_bytes(dev, BQ769X2_CMD_SUBCMD_LOWER, buf_data, 2);
        if (err) {
            goto err;
        }
        if (buf_addr[0] == buf_data[0] && buf_addr[1] == buf_data[1]) {
            /* processing inside chip finished */
            break;
        }
        else if (attempts >= BQ769X2_READ_MAX_ATTEMPTS) {
            LOG_ERR("Failed to read data at 0x%04X after %d attempts", addr,
                    BQ769X2_READ_MAX_ATTEMPTS);
            return -EIO;
        }
        else {
            /* try again */
            attempts++;
            k_usleep(BQ769X2_READ_DELAY_US);
        }
    }

    /* read data length */
    uint8_t data_length;
    err = config->read_bytes(dev, BQ769X2_SUBCMD_DATA_LENGTH, &data_length, 1);
    if (err) {
        goto err;
    }
    data_length = data_length - BQ769X2_SUBCMD_OVERHEAD_BYTES;
    if (err || data_length > 0x20) {
        LOG_ERR("Subcmd data length 0x%X invalid", data_length);
        return -EIO;
    }

    /* read all available data (needed for checksum calculation, may be more than num_bytes) */
    uint8_t checksum = buf_addr[0] + buf_addr[1];
    err = config->read_bytes(dev, BQ769X2_SUBCMD_DATA_START, buf_data, data_length);
    if (err) {
        goto err;
    }
    for (int i = 0; i < data_length; i++) {
        if (i < num_bytes) {
            bytes[i] = buf_data[i];
        }
        checksum += buf_data[i];
    }
    checksum = ~checksum;

    /* validate data with checksum */
    err = config->read_bytes(dev, BQ769X2_SUBCMD_DATA_CHECKSUM, buf_data, 1);
    if (err) {
        goto err;
    }
    else if (buf_data[0] != checksum) {
        LOG_ERR("Subcmd checksum incorrect: calculated 0x%X, read 0x%X", checksum, buf_data[0]);
        return -EIO;
    }

    return 0;

err:
    LOG_ERR("I2C error for data_read addr=0x%04x len=%u: %d", addr,
            (unsigned)num_bytes, err);
    return err;
}

static int bq769x2_data_write(const struct device *dev, const uint16_t addr, const uint32_t value,
                              const size_t num_bytes)
{
    const struct bms_ic_bq769x2_config *config = dev->config;
    uint8_t buf_data[4];
    int err;

    __ASSERT(num_bytes <= 4, "num_bytes 0x%X invalid", num_bytes);

    /* write the subcommand / data mem register address we want to write data to */
    uint8_t buf_addr[2] = { addr & 0x00FF, addr >> 8 };
    err = config->write_bytes(dev, BQ769X2_CMD_SUBCMD_LOWER, buf_addr, 2);
    if (err) {
        goto err;
    }

    if (num_bytes > 0) {
        /* write actual data and calculate checksum */
        uint8_t checksum = buf_addr[0] + buf_addr[1];
        for (int i = 0; i < num_bytes; i++) {
            buf_data[i] = (value >> (i * 8)) & 0x000000FF;
            checksum += buf_data[i];
        }
        checksum = ~checksum;
        err = config->write_bytes(dev, BQ769X2_SUBCMD_DATA_START, buf_data, num_bytes);
        if (err) {
            goto err;
        }

        /* write checksum and data length as one word */
        buf_data[0] = checksum;
        buf_data[1] = num_bytes + BQ769X2_SUBCMD_OVERHEAD_BYTES;
        err = config->write_bytes(dev, BQ769X2_SUBCMD_DATA_CHECKSUM, buf_data, 2);
        if (err) {
            goto err;
        }
    }

    /*
     * Add a small delay to avoid failures of subsequent read operations. Suitable value was
     * found through testing (datasheet does not mention any required delays after writing).
     */
    k_usleep(200);

    return 0;

err:
    LOG_ERR("I2C error for data_write addr=0x%04x len=%u: %d", addr, (unsigned)num_bytes, err);
    return err;
}

int bq769x2_subcmd_cmd_only(const struct device *dev, const uint16_t subcmd)
{
    __ASSERT(!BQ769X2_IS_DATA_MEM_REG_ADDR(subcmd), "invalid subcmd: 0x%x", subcmd);

    return bq769x2_data_write(dev, subcmd, 0, 0);
}

int bq769x2_subcmd_read_u1(const struct device *dev, const uint16_t subcmd, uint8_t *value)
{
    __ASSERT(!BQ769X2_IS_DATA_MEM_REG_ADDR(subcmd), "invalid subcmd: 0x%x", subcmd);

    uint8_t buf[1];

    int err = bq769x2_data_read(dev, subcmd, buf, sizeof(buf));
    if (!err) {
        *value = buf[0];
    }

    return err;
}

int bq769x2_subcmd_read_u2(const struct device *dev, const uint16_t subcmd, uint16_t *value)
{
    __ASSERT(!BQ769X2_IS_DATA_MEM_REG_ADDR(subcmd), "invalid subcmd: 0x%x", subcmd);

    uint8_t buf[2];

    int err = bq769x2_data_read(dev, subcmd, buf, sizeof(buf));
    if (!err) {
        *value = buf[0] | buf[1] << 8;
    }

    return err;
}

int bq769x2_subcmd_read_u4(const struct device *dev, const uint16_t subcmd, uint32_t *value)
{
    __ASSERT(!BQ769X2_IS_DATA_MEM_REG_ADDR(subcmd), "invalid subcmd: 0x%x", subcmd);

    uint8_t buf[4];

    int err = bq769x2_data_read(dev, subcmd, buf, sizeof(buf));
    if (!err) {
        *value = buf[0] | buf[1] << 8 | buf[2] << 16 | buf[3] << 24;
    }

    return err;
}

int bq769x2_subcmd_write_u1(const struct device *dev, const uint16_t subcmd, uint8_t value)
{
    __ASSERT(!BQ769X2_IS_DATA_MEM_REG_ADDR(subcmd), "invalid subcmd: 0x%x", subcmd);

    return bq769x2_data_write(dev, subcmd, value, 1);
}

int bq769x2_subcmd_write_u2(const struct device *dev, const uint16_t subcmd, uint16_t value)
{
    __ASSERT(!BQ769X2_IS_DATA_MEM_REG_ADDR(subcmd), "invalid subcmd: 0x%x", subcmd);

    return bq769x2_data_write(dev, subcmd, value, 2);
}

int bq769x2_subcmd_write_i2(const struct device *dev, const uint16_t subcmd, int16_t value)
{
    __ASSERT(!BQ769X2_IS_DATA_MEM_REG_ADDR(subcmd), "invalid subcmd: 0x%x", subcmd);

    return bq769x2_data_write(dev, subcmd, value, 2);
}

static int bq769x2_read_battery_status(const struct device *dev,
                                       union bq769x2_reg_bat_status *status)
{
    return bq769x2_direct_read_u2(dev, BQ769X2_CMD_BATTERY_STATUS, &status->u16);
}

/* Security keys are written as raw little-endian bytes to 0x3E then 0x3F. */
static int bq769x2_write_security_key_word(const struct device *dev, uint16_t key)
{
    const struct bms_ic_bq769x2_config *config = dev->config;
    uint8_t key_bytes[2] = { key & 0xFF, key >> 8 };

    return config->write_bytes(dev, BQ769X2_CMD_SUBCMD_LOWER, key_bytes,
                               sizeof(key_bytes));
}

static int bq769x2_write_security_key_pair(const struct device *dev,
                                           const uint16_t keys[2])
{
    int err = bq769x2_write_security_key_word(dev, keys[0]);

    if (!err) {
        k_msleep(1);
        err = bq769x2_write_security_key_word(dev, keys[1]);
    }
    return err;
}

static int bq769x2_try_default_security_unlock(const struct device *dev)
{
    union bq769x2_reg_bat_status status;
    int err = bq769x2_read_battery_status(dev, &status);

    if (err) {
        LOG_ERR("Cannot read Battery Status before security unlock: %d", err);
        return err;
    }
    if (status.SEC == BQ769X2_SECURITY_STATE_SEALED) {
        err = bq769x2_write_security_key_pair(dev, bq769x2_default_unseal_keys);
        if (err) {
            LOG_ERR("UNSEAL failed: key write error %d", err);
            return err;
        }
        k_msleep(4);
        err = bq769x2_read_battery_status(dev, &status);
        if (err || status.SEC != BQ769X2_SECURITY_STATE_UNSEALED) {
            LOG_ERR("UNSEAL failed: expected SEC=%u (err=%d SEC=%u)",
                    BQ769X2_SECURITY_STATE_UNSEALED, err, err ? 0U : status.SEC);
            return err ? err : -EIO;
        }
    }

    if (status.SEC == BQ769X2_SECURITY_STATE_FULL_ACCESS) {
        return 0;
    }
    if (status.SEC != BQ769X2_SECURITY_STATE_UNSEALED) {
        LOG_ERR("Security unlock failed: unexpected SEC=%u", status.SEC);
        return -EACCES;
    }

    err = bq769x2_write_security_key_pair(dev, bq769x2_default_full_access_keys);
    if (err) {
        LOG_ERR("FULLACCESS failed: key write error %d", err);
        return err;
    }
    k_msleep(4);
    err = bq769x2_read_battery_status(dev, &status);
    if (err || status.SEC != BQ769X2_SECURITY_STATE_FULL_ACCESS) {
        LOG_ERR("FULLACCESS failed: expected SEC=%u (err=%d SEC=%u)",
                BQ769X2_SECURITY_STATE_FULL_ACCESS, err, err ? 0U : status.SEC);
        return err ? err : -EIO;
    }

    return 0;
}

static void bq769x2_log_voltage_summary(const struct device *dev)
{
    union bq769x2_reg_bat_status status = { .u16 = 0 };
    int16_t cell_mv[6] = { 0 };
    int16_t stack_raw = 0;
    int16_t pack_raw = 0;
    int16_t ld_raw = 0;
    int err = bq769x2_read_battery_status(dev, &status);

    if (err != 0) {
        LOG_ERR("Voltage summary Battery Status read failed: %d", err);
        return;
    }

    if (status.SEC != BQ769X2_SECURITY_STATE_FULL_ACCESS || status.CFGUPDATE) {
        LOG_ERR("Voltage summary requires SEC=%u CFGUPDATE=0; got SEC=%u CFGUPDATE=%u",
                BQ769X2_SECURITY_STATE_FULL_ACCESS, status.SEC, status.CFGUPDATE);
        return;
    }

    for (uint8_t cell = 0; cell < ARRAY_SIZE(cell_mv); cell++) {
        err = bq769x2_direct_read_i2(dev, BQ769X2_CMD_VOLTAGE_CELL_1 + cell * 2,
                                    &cell_mv[cell]);
        if (err != 0) {
            LOG_ERR("Voltage summary Cell%u read failed: %d", (unsigned)cell + 1U, err);
            return;
        }
    }

    err = bq769x2_direct_read_i2(dev, BQ769X2_CMD_VOLTAGE_STACK, &stack_raw);
    if (err == 0) {
        err = bq769x2_direct_read_i2(dev, BQ769X2_CMD_VOLTAGE_PACK, &pack_raw);
    }
    if (err == 0) {
        err = bq769x2_direct_read_i2(dev, BQ769X2_CMD_VOLTAGE_LD, &ld_raw);
    }
    if (err != 0) {
        LOG_ERR("Voltage summary STACK/PACK/LD read failed: %d", err);
        return;
    }

    LOG_INF("Voltage: Cell1=%d mV Cell2=%d mV Cell3=%d mV Cell4=%d mV "
            "Cell5=%d mV Cell6=%d mV STACK=%d mV PACK=%d mV LD=%d mV",
            cell_mv[0], cell_mv[1], cell_mv[2], cell_mv[3], cell_mv[4], cell_mv[5],
            (int32_t)stack_raw * BQ769X2_VDIV_RAW_TO_MV,
            (int32_t)pack_raw * BQ769X2_VDIV_RAW_TO_MV,
            (int32_t)ld_raw * BQ769X2_VDIV_RAW_TO_MV);
}

static int bq769x2_set_config_update_state(const struct device *dev, bool config_update)
{
    struct bms_ic_bq769x2_data *data = dev->data;
    int err;

    if (config_update) {
        err = bq769x2_subcmd_cmd_only(dev, BQ769X2_SUBCMD_SET_CFGUPDATE);
        k_usleep(2000); /* Datasheet: Table 9-2 */
    }
    else {
        err = bq769x2_subcmd_cmd_only(dev, BQ769X2_SUBCMD_EXIT_CFGUPDATE);
        k_usleep(1000); /* Datasheet: Table 9-2 */
    }

    if (err != 0) {
        LOG_ERR("%s_CFGUPDATE failed: %d", config_update ? "SET" : "EXIT", err);
        return err;
    }

    /* Check mode change and wait for up to 2 more ms for change to take effect. */
    union bq769x2_reg_bat_status bat_status = { .u16 = 0 };
    for (int attempt = 0; attempt < 5; attempt++) {
        err = bq769x2_direct_read_u2(dev, BQ769X2_CMD_BATTERY_STATUS, &bat_status.u16);
        if (err == 0 && (bat_status.CFGUPDATE != 0U) == config_update) {
            data->config_update_mode_enabled = config_update;
            return 0;
        }
        k_usleep(500);
    }

    if (err) {
        LOG_ERR("CFGUPDATE state invalid: Battery Status read failed: %d", err);
    }
    else {
        LOG_ERR("CFGUPDATE state invalid: expected=%u actual=%u SEC=%u raw=0x%04X",
                config_update, bat_status.CFGUPDATE, bat_status.SEC, bat_status.u16);
    }
    return -EIO;
}

int bq769x2_config_update_mode(const struct device *dev, bool config_update)
{
    struct bms_ic_bq769x2_data *data = dev->data;
    union bq769x2_reg_bat_status status = { .u16 = 0 };
    int err;

    if (!config_update) {
        return bq769x2_set_config_update_state(dev, false);
    }

    err = bq769x2_try_default_security_unlock(dev);
    if (err != 0) {
        LOG_ERR("Cannot enter CFGUPDATE because security unlock failed: %d", err);
        return err;
    }

    err = bq769x2_read_battery_status(dev, &status);
    if (err != 0) {
        LOG_ERR("Cannot inspect CFGUPDATE state before configuration: %d", err);
        return err;
    }

    if (status.CFGUPDATE != 0U) {
        LOG_WRN("BQ startup found stale CFGUPDATE=1; attempting EXIT_CFGUPDATE recovery");
        err = bq769x2_set_config_update_state(dev, false);
        if (err != 0) {
            LOG_ERR("Failed to recover stale CFGUPDATE state: %d", err);
            return err;
        }

        /* Allow one complete post-CFGUPDATE voltage scan before startup diagnostics. */
        k_sleep(K_MSEC(250));
    }

    if (!data->voltage_summary_logged) {
        data->voltage_summary_logged = true;
        bq769x2_log_voltage_summary(dev);
    }

    return bq769x2_set_config_update_state(dev, true);
}

int bq769x2_datamem_read_u1(const struct device *dev, const uint16_t reg_addr, uint8_t *value)
{
    __ASSERT(BQ769X2_IS_DATA_MEM_REG_ADDR(reg_addr), "invalid data memory register");

    uint8_t buf[1];

    int err = bq769x2_data_read(dev, reg_addr, buf, sizeof(buf));
    if (!err) {
        *value = buf[0];
    }

    return err;
}

int bq769x2_datamem_read_u2(const struct device *dev, const uint16_t reg_addr, uint16_t *value)
{
    __ASSERT(BQ769X2_IS_DATA_MEM_REG_ADDR(reg_addr), "invalid data memory register");

    uint8_t buf[2];

    int err = bq769x2_data_read(dev, reg_addr, buf, sizeof(buf));
    if (!err) {
        *value = buf[0] | buf[1] << 8;
    }

    return err;
}

int bq769x2_datamem_read_f4(const struct device *dev, const uint16_t reg_addr, float *value)
{
    __ASSERT(BQ769X2_IS_DATA_MEM_REG_ADDR(reg_addr), "invalid data memory register");

    uint8_t buf[4];

    int err = bq769x2_data_read(dev, reg_addr, buf, sizeof(buf));
    if (!err) {
        *(uint32_t *)value = buf[0] | buf[1] << 8 | buf[2] << 16 | buf[3] << 24;
    }

    return err;
}

int bq769x2_datamem_write_u1(const struct device *dev, const uint16_t reg_addr, uint8_t value)
{
    __maybe_unused const struct bms_ic_bq769x2_data *data = dev->data;

    __ASSERT(data->config_update_mode_enabled, "bq769x2 config update mode not enabled");
    __ASSERT(BQ769X2_IS_DATA_MEM_REG_ADDR(reg_addr), "invalid data memory register");

    return bq769x2_data_write(dev, reg_addr, value, 1);
}

int bq769x2_datamem_write_u2(const struct device *dev, const uint16_t reg_addr, uint16_t value)
{
    __maybe_unused const struct bms_ic_bq769x2_data *data = dev->data;

    __ASSERT(data->config_update_mode_enabled, "bq769x2 config update mode not enabled");
    __ASSERT(BQ769X2_IS_DATA_MEM_REG_ADDR(reg_addr), "invalid data memory register");

    return bq769x2_data_write(dev, reg_addr, value, 2);
}

int bq769x2_datamem_write_i1(const struct device *dev, const uint16_t reg_addr, int8_t value)
{
    __maybe_unused const struct bms_ic_bq769x2_data *data = dev->data;

    __ASSERT(data->config_update_mode_enabled, "bq769x2 config update mode not enabled");
    __ASSERT(BQ769X2_IS_DATA_MEM_REG_ADDR(reg_addr), "invalid data memory register");

    return bq769x2_data_write(dev, reg_addr, value, 1);
}

int bq769x2_datamem_write_i2(const struct device *dev, const uint16_t reg_addr, int16_t value)
{
    __maybe_unused const struct bms_ic_bq769x2_data *data = dev->data;

    __ASSERT(data->config_update_mode_enabled, "bq769x2 config update mode not enabled");
    __ASSERT(BQ769X2_IS_DATA_MEM_REG_ADDR(reg_addr), "invalid data memory register");

    return bq769x2_data_write(dev, reg_addr, value, 2);
}

int bq769x2_datamem_write_f4(const struct device *dev, const uint16_t reg_addr, float value)
{
    __maybe_unused const struct bms_ic_bq769x2_data *data = dev->data;

    __ASSERT(data->config_update_mode_enabled, "bq769x2 config update mode not enabled");
    __ASSERT(BQ769X2_IS_DATA_MEM_REG_ADDR(reg_addr), "invalid data memory register");

    uint32_t *u32 = (uint32_t *)&value;

    return bq769x2_data_write(dev, reg_addr, *u32, 4);
}
