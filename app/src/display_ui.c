/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "display_ui.h"
#include "display_ui_render.h"

#include <errno.h>

int display_ui_clamp_x(int x)
{
	return x < 0 ? 0 : (x >= DISPLAY_UI_WIDTH ? DISPLAY_UI_WIDTH - 1 : x);
}

int display_ui_clamp_y(int y)
{
	return y < 0 ? 0 : (y >= DISPLAY_UI_HEIGHT ? DISPLAY_UI_HEIGHT - 1 : y);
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

#include <bms/bms.h>

#include <math.h>
#include <string.h>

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

#define DISPLAY_UI_WORKQUEUE_STACK_SIZE 3072
#define DISPLAY_UI_DIAGNOSTIC_HOLD_MS   1500
#define DISPLAY_UI_TEMP_VALID_MIN_C      (-40.0F)
#define DISPLAY_UI_TEMP_VALID_MAX_C      125.0F

static const struct device *const display_dev = DEVICE_DT_GET(DT_CHOSEN(zephyr_display));
static const struct device *const touch_dev = DEVICE_DT_GET(DT_NODELABEL(cst816d));

static uint16_t framebuffer[DISPLAY_UI_PIXELS];
static struct display_ui_model ui_model;
static enum display_ui_page ui_page;
static bool ui_diagnostic;
static int64_t touch_pressed_at_ms = -1;
static struct k_spinlock ui_lock;
static struct display_ui_touch_state touch_state;
static struct k_work_q ui_work_queue;
K_THREAD_STACK_DEFINE(ui_work_stack, DISPLAY_UI_WORKQUEUE_STACK_SIZE);
static atomic_t ui_ready;
static atomic_t render_warning_reported;

static enum display_ui_operating_state map_operating_state(enum bms_state state)
{
	switch (state) {
	case BMS_STATE_OFF:
		return DISPLAY_UI_STATE_OFF;
	case BMS_STATE_CHG:
		return DISPLAY_UI_STATE_CHARGING;
	case BMS_STATE_DIS:
		return DISPLAY_UI_STATE_DISCHARGING;
	case BMS_STATE_SHUTDOWN:
		return DISPLAY_UI_STATE_SHUTDOWN;
	default:
		return DISPLAY_UI_STATE_NORMAL;
	}
}

static bool valid_display_temperature(float temperature)
{
	return isfinite(temperature) && temperature >= DISPLAY_UI_TEMP_VALID_MIN_C &&
	       temperature <= DISPLAY_UI_TEMP_VALID_MAX_C;
}

static struct display_ui_model capture_model(const struct bms_context *bms)
{
	bool data_fresh = bms->has_complete_snapshot &&
			  bms->consecutive_acquisition_failures == 0U;
	bool temperatures_fresh = bms->temperatures_fresh;
	struct display_ui_model model = {
		.data_valid = bms->has_complete_snapshot,
		.data_fresh = data_fresh,
		.soc_valid = data_fresh && bms->soc_initialized && isfinite(bms->soc),
		.temperatures_fresh = temperatures_fresh,
		.thermal_shutdown_latched =
			(bms->latched_error_flags &
			 (BMS_ERR_FET_OVERTEMP | BMS_ERR_TEMP_SENSOR_FAILURE)) != 0U,
		.state = map_operating_state(bms->state),
		.soc_pct = bms->soc,
		.pack_voltage_v = data_fresh ? bms->ic_data.total_voltage : NAN,
		.pack_current_a = data_fresh ? bms->ic_data.current : NAN,
		.cell_uv_limit_v = bms->ic_conf.cell_uv_limit,
		.cell_ov_limit_v = bms->ic_conf.cell_ov_limit,
		.ext_temp_present_mask = bms->temp_monitor.present_mask,
		.ext_temp_invalid_mask = bms->temp_monitor.invalid_mask,
		.ext_temp_disconnected_mask = bms->temp_monitor.disconnected_latched_mask,
		.ext_temp_overtemp_mask = bms->temp_monitor.overtemp_mask,
		.ic_temp_deg_c = temperatures_fresh ? bms->ic_data.ic_temp : NAN,
		.mosfet_temp_deg_c = temperatures_fresh ? bms->ic_data.mosfet_temp : NAN,
		.shunt_temp_deg_c = temperatures_fresh ? bms->ic_data.shunt_temp : NAN,
		.ic_temp_valid = temperatures_fresh &&
				 valid_display_temperature(bms->ic_data.ic_temp),
		.mosfet_temp_valid = temperatures_fresh &&
				      valid_display_temperature(bms->ic_data.mosfet_temp),
		.shunt_temp_valid = temperatures_fresh &&
				     valid_display_temperature(bms->ic_data.shunt_temp),
		.board_ot_limit_deg_c = bms->ic_conf.fet_ot_limit,
		.error_flags = bms_effective_error_flags(bms),
		.warning_flags = bms->warning_flags,
	};

	for (int i = 0; i < MIN(CONFIG_BMS_IC_MAX_CELLS, DISPLAY_UI_VISIBLE_CELLS); i++) {
		float voltage = data_fresh ? bms->ic_data.cell_voltages[i] : NAN;

		model.cell_voltages_v[i] = voltage;
		model.cell_valid[i] = isfinite(voltage) && voltage > 0.5F;
		model.cell_balancing[i] =
			data_fresh && (bms->ic_data.balancing_status & BIT(i)) != 0U;
		model.cell_count += model.cell_valid[i] ? 1U : 0U;
	}

	for (int i = 0; i < MIN(CONFIG_BMS_IC_MAX_THERMISTORS,
				       DISPLAY_UI_EXT_TEMP_COUNT);
	     i++) {
		model.ext_temps_deg_c[i] =
			temperatures_fresh ? bms->ic_data.cell_temps[i] : NAN;
	}

	return model;
}

static int render_current_page(void)
{
	struct display_ui_model model;
	enum display_ui_page page;
	bool diagnostic;
	int touch_x;
	int touch_y;
	bool have_touch;
	struct display_buffer_descriptor descriptor = {
		.buf_size = sizeof(framebuffer),
		.width = DISPLAY_UI_WIDTH,
		.height = DISPLAY_UI_HEIGHT,
		.pitch = DISPLAY_UI_WIDTH,
	};
	k_spinlock_key_t key = k_spin_lock(&ui_lock);

	model = ui_model;
	page = ui_page;
	diagnostic = ui_diagnostic;
	touch_x = touch_state.x;
	touch_y = touch_state.y;
	have_touch = touch_state.have_position;
	k_spin_unlock(&ui_lock, key);

	int err = diagnostic
			  ? display_ui_render_diagnostic_frame(framebuffer, ARRAY_SIZE(framebuffer),
						       touch_x, touch_y, have_touch)
			  : display_ui_render_frame(framebuffer, ARRAY_SIZE(framebuffer), &model, page);
	if (err != 0) {
		return err;
	}

	return display_write(display_dev, 0, 0, &descriptor, framebuffer);
}

static void redraw_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	if (!atomic_get(&ui_ready)) {
		return;
	}

	int err = render_current_page();
	if (err != 0 && atomic_cas(&render_warning_reported, 0, 1)) {
		LOG_WRN("Display redraw failed: %d", err);
	}
}

K_WORK_DEFINE(redraw_work, redraw_work_handler);

static void touch_event_callback(struct input_event *evt, void *user_data)
{
	enum display_ui_touch_event event;
	bool handled = true;
	bool request_redraw = false;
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
		key = k_spin_lock(&ui_lock);
		bool had_position = touch_state.have_position;
		bool was_pressed = touch_state.pressed;
		bool touch_changed =
			display_ui_touch_update(&touch_state, event, evt->value, evt->sync);
		if (event == DISPLAY_UI_TOUCH_PRESSED && evt->sync && evt->value != 0 &&
		    !was_pressed) {
			touch_pressed_at_ms = k_uptime_get();
		}
		if (event == DISPLAY_UI_TOUCH_PRESSED && evt->value == 0 && evt->sync &&
		    was_pressed) {
			int64_t held_ms = touch_pressed_at_ms >= 0
						  ? k_uptime_get() - touch_pressed_at_ms
						  : 0;
			if (held_ms >= DISPLAY_UI_DIAGNOSTIC_HOLD_MS) {
				ui_diagnostic = !ui_diagnostic;
				request_redraw = true;
			} else if (had_position && !ui_diagnostic) {
				ui_page = display_ui_next_page(ui_page);
				request_redraw = true;
			}
			touch_pressed_at_ms = -1;
		}
		request_redraw |= ui_diagnostic && touch_changed;
		k_spin_unlock(&ui_lock, key);
	}

	if (request_redraw && atomic_get(&ui_ready)) {
		(void)k_work_submit_to_queue(&ui_work_queue, &redraw_work);
	}
}

INPUT_CALLBACK_DEFINE(touch_dev, touch_event_callback, NULL);

int display_ui_init(void)
{
	int err;

	if (!device_is_ready(display_dev)) {
		return -ENODEV;
	}
	if (!device_is_ready(touch_dev)) {
		LOG_WRN("Touch input unavailable; status display remains active");
	}

	err = display_set_pixel_format(display_dev, PIXEL_FORMAT_RGB_565);
	if (err != 0) {
		return err;
	}

	err = display_blanking_on(display_dev);
	if (err != 0) {
		return err;
	}

	memset(&ui_model, 0, sizeof(ui_model));
	ui_page = DISPLAY_UI_PAGE_OVERVIEW;
	ui_diagnostic = false;
	err = render_current_page();
	if (err != 0) {
		return err;
	}

	err = display_blanking_off(display_dev);
	if (err != 0) {
		return err;
	}

	k_work_queue_start(&ui_work_queue, ui_work_stack,
			   K_THREAD_STACK_SIZEOF(ui_work_stack),
			   K_LOWEST_APPLICATION_THREAD_PRIO, NULL);
	(void)k_thread_name_set(&ui_work_queue.thread, "display_ui");
	atomic_set(&ui_ready, 1);
	return 0;
}

void display_ui_update(const struct bms_context *bms)
{
	if (bms == NULL || !atomic_get(&ui_ready)) {
		return;
	}

	struct display_ui_model model = capture_model(bms);
	k_spinlock_key_t key = k_spin_lock(&ui_lock);
	ui_model = model;
	k_spin_unlock(&ui_lock, key);
	(void)k_work_submit_to_queue(&ui_work_queue, &redraw_work);
}

#else

int display_ui_init(void)
{
	return -ENOTSUP;
}

void display_ui_update(const struct bms_context *bms)
{
	(void)bms;
}

#endif /* BMS-C1 v0.4.2 ST7735R and CST8XX */
