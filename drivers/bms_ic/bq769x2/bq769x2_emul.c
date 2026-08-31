/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT ti_bq769x2_i2c

#include "bq769x2_registers.h"

#include <zephyr/device.h>
#include <zephyr/drivers/emul.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/i2c_emul.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(bq769x2_emul, CONFIG_BMS_IC_LOG_LEVEL);

/*
 * Memory layout of bq769x2 for direct commands, data and subcommands
 *
 * Subcommands and data memory don't overlap, so they are stored in the same array.
 */
#define BQ_DIRECT_MEM_SIZE (0x80)
#define BQ_DATA_MEM_SIZE   (0x9400)

struct bq769x0_emul_data
{
    /* Memory of bq769x2 for direct commands */
    uint8_t direct_mem[BQ_DIRECT_MEM_SIZE];
    /* Memory of bq769x2 for subcommands / data */
    uint8_t data_mem[BQ_DATA_MEM_SIZE];
    uint32_t cur_reg;
    uint16_t drop_write_address;
    uint16_t fail_write_address;
    uint32_t fail_write_count;
    uint16_t fail_read_address;
    uint32_t fail_read_count;
    uint16_t tracked_read_address;
    uint32_t tracked_read_attempts;
    uint8_t security_key_step;
};

struct bq769x0_emul_cfg
{
    uint16_t addr;
};

uint8_t bq769x2_emul_get_direct_mem(const struct emul *em, uint8_t addr)
{
    struct bq769x0_emul_data *em_data = em->data;

    return em_data->direct_mem[addr];
}

void bq769x2_emul_set_direct_mem(const struct emul *em, uint8_t addr, uint8_t byte)
{
    struct bq769x0_emul_data *em_data = em->data;

    em_data->direct_mem[addr] = byte;
}

uint8_t bq769x2_emul_get_data_mem(const struct emul *em, uint16_t addr)
{
    struct bq769x0_emul_data *em_data = em->data;

    return em_data->data_mem[addr];
}

void bq769x2_emul_set_data_mem(const struct emul *em, uint16_t addr, uint8_t byte)
{
    struct bq769x0_emul_data *em_data = em->data;

    em_data->data_mem[addr] = byte;
}

void bq769x2_emul_drop_next_data_mem_write(const struct emul *target, uint16_t address)
{
    struct bq769x0_emul_data *em_data = target->data;

    em_data->drop_write_address = address;
}

void bq769x2_emul_fail_data_mem_writes(const struct emul *target, uint16_t address,
                                       uint32_t count)
{
    struct bq769x0_emul_data *em_data = target->data;

    em_data->fail_write_address = address;
    em_data->fail_write_count = count;
}

void bq769x2_emul_fail_next_data_mem_write(const struct emul *target, uint16_t address)
{
    bq769x2_emul_fail_data_mem_writes(target, address, 1U);
}

void bq769x2_emul_fail_data_mem_reads(const struct emul *target, uint16_t address,
                                      uint32_t count)
{
    struct bq769x0_emul_data *em_data = target->data;

    em_data->fail_read_address = count > 0U ? address : UINT16_MAX;
    em_data->fail_read_count = count;
    em_data->tracked_read_address = address;
    em_data->tracked_read_attempts = 0U;
}

uint32_t bq769x2_emul_get_data_mem_read_attempts(const struct emul *target,
                                                 uint16_t address)
{
    struct bq769x0_emul_data *em_data = target->data;

    return em_data->tracked_read_address == address ? em_data->tracked_read_attempts : 0U;
}

static void bq769x0_emul_set_security_state(struct bq769x0_emul_data *em_data,
                                            uint8_t security_state)
{
    uint8_t *status_high = &em_data->direct_mem[BQ769X2_CMD_BATTERY_STATUS + 1U];

    *status_high = (*status_high & ~0x03U) | (security_state & 0x03U);
}

void bq769x2_emul_reset_security(const struct emul *target)
{
    struct bq769x0_emul_data *em_data = target->data;

    em_data->security_key_step = 0U;
    em_data->direct_mem[BQ769X2_CMD_BATTERY_STATUS] = 0U;
    bq769x0_emul_set_security_state(em_data, BQ769X2_SECURITY_STATE_SEALED);
}

static void bq769x0_emul_process_security_key(struct bq769x0_emul_data *em_data,
                                              uint16_t key)
{
    switch (em_data->security_key_step) {
        case 0U:
            em_data->security_key_step = key == 0x0414U ? 1U : 0U;
            break;
        case 1U:
            if (key == 0x3672U) {
                bq769x0_emul_set_security_state(em_data,
                                                BQ769X2_SECURITY_STATE_UNSEALED);
                em_data->security_key_step = 2U;
            }
            else {
                em_data->security_key_step = 0U;
            }
            break;
        case 2U:
            em_data->security_key_step = key == 0xFFFFU ? 3U : 0U;
            break;
        case 3U:
            if (key == 0xFFFFU) {
                bq769x0_emul_set_security_state(
                    em_data, BQ769X2_SECURITY_STATE_FULL_ACCESS);
            }
            em_data->security_key_step = 0U;
            break;
        default:
            em_data->security_key_step = 0U;
            break;
    }
}

/*
 * This function emulates the actual behavior of the chip for some subcmds, if required for the unit
 * tests.
 *
 * Currently only command-only subcmds are supported (without data).
 */
static void bq769x0_emul_process_subcmd(const struct emul *em, const uint16_t data_addr)
{
    struct bq769x0_emul_data *em_data = em->data;

    switch (data_addr) {
        case BQ769X2_SUBCMD_SET_CFGUPDATE:
            k_usleep(2000);
            em_data->direct_mem[BQ769X2_CMD_BATTERY_STATUS] = 0x01;
            break;
        case BQ769X2_SUBCMD_EXIT_CFGUPDATE:
            k_usleep(1000);
            em_data->direct_mem[BQ769X2_CMD_BATTERY_STATUS] = 0x00;
            break;
    };
}

static int bq769x0_emul_write_bytes(const struct emul *em, const uint8_t reg_addr,
                                    const uint8_t *data, const size_t num_bytes)
{
    struct bq769x0_emul_data *em_data = em->data;

    if (reg_addr >= sizeof(em_data->direct_mem)) {
        return -EINVAL;
    }

    memcpy(&em_data->direct_mem[reg_addr], data, num_bytes);

    if (reg_addr == BQ769X2_CMD_SUBCMD_UPPER && num_bytes == 1U) {
        uint16_t key = (em_data->direct_mem[BQ769X2_CMD_SUBCMD_UPPER] << 8)
                       | em_data->direct_mem[BQ769X2_CMD_SUBCMD_LOWER];

        bq769x0_emul_process_security_key(em_data, key);
    }
    else if (reg_addr == BQ769X2_SUBCMD_DATA_CHECKSUM
             || reg_addr == BQ769X2_SUBCMD_DATA_LENGTH) {
        /* writing to BQ769X2_SUBCMD_DATA_LENGTH starts execution of a subcommand */

        uint16_t data_addr = (em_data->direct_mem[BQ769X2_CMD_SUBCMD_UPPER] << 8)
                             + em_data->direct_mem[BQ769X2_CMD_SUBCMD_LOWER];
        uint8_t subcmd_bytes =
            em_data->direct_mem[BQ769X2_SUBCMD_DATA_LENGTH] - BQ769X2_SUBCMD_OVERHEAD_BYTES;

        if (data_addr >= sizeof(em_data->data_mem)) {
            return -EINVAL;
        }

        if (data_addr == em_data->fail_write_address && em_data->fail_write_count > 0U) {
            em_data->fail_write_count--;
            if (em_data->fail_write_count == 0U) {
                em_data->fail_write_address = UINT16_MAX;
            }
            return -EIO;
        }
        else if (data_addr == em_data->drop_write_address) {
            em_data->drop_write_address = UINT16_MAX;
        }
        else {
            memcpy(&em_data->data_mem[data_addr], &em_data->direct_mem[BQ769X2_SUBCMD_DATA_START],
                   subcmd_bytes);
        }
    }
    else if (reg_addr == BQ769X2_CMD_SUBCMD_LOWER && num_bytes == 2) {
        /* writing to SUBCMD register initiates a subcmd / data read */

        uint16_t data_addr = (em_data->direct_mem[BQ769X2_CMD_SUBCMD_UPPER] << 8)
                             + em_data->direct_mem[BQ769X2_CMD_SUBCMD_LOWER];

        if (data_addr == 0x0414U || em_data->security_key_step != 0U) {
            bq769x0_emul_process_security_key(em_data, data_addr);
            return 0;
        }

        if (data_addr >= sizeof(em_data->data_mem)) {
            return -EINVAL;
        }

        if (data_addr == em_data->tracked_read_address) {
            em_data->tracked_read_attempts++;
        }

        if (data_addr == em_data->fail_read_address && em_data->fail_read_count > 0U) {
            em_data->fail_read_count--;
            if (em_data->fail_read_count == 0U) {
                em_data->fail_read_address = UINT16_MAX;
            }
            return -EIO;
        }

        bq769x0_emul_process_subcmd(em, data_addr);

        memcpy(&em_data->direct_mem[BQ769X2_SUBCMD_DATA_START], &em_data->data_mem[data_addr], 4);

        // always assume maximum data type length of 4 bytes
        uint8_t checksum = em_data->direct_mem[BQ769X2_CMD_SUBCMD_UPPER]
                           + em_data->direct_mem[BQ769X2_CMD_SUBCMD_LOWER];
        for (int i = 0; i < 4; i++) {
            checksum += em_data->direct_mem[BQ769X2_SUBCMD_DATA_START + i];
        }
        checksum = ~checksum;

        em_data->direct_mem[BQ769X2_SUBCMD_DATA_LENGTH] = 4 + BQ769X2_SUBCMD_OVERHEAD_BYTES;
        em_data->direct_mem[BQ769X2_SUBCMD_DATA_CHECKSUM] = checksum;
    }

    return 0;
}

static int bq769x0_emul_read_bytes(const struct emul *em, const uint8_t reg_addr, uint8_t *data,
                                   const size_t num_bytes)
{
    struct bq769x0_emul_data *em_data = em->data;

    if (reg_addr >= sizeof(em_data->direct_mem)) {
        return -EINVAL;
    }

    memcpy(data, em_data->direct_mem + reg_addr, num_bytes);

    return 0;
}

static int bq769x0_emul_transfer(const struct emul *em, struct i2c_msg *msgs, int num_msgs,
                                 int addr)
{
    if (num_msgs < 1) {
        LOG_ERR("Invalid number of messages: %d", num_msgs);
        return -EIO;
    }
    if (msgs[0].len < 1) {
        LOG_ERR("Unexpected msg0 length %d", msgs[0].len);
        return -EIO;
    }

    /* read operations are write-read, so the first message must always be a write */
    if (msgs[0].flags & I2C_MSG_READ) {
        LOG_ERR("Unexpected read operation");
        return -EIO;
    }

    uint8_t reg_addr = msgs[0].buf[0];

    if (msgs[0].flags & I2C_MSG_STOP) {
        /* simple write operation */
        return bq769x0_emul_write_bytes(em, reg_addr, msgs[0].buf + 1, msgs[0].len - 1);
    }
    else if (num_msgs > 1) {
        /* write-read operation with reg_addr in the first msg */
        return bq769x0_emul_read_bytes(em, reg_addr, msgs[1].buf, msgs[1].len);
    }
    else {
        LOG_ERR("Unexpected I2C msg. flags: 0x%x, num_msgs: %d", msgs[0].flags, num_msgs);
        return -EIO;
    }

    return 0;
}

static struct i2c_emul_api bus_api = {
    .transfer = bq769x0_emul_transfer,
};

static int bq769x2_emul_init(const struct emul *target, const struct device *parent)
{
    struct bq769x0_emul_data *em_data = target->data;

    em_data->drop_write_address = UINT16_MAX;
    em_data->fail_write_address = UINT16_MAX;
    em_data->fail_write_count = 0U;
    em_data->fail_read_address = UINT16_MAX;
    em_data->fail_read_count = 0U;
    em_data->tracked_read_address = UINT16_MAX;
    em_data->tracked_read_attempts = 0U;
    bq769x2_emul_reset_security(target);

    return 0;
}

#define BQ769X2_EMUL(n) \
    static struct bq769x0_emul_data bq769x0_emul_data_##n; \
    static const struct bq769x0_emul_cfg bq769x0_emul_cfg_##n = { \
        .addr = DT_INST_REG_ADDR(n), \
    }; \
    EMUL_DT_INST_DEFINE(n, bq769x2_emul_init, &bq769x0_emul_data_##n, &bq769x0_emul_cfg_##n, \
                        &bus_api, NULL)

DT_INST_FOREACH_STATUS_OKAY(BQ769X2_EMUL)
