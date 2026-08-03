/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "display_ui_render.h"

#include <zephyr/sys/util.h>

#include <bms/bms_common.h>

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARRAY_SIZE_LOCAL(array) (sizeof(array) / sizeof((array)[0]))
#define DISPLAY_UI_SOC_WARN_PCT  25.0F
#define DISPLAY_UI_SOC_LOW_PCT   15.0F
#define DISPLAY_UI_DELTA_WARN_V  0.030F
#define DISPLAY_UI_DELTA_HIGH_V  0.080F
#define DISPLAY_UI_TEMP_ERROR_MASK                                                        \
	(BMS_ERR_DIS_UNDERTEMP | BMS_ERR_DIS_OVERTEMP | BMS_ERR_CHG_UNDERTEMP |          \
	 BMS_ERR_CHG_OVERTEMP | BMS_ERR_INT_OVERTEMP | BMS_ERR_FET_OVERTEMP |             \
	 BMS_ERR_TEMP_SENSOR_FAILURE | BMS_ERR_TEMP_CONFIG_FAILURE)

struct glyph {
	char character;
	uint8_t columns[5];
};

/* Minimal 5x7 bitmap font for the compact, uppercase instrument labels. */
static const struct glyph font[] = {
	{' ', {0x00, 0x00, 0x00, 0x00, 0x00}},
	{'!', {0x00, 0x00, 0x5F, 0x00, 0x00}},
	{'%', {0x23, 0x13, 0x08, 0x64, 0x62}},
	{'+', {0x08, 0x08, 0x3E, 0x08, 0x08}},
	{'-', {0x08, 0x08, 0x08, 0x08, 0x08}},
	{'.', {0x00, 0x60, 0x60, 0x00, 0x00}},
	{'/', {0x20, 0x10, 0x08, 0x04, 0x02}},
	{':', {0x00, 0x36, 0x36, 0x00, 0x00}},
	{'?', {0x02, 0x01, 0x51, 0x09, 0x06}},
	{'0', {0x3E, 0x51, 0x49, 0x45, 0x3E}},
	{'1', {0x00, 0x42, 0x7F, 0x40, 0x00}},
	{'2', {0x42, 0x61, 0x51, 0x49, 0x46}},
	{'3', {0x21, 0x41, 0x45, 0x4B, 0x31}},
	{'4', {0x18, 0x14, 0x12, 0x7F, 0x10}},
	{'5', {0x27, 0x45, 0x45, 0x45, 0x39}},
	{'6', {0x3C, 0x4A, 0x49, 0x49, 0x30}},
	{'7', {0x01, 0x71, 0x09, 0x05, 0x03}},
	{'8', {0x36, 0x49, 0x49, 0x49, 0x36}},
	{'9', {0x06, 0x49, 0x49, 0x29, 0x1E}},
	{'A', {0x7E, 0x11, 0x11, 0x11, 0x7E}},
	{'B', {0x7F, 0x49, 0x49, 0x49, 0x36}},
	{'C', {0x3E, 0x41, 0x41, 0x41, 0x22}},
	{'D', {0x7F, 0x41, 0x41, 0x22, 0x1C}},
	{'E', {0x7F, 0x49, 0x49, 0x49, 0x41}},
	{'F', {0x7F, 0x09, 0x09, 0x09, 0x01}},
	{'G', {0x3E, 0x41, 0x49, 0x49, 0x7A}},
	{'H', {0x7F, 0x08, 0x08, 0x08, 0x7F}},
	{'I', {0x00, 0x41, 0x7F, 0x41, 0x00}},
	{'J', {0x20, 0x40, 0x41, 0x3F, 0x01}},
	{'K', {0x7F, 0x08, 0x14, 0x22, 0x41}},
	{'L', {0x7F, 0x40, 0x40, 0x40, 0x40}},
	{'M', {0x7F, 0x02, 0x0C, 0x02, 0x7F}},
	{'N', {0x7F, 0x04, 0x08, 0x10, 0x7F}},
	{'O', {0x3E, 0x41, 0x41, 0x41, 0x3E}},
	{'P', {0x7F, 0x09, 0x09, 0x09, 0x06}},
	{'Q', {0x3E, 0x41, 0x51, 0x21, 0x5E}},
	{'R', {0x7F, 0x09, 0x19, 0x29, 0x46}},
	{'S', {0x46, 0x49, 0x49, 0x49, 0x31}},
	{'T', {0x01, 0x01, 0x7F, 0x01, 0x01}},
	{'U', {0x3F, 0x40, 0x40, 0x40, 0x3F}},
	{'V', {0x1F, 0x20, 0x40, 0x20, 0x1F}},
	{'W', {0x3F, 0x40, 0x38, 0x40, 0x3F}},
	{'X', {0x63, 0x14, 0x08, 0x14, 0x63}},
	{'Y', {0x07, 0x08, 0x70, 0x08, 0x07}},
	{'Z', {0x61, 0x51, 0x49, 0x45, 0x43}},
};

struct cell_stats {
	float minimum_v;
	float maximum_v;
	float delta_v;
	int minimum_index;
	int maximum_index;
	uint8_t count;
};

struct fault_label {
	uint32_t flag;
	const char *text;
};

static const struct fault_label fault_labels[] = {
	{BMS_ERR_CELL_UNDERVOLTAGE, "CELL UV"},
	{BMS_ERR_CELL_OVERVOLTAGE, "CELL OV"},
	{BMS_ERR_SHORT_CIRCUIT, "SHORT"},
	{BMS_ERR_DIS_OVERCURRENT, "DIS OC"},
	{BMS_ERR_CHG_OVERCURRENT, "CHG OC"},
	{BMS_ERR_OPEN_WIRE, "OPEN WIRE"},
	{BMS_ERR_DIS_UNDERTEMP, "DIS COLD"},
	{BMS_ERR_DIS_OVERTEMP, "DIS HOT"},
	{BMS_ERR_CHG_UNDERTEMP, "CHG COLD"},
	{BMS_ERR_CHG_OVERTEMP, "CHG HOT"},
	{BMS_ERR_INT_OVERTEMP, "AFE HOT"},
	{BMS_ERR_CELL_FAILURE, "CELL FAIL"},
	{BMS_ERR_DIS_OFF, "DIS OFF"},
	{BMS_ERR_CHG_OFF, "CHG OFF"},
	{BMS_ERR_FET_OVERTEMP, "BOARD OTF"},
	{BMS_ERR_TEMP_SENSOR_FAILURE, "TEMP FAIL"},
	{BMS_ERR_TEMP_CONFIG_FAILURE, "TEMP CONF"},
	{BMS_ERR_POWER_PATH_FAILURE, "POWER PATH"},
	{BMS_ERR_COMMUNICATION_FAILURE, "BMS COMMS"},
};

uint16_t display_ui_rgb565(uint8_t r, uint8_t g, uint8_t b)
{
	return ((uint16_t)(r & 0xF8U) << 8) | ((uint16_t)(g & 0xFCU) << 3) | (b >> 3);
}

uint16_t display_ui_palette(enum display_ui_palette_role role)
{
	switch (role) {
	case DISPLAY_UI_COLOR_BACKGROUND:
		return display_ui_rgb565(0x05, 0x07, 0x0A);
	case DISPLAY_UI_COLOR_SURFACE:
		return display_ui_rgb565(0x10, 0x18, 0x20);
	case DISPLAY_UI_COLOR_TEXT:
		return display_ui_rgb565(0xF7, 0xFB, 0xFF);
	case DISPLAY_UI_COLOR_MUTED:
		return display_ui_rgb565(0x9A, 0xA7, 0xB2);
	case DISPLAY_UI_COLOR_CYAN:
		return display_ui_rgb565(0x00, 0xE5, 0xFF);
	case DISPLAY_UI_COLOR_GREEN:
		return display_ui_rgb565(0x39, 0xFF, 0x88);
	case DISPLAY_UI_COLOR_YELLOW:
		return display_ui_rgb565(0xFF, 0xD6, 0x00);
	case DISPLAY_UI_COLOR_ORANGE:
		return display_ui_rgb565(0xFF, 0x9F, 0x0A);
	case DISPLAY_UI_COLOR_RED:
		return display_ui_rgb565(0xFF, 0x35, 0x47);
	case DISPLAY_UI_COLOR_BLUE:
		return display_ui_rgb565(0x3D, 0x7E, 0xFF);
	default:
		return 0;
	}
}

enum display_ui_page display_ui_next_page(enum display_ui_page page)
{
	return page >= DISPLAY_UI_PAGE_COUNT - 1 ? DISPLAY_UI_PAGE_OVERVIEW : page + 1;
}

enum display_ui_severity display_ui_model_severity(const struct display_ui_model *model)
{
	if (model != NULL && model->error_flags != 0U) {
		return DISPLAY_UI_SEVERITY_FAULT;
	}

	if (model == NULL || !model->data_valid || !model->data_fresh ||
	    model->warning_flags != 0U) {
		return DISPLAY_UI_SEVERITY_WARNING;
	}

	return DISPLAY_UI_SEVERITY_NORMAL;
}

static const uint8_t *find_glyph(char character)
{
	for (size_t i = 0; i < ARRAY_SIZE_LOCAL(font); i++) {
		if (font[i].character == character) {
			return font[i].columns;
		}
	}

	return font[8].columns;
}

static void put_pixel(uint16_t *frame, int x, int y, uint16_t color)
{
	if (x >= 0 && x < DISPLAY_UI_WIDTH && y >= 0 && y < DISPLAY_UI_HEIGHT) {
		frame[y * DISPLAY_UI_WIDTH + x] = color;
	}
}

static void fill_rect(uint16_t *frame, int x, int y, int width, int height, uint16_t color)
{
	int x_start = x < 0 ? 0 : x;
	int y_start = y < 0 ? 0 : y;
	int x_end = x + width > DISPLAY_UI_WIDTH ? DISPLAY_UI_WIDTH : x + width;
	int y_end = y + height > DISPLAY_UI_HEIGHT ? DISPLAY_UI_HEIGHT : y + height;

	for (int row = y_start; row < y_end; row++) {
		for (int column = x_start; column < x_end; column++) {
			frame[row * DISPLAY_UI_WIDTH + column] = color;
		}
	}
}

static void draw_rect(uint16_t *frame, int x, int y, int width, int height, uint16_t color)
{
	fill_rect(frame, x, y, width, 1, color);
	fill_rect(frame, x, y + height - 1, width, 1, color);
	fill_rect(frame, x, y, 1, height, color);
	fill_rect(frame, x + width - 1, y, 1, height, color);
}

static void draw_line(uint16_t *frame, int x0, int y0, int x1, int y1, uint16_t color)
{
	int dx = abs(x1 - x0);
	int sx = x0 < x1 ? 1 : -1;
	int dy = -abs(y1 - y0);
	int sy = y0 < y1 ? 1 : -1;
	int error = dx + dy;

	while (true) {
		put_pixel(frame, x0, y0, color);
		if (x0 == x1 && y0 == y1) {
			break;
		}
		int twice_error = 2 * error;
		if (twice_error >= dy) {
			error += dy;
			x0 += sx;
		}
		if (twice_error <= dx) {
			error += dx;
			y0 += sy;
		}
	}
}

static void draw_circle(uint16_t *frame, int center_x, int center_y, int radius, uint16_t color)
{
	int x = radius;
	int y = 0;
	int error = 1 - radius;

	while (x >= y) {
		put_pixel(frame, center_x + x, center_y + y, color);
		put_pixel(frame, center_x + y, center_y + x, color);
		put_pixel(frame, center_x - y, center_y + x, color);
		put_pixel(frame, center_x - x, center_y + y, color);
		put_pixel(frame, center_x - x, center_y - y, color);
		put_pixel(frame, center_x - y, center_y - x, color);
		put_pixel(frame, center_x + y, center_y - x, color);
		put_pixel(frame, center_x + x, center_y - y, color);
		y++;
		if (error < 0) {
			error += 2 * y + 1;
		} else {
			x--;
			error += 2 * (y - x) + 1;
		}
	}
}

static int text_width(const char *text, int scale)
{
	return text == NULL || text[0] == '\0' ? 0 : (int)strlen(text) * 6 * scale - scale;
}

static void draw_character(uint16_t *frame, int x, int y, char character, int scale,
			   uint16_t color)
{
	const uint8_t *columns = find_glyph(character);

	for (int column = 0; column < 5; column++) {
		for (int row = 0; row < 7; row++) {
			if ((columns[column] & (1U << row)) != 0U) {
				fill_rect(frame, x + column * scale, y + row * scale, scale, scale,
					  color);
			}
		}
	}
}

static void draw_text(uint16_t *frame, int x, int y, const char *text, int scale, uint16_t color)
{
	for (size_t i = 0; text != NULL && text[i] != '\0'; i++) {
		draw_character(frame, x + (int)i * 6 * scale, y, text[i], scale, color);
	}
}

static void draw_text_centered(uint16_t *frame, int center_x, int y, const char *text, int scale,
			       uint16_t color)
{
	draw_text(frame, center_x - text_width(text, scale) / 2, y, text, scale, color);
}

static uint16_t severity_color(enum display_ui_severity severity)
{
	switch (severity) {
	case DISPLAY_UI_SEVERITY_FAULT:
		return display_ui_palette(DISPLAY_UI_COLOR_RED);
	case DISPLAY_UI_SEVERITY_WARNING:
		return display_ui_palette(DISPLAY_UI_COLOR_ORANGE);
	default:
		return display_ui_palette(DISPLAY_UI_COLOR_GREEN);
	}
}

static const char *status_text(const struct display_ui_model *model)
{
	if (!model->data_valid) {
		return "WAIT";
	}
	if (model->error_flags != 0U) {
		return "FAULT";
	}
	if (!model->data_fresh) {
		return "STALE";
	}
	if (model->warning_flags != 0U) {
		return "WARN";
	}

	switch (model->state) {
	case DISPLAY_UI_STATE_OFF:
		return "OFF";
	case DISPLAY_UI_STATE_CHARGING:
		return "CHARGE";
	case DISPLAY_UI_STATE_DISCHARGING:
		return "DISCHG";
	case DISPLAY_UI_STATE_SHUTDOWN:
		return "SHUT";
	default:
		return "READY";
	}
}

static void render_header(uint16_t *frame, const struct display_ui_model *model,
			  const char *title)
{
	uint16_t color = severity_color(display_ui_model_severity(model));
	const char *status = status_text(model);

	fill_rect(frame, 1, 1, DISPLAY_UI_WIDTH - 2, 14,
		  display_ui_palette(DISPLAY_UI_COLOR_SURFACE));
	fill_rect(frame, 1, 14, DISPLAY_UI_WIDTH - 2, 1, color);
	draw_text(frame, 4, 4, title, 1, display_ui_palette(DISPLAY_UI_COLOR_TEXT));
	draw_text(frame, DISPLAY_UI_WIDTH - 4 - text_width(status, 1), 4, status, 1, color);
}

static void render_footer(uint16_t *frame, enum display_ui_page page)
{
	int total_width = (DISPLAY_UI_PAGE_COUNT - 1) * 7 + 10;
	int x = (DISPLAY_UI_WIDTH - total_width) / 2;

	fill_rect(frame, 1, 147, DISPLAY_UI_WIDTH - 2, 12,
		  display_ui_palette(DISPLAY_UI_COLOR_SURFACE));
	for (int i = 0; i < DISPLAY_UI_PAGE_COUNT; i++) {
		int width = i == page ? 10 : 3;
		uint16_t color = i == page ? display_ui_palette(DISPLAY_UI_COLOR_CYAN)
					   : display_ui_palette(DISPLAY_UI_COLOR_MUTED);
		fill_rect(frame, x, 152, width, 3, color);
		x += width + 4;
	}
}

static struct cell_stats get_cell_stats(const struct display_ui_model *model)
{
	struct cell_stats stats = {
		.minimum_v = INFINITY,
		.maximum_v = -INFINITY,
		.minimum_index = -1,
		.maximum_index = -1,
	};
	if (!model->data_fresh) {
		stats.delta_v = NAN;
		return stats;
	}

	for (int i = 0; i < DISPLAY_UI_VISIBLE_CELLS; i++) {
		if (!model->cell_valid[i] || !isfinite(model->cell_voltages_v[i])) {
			continue;
		}
		float voltage = model->cell_voltages_v[i];
		if (voltage < stats.minimum_v) {
			stats.minimum_v = voltage;
			stats.minimum_index = i;
		}
		if (voltage > stats.maximum_v) {
			stats.maximum_v = voltage;
			stats.maximum_index = i;
		}
		stats.count++;
	}

	stats.delta_v = stats.count > 0 ? stats.maximum_v - stats.minimum_v : NAN;
	return stats;
}

static float hottest_temperature(const struct display_ui_model *model)
{
	float hottest = -INFINITY;
	if (!model->temperatures_fresh) {
		return NAN;
	}

	for (int i = 0; i < DISPLAY_UI_EXT_TEMP_COUNT; i++) {
		if ((model->ext_temp_present_mask & (1U << i)) != 0U &&
		    (model->ext_temp_invalid_mask & (1U << i)) == 0U &&
		    isfinite(model->ext_temps_deg_c[i])) {
			hottest = fmaxf(hottest, model->ext_temps_deg_c[i]);
		}
	}

	if (model->ic_temp_valid && isfinite(model->ic_temp_deg_c)) {
		hottest = fmaxf(hottest, model->ic_temp_deg_c);
	}
	if (model->mosfet_temp_valid && isfinite(model->mosfet_temp_deg_c)) {
		hottest = fmaxf(hottest, model->mosfet_temp_deg_c);
	}
	if (model->shunt_temp_valid && isfinite(model->shunt_temp_deg_c)) {
		hottest = fmaxf(hottest, model->shunt_temp_deg_c);
	}

	return hottest;
}

static void render_metric_tile(uint16_t *frame, int x, const char *label, const char *value,
			       uint16_t value_color)
{
	fill_rect(frame, x, 64, 35, 25, display_ui_palette(DISPLAY_UI_COLOR_SURFACE));
	draw_text_centered(frame, x + 17, 68, label, 1,
			   display_ui_palette(DISPLAY_UI_COLOR_MUTED));
	draw_text_centered(frame, x + 17, 79, value, 1, value_color);
}

static void render_overview(uint16_t *frame, const struct display_ui_model *model)
{
	char value[24];
	struct cell_stats stats = get_cell_stats(model);
	float hottest = hottest_temperature(model);
	uint16_t soc_color = display_ui_palette(DISPLAY_UI_COLOR_CYAN);
	uint16_t voltage_color = display_ui_palette(DISPLAY_UI_COLOR_MUTED);
	uint16_t current_color = display_ui_palette(DISPLAY_UI_COLOR_MUTED);
	uint16_t delta_color = display_ui_palette(DISPLAY_UI_COLOR_CYAN);
	uint16_t temperature_color = display_ui_palette(DISPLAY_UI_COLOR_GREEN);

	render_header(frame, model, "BMS");
	draw_text(frame, 4, 19, "SOC", 1, display_ui_palette(DISPLAY_UI_COLOR_MUTED));
	if (!model->soc_valid || !isfinite(model->soc_pct)) {
		strcpy(value, "--%");
		soc_color = display_ui_palette(DISPLAY_UI_COLOR_MUTED);
	} else {
		float soc = fminf(fmaxf(model->soc_pct, 0.0F), 100.0F);
		snprintf(value, sizeof(value), "%.0f%%", (double)soc);
		if (soc < DISPLAY_UI_SOC_LOW_PCT) {
			soc_color = display_ui_palette(DISPLAY_UI_COLOR_RED);
		} else if (soc < DISPLAY_UI_SOC_WARN_PCT) {
			soc_color = display_ui_palette(DISPLAY_UI_COLOR_ORANGE);
		}
	}
	draw_text_centered(frame, DISPLAY_UI_WIDTH / 2, 27, value, 3, soc_color);
	draw_rect(frame, 9, 52, 62, 7, display_ui_palette(DISPLAY_UI_COLOR_MUTED));
	if (model->soc_valid && isfinite(model->soc_pct)) {
		int fill = (int)(fminf(fmaxf(model->soc_pct, 0.0F), 100.0F) * 58.0F / 100.0F);
		fill_rect(frame, 11, 54, fill, 3, soc_color);
	}

	if (model->data_valid && model->data_fresh && isfinite(model->pack_voltage_v)) {
		snprintf(value, sizeof(value), "%.1fV", (double)model->pack_voltage_v);
		voltage_color = display_ui_palette(DISPLAY_UI_COLOR_CYAN);
	} else {
		strcpy(value, "--.-V");
	}
	render_metric_tile(frame, 3, "PACK", value, voltage_color);

	if (model->data_valid && model->data_fresh && isfinite(model->pack_current_a)) {
		snprintf(value, sizeof(value), "%+.0fA", (double)model->pack_current_a);
		if (model->pack_current_a > 0.5F) {
			current_color = display_ui_palette(DISPLAY_UI_COLOR_GREEN);
		} else if (model->pack_current_a < -0.5F) {
			current_color = display_ui_palette(DISPLAY_UI_COLOR_YELLOW);
		}
	} else {
		strcpy(value, "---A");
	}
	render_metric_tile(frame, 42, "AMPS", value, current_color);

	fill_rect(frame, 3, 94, 74, 34, display_ui_palette(DISPLAY_UI_COLOR_SURFACE));
	draw_text_centered(frame, 20, 98, "CELL DV", 1,
			   display_ui_palette(DISPLAY_UI_COLOR_MUTED));
	if (isfinite(stats.delta_v)) {
		snprintf(value, sizeof(value), "%.0fMV", (double)(stats.delta_v * 1000.0F));
		if (stats.delta_v >= DISPLAY_UI_DELTA_HIGH_V) {
			delta_color = display_ui_palette(DISPLAY_UI_COLOR_RED);
		} else if (stats.delta_v >= DISPLAY_UI_DELTA_WARN_V) {
			delta_color = display_ui_palette(DISPLAY_UI_COLOR_ORANGE);
		}
	} else {
		strcpy(value, "---MV");
	}
	draw_text_centered(frame, 20, 112, value, 1, delta_color);

	draw_text_centered(frame, 59, 98, "HOT", 1,
			   display_ui_palette(DISPLAY_UI_COLOR_MUTED));
	if (isfinite(hottest)) {
		snprintf(value, sizeof(value), "%.0fC", (double)hottest);
		if (model->ext_temp_overtemp_mask != 0U ||
		    (model->error_flags & DISPLAY_UI_TEMP_ERROR_MASK) != 0U) {
			temperature_color = display_ui_palette(DISPLAY_UI_COLOR_ORANGE);
		}
	} else {
		strcpy(value, "--C");
		temperature_color = display_ui_palette(DISPLAY_UI_COLOR_MUTED);
	}
	draw_text_centered(frame, 59, 112, value, 1, temperature_color);

	uint16_t summary_color = display_ui_palette(DISPLAY_UI_COLOR_MUTED);
	if (model->data_fresh) {
		snprintf(value, sizeof(value), "%u CELLS", stats.count);
		summary_color = display_ui_palette(DISPLAY_UI_COLOR_TEXT);
	} else {
		strcpy(value, "-- CELLS");
	}
	draw_text(frame, 4, 135, value, 1, summary_color);
	unsigned int balancing = 0;
	for (int i = 0; i < DISPLAY_UI_VISIBLE_CELLS; i++) {
		balancing += model->cell_balancing[i] ? 1U : 0U;
	}
	if (model->data_fresh) {
		snprintf(value, sizeof(value), "BAL %u", balancing);
	} else {
		strcpy(value, "BAL --");
	}
	draw_text(frame, DISPLAY_UI_WIDTH - 4 - text_width(value, 1), 135, value, 1,
		  model->data_fresh && balancing > 0
			  ? display_ui_palette(DISPLAY_UI_COLOR_BLUE)
			  : display_ui_palette(DISPLAY_UI_COLOR_MUTED));
}

static uint16_t cell_color(const struct display_ui_model *model, int index,
			   const struct cell_stats *stats)
{
	float voltage = model->cell_voltages_v[index];

	if (!model->data_fresh || !model->cell_valid[index] || !isfinite(voltage)) {
		return display_ui_palette(DISPLAY_UI_COLOR_MUTED);
	}
	if ((isfinite(model->cell_uv_limit_v) && voltage <= model->cell_uv_limit_v) ||
	    (isfinite(model->cell_ov_limit_v) && voltage >= model->cell_ov_limit_v)) {
		return display_ui_palette(DISPLAY_UI_COLOR_RED);
	}
	if (model->cell_balancing[index]) {
		return display_ui_palette(DISPLAY_UI_COLOR_BLUE);
	}
	if (index == stats->minimum_index) {
		return display_ui_palette(DISPLAY_UI_COLOR_YELLOW);
	}
	if (index == stats->maximum_index) {
		return display_ui_palette(DISPLAY_UI_COLOR_CYAN);
	}
	return display_ui_palette(DISPLAY_UI_COLOR_TEXT);
}

static void render_cells(uint16_t *frame, const struct display_ui_model *model)
{
	char value[24];
	struct cell_stats stats = get_cell_stats(model);
	float low = isfinite(model->cell_uv_limit_v) ? model->cell_uv_limit_v : 2.8F;
	float high = isfinite(model->cell_ov_limit_v) ? model->cell_ov_limit_v : 4.25F;

	render_header(frame, model, "CELLS");
	for (int i = 0; i < DISPLAY_UI_VISIBLE_CELLS; i++) {
		int y = 18 + i * 21;
		uint16_t color = cell_color(model, i, &stats);
		if ((i & 1) != 0) {
			fill_rect(frame, 2, y - 2, 76, 19,
				  display_ui_palette(DISPLAY_UI_COLOR_SURFACE));
		}
		snprintf(value, sizeof(value), "C%d", i + 1);
		draw_text(frame, 4, y, value, 1, display_ui_palette(DISPLAY_UI_COLOR_MUTED));
		if (model->data_fresh && model->cell_valid[i] &&
		    isfinite(model->cell_voltages_v[i])) {
			snprintf(value, sizeof(value), "%.3fV", (double)model->cell_voltages_v[i]);
		} else {
			strcpy(value, "--.---V");
		}
		draw_text(frame, 20, y, value, 1, color);

		const char *marker = "";
		if (model->cell_balancing[i]) {
			marker = "B";
		} else if (i == stats.minimum_index) {
			marker = "L";
		} else if (i == stats.maximum_index) {
			marker = "H";
		}
		draw_text(frame, 70, y, marker, 1, color);

		draw_rect(frame, 20, y + 11, 46, 4, display_ui_palette(DISPLAY_UI_COLOR_MUTED));
		if (model->data_fresh && model->cell_valid[i] &&
		    isfinite(model->cell_voltages_v[i]) && high > low) {
			float fraction = (model->cell_voltages_v[i] - low) / (high - low);
			int fill = (int)(fminf(fmaxf(fraction, 0.0F), 1.0F) * 42.0F);
			fill_rect(frame, 22, y + 13, fill, 1, color);
		}
	}
}

static void render_temperature_row(uint16_t *frame, int row, const char *label, float temperature,
				   bool present, bool invalid, bool disconnected, bool overtemp,
				   bool fresh)
{
	char value[24];
	int y = 19 + row * 16;
	uint16_t color = display_ui_palette(DISPLAY_UI_COLOR_TEXT);

	if ((row & 1) != 0) {
		fill_rect(frame, 2, y - 3, 76, 14, display_ui_palette(DISPLAY_UI_COLOR_SURFACE));
	}
	draw_text(frame, 4, y, label, 1, display_ui_palette(DISPLAY_UI_COLOR_MUTED));
	if (!present && disconnected) {
		strcpy(value, "LOST");
		color = display_ui_palette(DISPLAY_UI_COLOR_RED);
	} else if (!present) {
		strcpy(value, "--");
		color = display_ui_palette(DISPLAY_UI_COLOR_MUTED);
	} else if (!fresh) {
		strcpy(value, "STALE");
		color = display_ui_palette(DISPLAY_UI_COLOR_ORANGE);
	} else if (invalid || !isfinite(temperature)) {
		strcpy(value, "INVALID");
		color = display_ui_palette(DISPLAY_UI_COLOR_RED);
	} else if (overtemp) {
		snprintf(value, sizeof(value), "%.1fC", (double)temperature);
		color = display_ui_palette(DISPLAY_UI_COLOR_ORANGE);
	} else if (disconnected) {
		strcpy(value, "LATCH");
		color = display_ui_palette(DISPLAY_UI_COLOR_ORANGE);
	} else {
		snprintf(value, sizeof(value), "%.1fC", (double)temperature);
		color = display_ui_palette(DISPLAY_UI_COLOR_GREEN);
	}
	draw_text(frame, 30, y, value, 1, color);
	fill_rect(frame, 72, y + 2, 4, 4, color);
}

static void render_temperatures(uint16_t *frame, const struct display_ui_model *model)
{
	static const char *const external_labels[DISPLAY_UI_EXT_TEMP_COUNT] = {
		"NTC1", "NTC2", "NTC3", "NTC4", "NTC5",
	};
	bool fet_hot = model->mosfet_temp_valid && isfinite(model->board_ot_limit_deg_c) &&
		       isfinite(model->mosfet_temp_deg_c) &&
		       model->mosfet_temp_deg_c >= model->board_ot_limit_deg_c;
	bool shunt_hot = model->shunt_temp_valid && isfinite(model->board_ot_limit_deg_c) &&
			 isfinite(model->shunt_temp_deg_c) &&
			 model->shunt_temp_deg_c >= model->board_ot_limit_deg_c;

	render_header(frame, model, "TEMPS");
	for (int i = 0; i < DISPLAY_UI_EXT_TEMP_COUNT; i++) {
		uint32_t bit = 1U << i;
		render_temperature_row(frame, i, external_labels[i], model->ext_temps_deg_c[i],
				       (model->ext_temp_present_mask & bit) != 0U,
				       (model->ext_temp_invalid_mask & bit) != 0U,
				       (model->ext_temp_disconnected_mask & bit) != 0U,
				       (model->ext_temp_overtemp_mask & bit) != 0U,
				       model->temperatures_fresh);
	}
	render_temperature_row(frame, 5, "FET", model->mosfet_temp_deg_c, true,
			       !model->mosfet_temp_valid, false,
			       fet_hot,
			       model->temperatures_fresh);
	render_temperature_row(frame, 6, "SHNT", model->shunt_temp_deg_c, true,
			       !model->shunt_temp_valid, false,
			       shunt_hot,
			       model->temperatures_fresh);
	render_temperature_row(frame, 7, "AFE", model->ic_temp_deg_c, true,
			       !model->ic_temp_valid, false,
			       (model->error_flags & BMS_ERR_INT_OVERTEMP) != 0U,
			       model->temperatures_fresh);
}

static unsigned int count_fault_entries(const struct display_ui_model *model)
{
	unsigned int count = 0;

	for (size_t i = 0; i < ARRAY_SIZE_LOCAL(fault_labels); i++) {
		count += (model->error_flags & fault_labels[i].flag) != 0U ? 1U : 0U;
	}
	count += model->warning_flags != 0U ? 1U : 0U;
	return count;
}

static void render_faults(uint16_t *frame, const struct display_ui_model *model)
{
	char value[24];
	unsigned int total = count_fault_entries(model);
	unsigned int shown = 0;

	render_header(frame, model, "FAULTS");
	if (total == 0U && (!model->data_valid || !model->data_fresh)) {
		uint16_t orange = display_ui_palette(DISPLAY_UI_COLOR_ORANGE);
		draw_line(frame, 40, 38, 20, 76, orange);
		draw_line(frame, 20, 76, 60, 76, orange);
		draw_line(frame, 60, 76, 40, 38, orange);
		draw_text_centered(frame, 40, 51, "!", 2, orange);
		draw_text_centered(frame, 40, 94,
				   model->data_valid ? "DATA STALE" : "NO SNAPSHOT", 1,
				   orange);
		draw_text_centered(frame, 40, 116, "CHECK BMS", 1,
				   display_ui_palette(DISPLAY_UI_COLOR_MUTED));
		return;
	}
	if (total == 0U && model->data_valid && model->data_fresh) {
		uint16_t green = display_ui_palette(DISPLAY_UI_COLOR_GREEN);
		draw_circle(frame, 40, 57, 22, green);
		draw_circle(frame, 40, 57, 21, green);
		draw_line(frame, 28, 57, 37, 66, green);
		draw_line(frame, 37, 66, 54, 46, green);
		draw_text_centered(frame, 40, 91, "SYSTEM", 1,
				   display_ui_palette(DISPLAY_UI_COLOR_TEXT));
		draw_text_centered(frame, 40, 104, "NORMAL", 1, green);
		draw_text_centered(frame, 40, 127, status_text(model), 1,
				   display_ui_palette(DISPLAY_UI_COLOR_MUTED));
		return;
	}

	snprintf(value, sizeof(value), "%u ACTIVE", total);
	draw_text(frame, 4, 20, value, 1,
		  total > 0 ? display_ui_palette(DISPLAY_UI_COLOR_RED)
			    : display_ui_palette(DISPLAY_UI_COLOR_ORANGE));
	for (size_t i = 0; i < ARRAY_SIZE_LOCAL(fault_labels) && shown < 7U; i++) {
		if ((model->error_flags & fault_labels[i].flag) == 0U) {
			continue;
		}
		int y = 36 + (int)shown * 14;
		fill_rect(frame, 5, y + 2, 5, 5, display_ui_palette(DISPLAY_UI_COLOR_RED));
		draw_text(frame, 15, y, fault_labels[i].text, 1,
			  display_ui_palette(DISPLAY_UI_COLOR_TEXT));
		shown++;
	}
	if (model->warning_flags != 0U && shown < 7U) {
		int y = 36 + (int)shown * 14;
		fill_rect(frame, 5, y + 2, 5, 5, display_ui_palette(DISPLAY_UI_COLOR_ORANGE));
		draw_text(frame, 15, y, "NTC WARN", 1,
			  display_ui_palette(DISPLAY_UI_COLOR_TEXT));
		shown++;
	}
	if (total > shown) {
		snprintf(value, sizeof(value), "+%u MORE", total - shown);
		draw_text(frame, 15, 36 + (int)shown * 14, value, 1,
			  display_ui_palette(DISPLAY_UI_COLOR_ORANGE));
	}
}

int display_ui_render_frame(uint16_t *frame, size_t pixel_count,
			    const struct display_ui_model *model, enum display_ui_page page)
{
	if (frame == NULL || model == NULL || pixel_count < DISPLAY_UI_PIXELS ||
	    page >= DISPLAY_UI_PAGE_COUNT) {
		return -EINVAL;
	}

	fill_rect(frame, 0, 0, DISPLAY_UI_WIDTH, DISPLAY_UI_HEIGHT,
		  display_ui_palette(DISPLAY_UI_COLOR_BACKGROUND));
	draw_rect(frame, 0, 0, DISPLAY_UI_WIDTH, DISPLAY_UI_HEIGHT,
		  display_ui_palette(DISPLAY_UI_COLOR_MUTED));

	switch (page) {
	case DISPLAY_UI_PAGE_OVERVIEW:
		render_overview(frame, model);
		break;
	case DISPLAY_UI_PAGE_CELLS:
		render_cells(frame, model);
		break;
	case DISPLAY_UI_PAGE_TEMPERATURES:
		render_temperatures(frame, model);
		break;
	case DISPLAY_UI_PAGE_FAULTS:
		render_faults(frame, model);
		break;
	default:
		return -EINVAL;
	}

	render_footer(frame, page);
	return 0;
}

int display_ui_render_diagnostic_frame(uint16_t *frame, size_t pixel_count, int touch_x,
				       int touch_y, bool have_touch)
{
	if (frame == NULL || pixel_count < DISPLAY_UI_PIXELS) {
		return -EINVAL;
	}

	uint16_t white = display_ui_rgb565(255, 255, 255);
	fill_rect(frame, 0, 0, DISPLAY_UI_WIDTH, DISPLAY_UI_HEIGHT,
		  display_ui_palette(DISPLAY_UI_COLOR_BACKGROUND));
	fill_rect(frame, 1, 1, 26, DISPLAY_UI_HEIGHT - 2, display_ui_rgb565(255, 0, 0));
	fill_rect(frame, 27, 1, 26, DISPLAY_UI_HEIGHT - 2, display_ui_rgb565(0, 255, 0));
	fill_rect(frame, 53, 1, 26, DISPLAY_UI_HEIGHT - 2, display_ui_rgb565(0, 0, 255));
	draw_rect(frame, 0, 0, DISPLAY_UI_WIDTH, DISPLAY_UI_HEIGHT, white);

	if (have_touch) {
		touch_x = touch_x < 0 ? 0 : (touch_x >= DISPLAY_UI_WIDTH ? DISPLAY_UI_WIDTH - 1
									     : touch_x);
		touch_y = touch_y < 0 ? 0 : (touch_y >= DISPLAY_UI_HEIGHT ? DISPLAY_UI_HEIGHT - 1
									       : touch_y);
		draw_line(frame, touch_x - 4, touch_y, touch_x + 4, touch_y, white);
		draw_line(frame, touch_x, touch_y - 4, touch_x, touch_y + 4, white);
	}

	return 0;
}
