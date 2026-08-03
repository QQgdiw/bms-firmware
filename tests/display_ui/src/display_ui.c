/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/ztest.h>
#include <zephyr/sys/util.h>

#include "display_ui.h"
#include "display_ui_render.h"

#include <bms/bms_common.h>

#include <errno.h>
#include <math.h>
#include <string.h>

static uint16_t frame[DISPLAY_UI_PIXELS + 2];
static uint16_t expected_temperature_row[DISPLAY_UI_WIDTH * 16];

static struct display_ui_model valid_model(void)
{
	struct display_ui_model model = {
		.data_valid = true,
		.data_fresh = true,
		.soc_valid = true,
		.temperatures_fresh = true,
		.state = DISPLAY_UI_STATE_NORMAL,
		.soc_pct = 76.0F,
		.pack_voltage_v = 24.7F,
		.pack_current_a = -83.0F,
		.cell_uv_limit_v = 2.8F,
		.cell_ov_limit_v = 4.25F,
		.cell_count = DISPLAY_UI_VISIBLE_CELLS,
		.ext_temp_present_mask = BIT(0) | BIT(1),
		.ic_temp_deg_c = 33.0F,
		.mosfet_temp_deg_c = 48.0F,
		.shunt_temp_deg_c = 52.0F,
		.ic_temp_valid = true,
		.mosfet_temp_valid = true,
		.shunt_temp_valid = true,
		.board_ot_limit_deg_c = 100.0F,
	};

	for (int i = 0; i < DISPLAY_UI_VISIBLE_CELLS; i++) {
		model.cell_valid[i] = true;
		model.cell_voltages_v[i] = 4.08F + (float)i * 0.004F;
	}
	model.cell_balancing[4] = true;
	model.ext_temps_deg_c[0] = 38.0F;
	model.ext_temps_deg_c[1] = 41.0F;
	return model;
}

static size_t color_count(uint16_t color)
{
	size_t count = 0;

	for (size_t i = 0; i < DISPLAY_UI_PIXELS; i++) {
		count += frame[i] == color ? 1U : 0U;
	}
	return count;
}

static size_t color_count_region(int x, int y, int width, int height, uint16_t color)
{
	size_t count = 0;

	for (int row = y; row < y + height; row++) {
		for (int column = x; column < x + width; column++) {
			count += frame[row * DISPLAY_UI_WIDTH + column] == color ? 1U : 0U;
		}
	}
	return count;
}

static void render_with_guards(const struct display_ui_model *model, enum display_ui_page page)
{
	frame[DISPLAY_UI_PIXELS] = 0x1357;
	frame[DISPLAY_UI_PIXELS + 1] = 0x2468;
	zassert_ok(display_ui_render_frame(frame, DISPLAY_UI_PIXELS, model, page));
	zassert_equal(0x1357, frame[DISPLAY_UI_PIXELS]);
	zassert_equal(0x2468, frame[DISPLAY_UI_PIXELS + 1]);
}

ZTEST(display_ui_helpers, test_clamps_coordinates_to_panel)
{
	zassert_equal(0, display_ui_clamp_x(-1));
	zassert_equal(79, display_ui_clamp_x(90));
	zassert_equal(20, display_ui_clamp_x(20));
	zassert_equal(0, display_ui_clamp_y(-1));
	zassert_equal(159, display_ui_clamp_y(170));
	zassert_equal(100, display_ui_clamp_y(100));
}

ZTEST(display_ui_helpers, test_converts_primary_colors_to_rgb565)
{
	zassert_equal(0xF800, display_ui_rgb565(255, 0, 0));
	zassert_equal(0x07E0, display_ui_rgb565(0, 255, 0));
	zassert_equal(0x001F, display_ui_rgb565(0, 0, 255));
	zassert_equal(0xFFFF, display_ui_rgb565(255, 255, 255));
	zassert_equal(0x0000, display_ui_rgb565(0, 0, 0));
}

ZTEST(display_ui_helpers, test_touch_press_move_and_release_tracks_position)
{
	struct display_ui_touch_state state = {0};

	zassert_false(display_ui_touch_update(&state, DISPLAY_UI_TOUCH_X, 90, false));
	zassert_false(display_ui_touch_update(&state, DISPLAY_UI_TOUCH_Y, -1, false));
	zassert_true(display_ui_touch_update(&state, DISPLAY_UI_TOUCH_PRESSED, 1, true));
	zassert_true(state.have_position);
	zassert_equal(79, state.x);
	zassert_equal(0, state.y);

	zassert_false(display_ui_touch_update(&state, DISPLAY_UI_TOUCH_X, 79, false));
	zassert_false(display_ui_touch_update(&state, DISPLAY_UI_TOUCH_Y, 25, false));
	zassert_true(display_ui_touch_update(&state, DISPLAY_UI_TOUCH_PRESSED, 1, true));
	zassert_true(state.have_position);
	zassert_equal(25, state.y);

	zassert_true(display_ui_touch_update(&state, DISPLAY_UI_TOUCH_PRESSED, 0, true));
	zassert_false(state.have_position);
	zassert_false(display_ui_touch_update(&state, DISPLAY_UI_TOUCH_PRESSED, 0, true));
}

ZTEST(display_ui_helpers, test_palette_and_page_cycle_are_stable)
{
	zassert_not_equal(display_ui_palette(DISPLAY_UI_COLOR_BACKGROUND),
			  display_ui_palette(DISPLAY_UI_COLOR_SURFACE));
	zassert_not_equal(display_ui_palette(DISPLAY_UI_COLOR_GREEN),
			  display_ui_palette(DISPLAY_UI_COLOR_RED));
	zassert_equal(DISPLAY_UI_PAGE_CELLS,
		      display_ui_next_page(DISPLAY_UI_PAGE_OVERVIEW));
	zassert_equal(DISPLAY_UI_PAGE_OVERVIEW,
		      display_ui_next_page(DISPLAY_UI_PAGE_FAULTS));
}

ZTEST(display_ui_helpers, test_model_severity_prioritizes_faults)
{
	struct display_ui_model model = valid_model();

	zassert_equal(DISPLAY_UI_SEVERITY_NORMAL, display_ui_model_severity(&model));
	model.warning_flags = BIT(0);
	zassert_equal(DISPLAY_UI_SEVERITY_WARNING, display_ui_model_severity(&model));
	model.error_flags = BMS_ERR_CELL_UNDERVOLTAGE;
	zassert_equal(DISPLAY_UI_SEVERITY_FAULT, display_ui_model_severity(&model));
	model.error_flags = 0U;
	model.warning_flags = 0U;
	model.data_fresh = false;
	zassert_equal(DISPLAY_UI_SEVERITY_WARNING, display_ui_model_severity(&model));
}

ZTEST(display_ui_helpers, test_overview_renders_bright_instrument_colors)
{
	struct display_ui_model model = valid_model();

	render_with_guards(&model, DISPLAY_UI_PAGE_OVERVIEW);
	zassert_true(color_count(display_ui_palette(DISPLAY_UI_COLOR_CYAN)) > 20U);
	zassert_true(color_count(display_ui_palette(DISPLAY_UI_COLOR_YELLOW)) > 5U);
	zassert_true(color_count(display_ui_palette(DISPLAY_UI_COLOR_GREEN)) > 5U);
}

ZTEST(display_ui_helpers, test_cells_render_extrema_and_balancing)
{
	struct display_ui_model model = valid_model();

	render_with_guards(&model, DISPLAY_UI_PAGE_CELLS);
	zassert_true(color_count(display_ui_palette(DISPLAY_UI_COLOR_YELLOW)) > 5U);
	zassert_true(color_count(display_ui_palette(DISPLAY_UI_COLOR_CYAN)) > 5U);
	zassert_true(color_count(display_ui_palette(DISPLAY_UI_COLOR_BLUE)) > 5U);
}

ZTEST(display_ui_helpers, test_temperatures_render_absent_and_warning_states)
{
	struct display_ui_model model = valid_model();

	model.ext_temp_overtemp_mask = BIT(1);
	model.ext_temp_invalid_mask = BIT(0);
	render_with_guards(&model, DISPLAY_UI_PAGE_TEMPERATURES);
	zassert_true(color_count(display_ui_palette(DISPLAY_UI_COLOR_ORANGE)) > 5U);
	zassert_true(color_count(display_ui_palette(DISPLAY_UI_COLOR_RED)) > 5U);
	zassert_true(color_count(display_ui_palette(DISPLAY_UI_COLOR_MUTED)) > 5U);
}

ZTEST(display_ui_helpers, test_disconnected_probe_is_distinct_from_optional_absence)
{
	struct display_ui_model model = valid_model();
	uint16_t red = display_ui_palette(DISPLAY_UI_COLOR_RED);

	model.ext_temp_present_mask &= ~BIT(0);
	model.ext_temp_disconnected_mask = BIT(0);
	render_with_guards(&model, DISPLAY_UI_PAGE_TEMPERATURES);
	zassert_true(color_count_region(0, 16, DISPLAY_UI_WIDTH, 16, red) > 5U);

	model.ext_temp_disconnected_mask = 0U;
	render_with_guards(&model, DISPLAY_UI_PAGE_TEMPERATURES);
	zassert_equal(0U, color_count_region(0, 16, DISPLAY_UI_WIDTH, 16, red));

	model.ext_temp_present_mask |= BIT(0);
	model.ext_temp_disconnected_mask = BIT(0);
	render_with_guards(&model, DISPLAY_UI_PAGE_TEMPERATURES);
	zassert_true(color_count_region(0, 16, DISPLAY_UI_WIDTH, 16,
					display_ui_palette(DISPLAY_UI_COLOR_ORANGE)) > 5U);
}

ZTEST(display_ui_helpers, test_stale_temperatures_are_not_rendered_as_current_hot_value)
{
	struct display_ui_model model = valid_model();
	uint16_t green = display_ui_palette(DISPLAY_UI_COLOR_GREEN);

	render_with_guards(&model, DISPLAY_UI_PAGE_OVERVIEW);
	zassert_true(color_count_region(40, 94, 37, 34, green) > 5U);

	model.temperatures_fresh = false;
	render_with_guards(&model, DISPLAY_UI_PAGE_OVERVIEW);
	zassert_equal(0U, color_count_region(40, 94, 37, 34, green));
}

ZTEST(display_ui_helpers, test_board_otf_highlights_only_channel_at_threshold)
{
	struct display_ui_model model = valid_model();
	uint16_t orange = display_ui_palette(DISPLAY_UI_COLOR_ORANGE);

	model.error_flags = BMS_ERR_FET_OVERTEMP;
	model.mosfet_temp_deg_c = 101.0F;
	model.shunt_temp_deg_c = 70.0F;
	render_with_guards(&model, DISPLAY_UI_PAGE_TEMPERATURES);
	zassert_true(color_count_region(0, 96, DISPLAY_UI_WIDTH, 16, orange) > 5U);
	zassert_equal(0U, color_count_region(0, 112, DISPLAY_UI_WIDTH, 16, orange));
}

ZTEST(display_ui_helpers, test_stale_measurements_are_hidden)
{
	struct display_ui_model model = valid_model();
	uint16_t cyan = display_ui_palette(DISPLAY_UI_COLOR_CYAN);

	model.data_fresh = false;
	model.soc_valid = false;
	render_with_guards(&model, DISPLAY_UI_PAGE_OVERVIEW);
	zassert_equal(0U, color_count_region(3, 64, 35, 25, cyan));

	render_with_guards(&model, DISPLAY_UI_PAGE_CELLS);
	zassert_equal(0U, color_count_region(0, 16, DISPLAY_UI_WIDTH, 128, cyan));
	zassert_equal(0U, color_count_region(0, 132, DISPLAY_UI_WIDTH, 12,
					display_ui_palette(DISPLAY_UI_COLOR_TEXT)));
}

ZTEST(display_ui_helpers, test_out_of_range_board_temperature_is_invalid)
{
	struct display_ui_model model = valid_model();
	uint16_t red = display_ui_palette(DISPLAY_UI_COLOR_RED);

	model.mosfet_temp_deg_c = 125.1F;
	model.mosfet_temp_valid = false;
	render_with_guards(&model, DISPLAY_UI_PAGE_TEMPERATURES);
	zassert_true(color_count_region(0, 96, DISPLAY_UI_WIDTH, 16, red) > 5U);
}

ZTEST(display_ui_helpers, test_current_overtemp_precedes_disconnection_history)
{
	struct display_ui_model model = valid_model();

	model.ext_temp_overtemp_mask = BIT(0);
	render_with_guards(&model, DISPLAY_UI_PAGE_TEMPERATURES);
	memcpy(expected_temperature_row, &frame[16 * DISPLAY_UI_WIDTH],
	       sizeof(expected_temperature_row));

	model.ext_temp_disconnected_mask = BIT(0);
	render_with_guards(&model, DISPLAY_UI_PAGE_TEMPERATURES);
	zassert_mem_equal(expected_temperature_row, &frame[16 * DISPLAY_UI_WIDTH],
			  sizeof(expected_temperature_row));
}

ZTEST(display_ui_helpers, test_fault_page_renders_normal_and_active_faults)
{
	struct display_ui_model model = valid_model();

	render_with_guards(&model, DISPLAY_UI_PAGE_FAULTS);
	zassert_true(color_count(display_ui_palette(DISPLAY_UI_COLOR_GREEN)) > 20U);

	model.error_flags = BMS_ERR_CELL_UNDERVOLTAGE | BMS_ERR_COMMUNICATION_FAILURE;
	render_with_guards(&model, DISPLAY_UI_PAGE_FAULTS);
	zassert_true(color_count(display_ui_palette(DISPLAY_UI_COLOR_RED)) > 20U);
}

ZTEST(display_ui_helpers, test_no_snapshot_and_nonfinite_values_render_safely)
{
	struct display_ui_model model = valid_model();

	model.data_valid = false;
	model.data_fresh = false;
	model.soc_pct = INFINITY;
	model.pack_voltage_v = NAN;
	model.pack_current_a = -INFINITY;
	model.cell_valid[2] = false;
	model.cell_voltages_v[2] = NAN;

	render_with_guards(&model, DISPLAY_UI_PAGE_OVERVIEW);
	zassert_true(color_count(display_ui_palette(DISPLAY_UI_COLOR_MUTED)) > 20U);
	render_with_guards(&model, DISPLAY_UI_PAGE_CELLS);
	zassert_true(color_count(display_ui_palette(DISPLAY_UI_COLOR_MUTED)) > 20U);
	render_with_guards(&model, DISPLAY_UI_PAGE_FAULTS);
	zassert_true(color_count(display_ui_palette(DISPLAY_UI_COLOR_ORANGE)) > 20U);
}

ZTEST(display_ui_helpers, test_diagnostic_frame_preserves_geometry_and_touch_crosshair)
{
	frame[DISPLAY_UI_PIXELS] = 0x1357;
	frame[DISPLAY_UI_PIXELS + 1] = 0x2468;
	zassert_ok(display_ui_render_diagnostic_frame(frame, DISPLAY_UI_PIXELS, 40, 80, true));
	zassert_equal(0x1357, frame[DISPLAY_UI_PIXELS]);
	zassert_equal(0x2468, frame[DISPLAY_UI_PIXELS + 1]);
	zassert_true(color_count(display_ui_rgb565(255, 0, 0)) > 1000U);
	zassert_true(color_count(display_ui_rgb565(0, 255, 0)) > 1000U);
	zassert_true(color_count(display_ui_rgb565(0, 0, 255)) > 1000U);
	zassert_equal(display_ui_rgb565(255, 255, 255), frame[80 * DISPLAY_UI_WIDTH + 40]);
	zassert_equal(display_ui_rgb565(255, 255, 255), frame[0]);
}

ZTEST(display_ui_helpers, test_renderer_rejects_invalid_contract)
{
	struct display_ui_model model = valid_model();

	zassert_equal(-EINVAL, display_ui_render_frame(NULL, DISPLAY_UI_PIXELS, &model,
						      DISPLAY_UI_PAGE_OVERVIEW));
	zassert_equal(-EINVAL, display_ui_render_frame(frame, DISPLAY_UI_PIXELS - 1, &model,
						      DISPLAY_UI_PAGE_OVERVIEW));
	zassert_equal(-EINVAL, display_ui_render_frame(frame, DISPLAY_UI_PIXELS, &model,
						      DISPLAY_UI_PAGE_COUNT));
}

ZTEST_SUITE(display_ui_helpers, NULL, NULL, NULL, NULL, NULL);
