/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef DISPLAY_UI_RENDER_H_
#define DISPLAY_UI_RENDER_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DISPLAY_UI_WIDTH          80
#define DISPLAY_UI_HEIGHT         160
#define DISPLAY_UI_PIXELS         (DISPLAY_UI_WIDTH * DISPLAY_UI_HEIGHT)
#define DISPLAY_UI_VISIBLE_CELLS  6
#define DISPLAY_UI_EXT_TEMP_COUNT 5

enum display_ui_page {
	DISPLAY_UI_PAGE_OVERVIEW,
	DISPLAY_UI_PAGE_CELLS,
	DISPLAY_UI_PAGE_TEMPERATURES,
	DISPLAY_UI_PAGE_FAULTS,
	DISPLAY_UI_PAGE_COUNT,
};

enum display_ui_palette_role {
	DISPLAY_UI_COLOR_BACKGROUND,
	DISPLAY_UI_COLOR_SURFACE,
	DISPLAY_UI_COLOR_TEXT,
	DISPLAY_UI_COLOR_MUTED,
	DISPLAY_UI_COLOR_CYAN,
	DISPLAY_UI_COLOR_GREEN,
	DISPLAY_UI_COLOR_YELLOW,
	DISPLAY_UI_COLOR_ORANGE,
	DISPLAY_UI_COLOR_RED,
	DISPLAY_UI_COLOR_BLUE,
};

enum display_ui_operating_state {
	DISPLAY_UI_STATE_OFF,
	DISPLAY_UI_STATE_CHARGING,
	DISPLAY_UI_STATE_DISCHARGING,
	DISPLAY_UI_STATE_NORMAL,
	DISPLAY_UI_STATE_SHUTDOWN,
};

enum display_ui_severity {
	DISPLAY_UI_SEVERITY_NORMAL,
	DISPLAY_UI_SEVERITY_WARNING,
	DISPLAY_UI_SEVERITY_FAULT,
};

struct display_ui_model {
	bool data_valid;
	bool data_fresh;
	bool soc_valid;
	bool temperatures_fresh;
	bool thermal_shutdown_latched;
	enum display_ui_operating_state state;
	float soc_pct;
	float pack_voltage_v;
	float pack_current_a;
	float cell_uv_limit_v;
	float cell_ov_limit_v;
	float cell_voltages_v[DISPLAY_UI_VISIBLE_CELLS];
	bool cell_valid[DISPLAY_UI_VISIBLE_CELLS];
	bool cell_balancing[DISPLAY_UI_VISIBLE_CELLS];
	uint8_t cell_count;
	float ext_temps_deg_c[DISPLAY_UI_EXT_TEMP_COUNT];
	uint32_t ext_temp_present_mask;
	uint32_t ext_temp_invalid_mask;
	uint32_t ext_temp_disconnected_mask;
	uint32_t ext_temp_overtemp_mask;
	float ic_temp_deg_c;
	float mosfet_temp_deg_c;
	float shunt_temp_deg_c;
	bool ic_temp_valid;
	bool mosfet_temp_valid;
	bool shunt_temp_valid;
	float board_ot_limit_deg_c;
	uint32_t error_flags;
	uint32_t warning_flags;
};

uint16_t display_ui_rgb565(uint8_t r, uint8_t g, uint8_t b);
uint16_t display_ui_palette(enum display_ui_palette_role role);
enum display_ui_page display_ui_next_page(enum display_ui_page page);
enum display_ui_severity display_ui_model_severity(const struct display_ui_model *model);
int display_ui_render_frame(uint16_t *frame, size_t pixel_count,
			    const struct display_ui_model *model, enum display_ui_page page);
int display_ui_render_diagnostic_frame(uint16_t *frame, size_t pixel_count, int touch_x,
				       int touch_y, bool have_touch);

#endif /* DISPLAY_UI_RENDER_H_ */
