/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "display_ui.h"

#include <errno.h>

#define DISPLAY_UI_WIDTH  80
#define DISPLAY_UI_HEIGHT 160

int display_ui_clamp_x(int x)
{
	return x < 0 ? 0 : (x >= DISPLAY_UI_WIDTH ? DISPLAY_UI_WIDTH - 1 : x);
}

int display_ui_clamp_y(int y)
{
	return y < 0 ? 0 : (y >= DISPLAY_UI_HEIGHT ? DISPLAY_UI_HEIGHT - 1 : y);
}

uint16_t display_ui_rgb565(uint8_t r, uint8_t g, uint8_t b)
{
	return ((uint16_t)(r & 0xF8U) << 8) | ((uint16_t)(g & 0xFCU) << 3) | (b >> 3);
}

bool display_ui_touch_update(struct display_ui_touch_state *state,
			     enum display_ui_touch_event event, int value, bool sync)
{
	switch (event) {
	case DISPLAY_UI_TOUCH_X: {
		int x = display_ui_clamp_x(value);

		state->dirty |= !state->x_seen || state->x != x;
		state->x = x;
		state->x_seen = true;
		break;
	}
	case DISPLAY_UI_TOUCH_Y: {
		int y = display_ui_clamp_y(value);

		state->dirty |= !state->y_seen || state->y != y;
		state->y = y;
		state->y_seen = true;
		break;
	}
	case DISPLAY_UI_TOUCH_PRESSED: {
		bool pressed = value != 0;

		state->dirty |= state->pressed != pressed;
		state->pressed = pressed;
		break;
	}
	}

	if (!sync) {
		return false;
	}

	bool have_position = state->pressed && state->x_seen && state->y_seen;
	state->dirty |= state->have_position != have_position;
	state->have_position = have_position;
	bool redraw = state->dirty;
	state->dirty = false;

	return redraw;
}

#if defined(CONFIG_BOARD_REVISION_0_4_2) && defined(CONFIG_ST7735R) && \
    defined(CONFIG_INPUT_CST8XX)

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/display.h>
#include <zephyr/dt-bindings/input/input-event-codes.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(display_ui, CONFIG_LOG_DEFAULT_LEVEL);

#define DISPLAY_UI_CROSSHAIR_RADIUS 3

static const struct device *const display_dev = DEVICE_DT_GET(DT_CHOSEN(zephyr_display));
static const struct device *const touch_dev = DEVICE_DT_GET(DT_NODELABEL(cst816d));

static uint16_t scanline[DISPLAY_UI_WIDTH];
static struct k_spinlock touch_lock;
static struct display_ui_touch_state touch_state;
static atomic_t ui_ready;
static atomic_t render_warning_reported;

static uint16_t diagnostic_pixel(int x, int y, int touch_x, int touch_y, bool have_touch)
{
	const uint16_t white = display_ui_rgb565(255, 255, 255);

	if (x == 0 || x == DISPLAY_UI_WIDTH - 1 || y == 0 || y == DISPLAY_UI_HEIGHT - 1) {
		return white;
	}

	if (have_touch &&
	    ((x == touch_x && y >= touch_y - DISPLAY_UI_CROSSHAIR_RADIUS &&
	      y <= touch_y + DISPLAY_UI_CROSSHAIR_RADIUS) ||
	     (y == touch_y && x >= touch_x - DISPLAY_UI_CROSSHAIR_RADIUS &&
	      x <= touch_x + DISPLAY_UI_CROSSHAIR_RADIUS))) {
		return white;
	}

	switch (((x - 1) * 3) / (DISPLAY_UI_WIDTH - 2)) {
	case 0:
		return display_ui_rgb565(255, 0, 0);
	case 1:
		return display_ui_rgb565(0, 255, 0);
	default:
		return display_ui_rgb565(0, 0, 255);
	}
}

static int render_diagnostic(void)
{
	struct display_buffer_descriptor desc = {
		.buf_size = sizeof(scanline),
		.width = DISPLAY_UI_WIDTH,
		.height = 1,
		.pitch = DISPLAY_UI_WIDTH,
	};
	int touch_x;
	int touch_y;
	bool have_touch;
	k_spinlock_key_t key;

	key = k_spin_lock(&touch_lock);
	touch_x = touch_state.x;
	touch_y = touch_state.y;
	have_touch = touch_state.have_position;
	k_spin_unlock(&touch_lock, key);

	for (int y = 0; y < DISPLAY_UI_HEIGHT; y++) {
		for (int x = 0; x < DISPLAY_UI_WIDTH; x++) {
			scanline[x] = diagnostic_pixel(x, y, touch_x, touch_y, have_touch);
		}

		desc.frame_incomplete = (y != DISPLAY_UI_HEIGHT - 1);
		int err = display_write(display_dev, 0, y, &desc, scanline);
		if (err != 0) {
			return err;
		}
	}

	return 0;
}

static void redraw_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	if (!atomic_get(&ui_ready)) {
		return;
	}

	int err = render_diagnostic();
	if (err != 0 && atomic_cas(&render_warning_reported, 0, 1)) {
		LOG_WRN("Display redraw failed: %d", err);
	}
}

K_WORK_DEFINE(redraw_work, redraw_work_handler);

static void touch_event_callback(struct input_event *evt, void *user_data)
{
	bool redraw = false;
	enum display_ui_touch_event event;
	bool handled = true;
	k_spinlock_key_t key;

	ARG_UNUSED(user_data);

	if (evt->type == INPUT_EV_ABS && evt->code == INPUT_ABS_X) {
		event = DISPLAY_UI_TOUCH_X;
	} else if (evt->type == INPUT_EV_ABS && evt->code == INPUT_ABS_Y) {
		event = DISPLAY_UI_TOUCH_Y;
	} else if (evt->type == INPUT_EV_KEY && evt->code == INPUT_BTN_TOUCH) {
		event = DISPLAY_UI_TOUCH_PRESSED;
	} else {
		handled = false;
	}

	if (handled) {
		key = k_spin_lock(&touch_lock);
		redraw = display_ui_touch_update(&touch_state, event, evt->value, evt->sync);
		k_spin_unlock(&touch_lock, key);
	}

	if (redraw) {
		(void)k_work_submit(&redraw_work);
	}
}

INPUT_CALLBACK_DEFINE(touch_dev, touch_event_callback, NULL);

int display_ui_init(void)
{
	int err;

	if (!device_is_ready(display_dev) || !device_is_ready(touch_dev)) {
		return -ENODEV;
	}

	err = display_set_pixel_format(display_dev, PIXEL_FORMAT_RGB_565);
	if (err != 0) {
		return err;
	}

	err = display_blanking_off(display_dev);
	if (err != 0) {
		return err;
	}

	err = render_diagnostic();
	if (err != 0) {
		return err;
	}

	atomic_set(&ui_ready, 1);
	return 0;
}

void display_ui_render_diagnostic(void)
{
	if (atomic_get(&ui_ready)) {
		(void)k_work_submit(&redraw_work);
	}
}

#else

int display_ui_init(void)
{
	return -ENOTSUP;
}

void display_ui_render_diagnostic(void)
{
}

#endif /* BMS-C1 v0.4.2 ST7735R and CST8XX */
