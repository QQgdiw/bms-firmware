/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/ztest.h>

#include "display_ui.h"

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

ZTEST(display_ui_helpers, test_touch_press_move_and_release_controls_crosshair)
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

ZTEST_SUITE(display_ui_helpers, NULL, NULL, NULL, NULL, NULL);
