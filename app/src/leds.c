/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "leds.h"

#include <bms/bms.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#define SLEEP_TIME K_MSEC(100)

#define LED_DIS_NODE DT_ALIAS(led_red)
#define LED_CHG_NODE DT_ALIAS(led_green)

LOG_MODULE_REGISTER(leds, CONFIG_LOG_DEFAULT_LEVEL);

extern struct bms_context bms;

static const struct gpio_dt_spec led_red = GPIO_DT_SPEC_GET(LED_DIS_NODE, gpios);
static const struct gpio_dt_spec led_green = GPIO_DT_SPEC_GET(LED_CHG_NODE, gpios);

enum led_color {
    LED_COLOR_OFF,
    LED_COLOR_RED,
    LED_COLOR_GREEN,
};

static int led_set_one(const struct gpio_dt_spec *led, bool on, const char *name)
{
    int err = gpio_pin_set_dt(led, on);

    if (err != 0) {
        LOG_ERR("%s GPIO set failed: requested=%d result=%d", name, on, err);
    }

    return err;
}

static void leds_set_color(enum led_color color)
{
    /* Turn the other channel off first so both coupled LED inputs are never high. */
    switch (color) {
    case LED_COLOR_RED:
        (void)led_set_one(&led_green, false, "GREEN");
        (void)led_set_one(&led_red, true, "RED");
        break;
    case LED_COLOR_GREEN:
        (void)led_set_one(&led_red, false, "RED");
        (void)led_set_one(&led_green, true, "GREEN");
        break;
    case LED_COLOR_OFF:
    default:
        (void)led_set_one(&led_red, false, "RED");
        (void)led_set_one(&led_green, false, "GREEN");
        break;
    }
}

void leds_update(void)
{
    static uint32_t count;
    uint32_t error_flags = bms_effective_error_flags(&bms);
    enum led_color color;

    if (bms.last_fault_errno < 0) {
        color = LED_COLOR_RED;
    }
    else if (error_flags != 0U) {
        color = (count % 4U) < 2U ? LED_COLOR_RED : LED_COLOR_OFF;
    }
    else {
        switch (bms.state) {
        case BMS_STATE_NORMAL:
            color = LED_COLOR_GREEN;
            break;
        case BMS_STATE_CHG:
        case BMS_STATE_DIS:
            color = (count % 10U) < 5U ? LED_COLOR_GREEN : LED_COLOR_OFF;
            break;
        case BMS_STATE_OFF:
            color = count % 20U == 0U ? LED_COLOR_GREEN : LED_COLOR_OFF;
            break;
        case BMS_STATE_SHUTDOWN:
        default:
            color = LED_COLOR_OFF;
            break;
        }
    }

    leds_set_color(color);
    count++;
}

void leds_update_thread(void *p1, void *p2, void *p3)
{
    int red_err;
    int green_err;

    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    if (led_red.port == NULL || !device_is_ready(led_red.port)
        || led_green.port == NULL || !device_is_ready(led_green.port)) {
        LOG_ERR("LED GPIO device not ready");
        return;
    }

    red_err = gpio_pin_configure_dt(&led_red, GPIO_OUTPUT_INACTIVE);
    green_err = gpio_pin_configure_dt(&led_green, GPIO_OUTPUT_INACTIVE);
    if (red_err != 0 || green_err != 0) {
        LOG_ERR("LED GPIO initialization failed: RED=%d GREEN=%d", red_err, green_err);
        return;
    }

    while (true) {
        leds_update();
        k_sleep(SLEEP_TIME);
    }
}

K_THREAD_DEFINE(leds, 1024, leds_update_thread, NULL, NULL, NULL, 4, 0, 0);
