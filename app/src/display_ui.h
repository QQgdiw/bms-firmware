/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef DISPLAY_UI_H_
#define DISPLAY_UI_H_

#include <stdbool.h>
#include <stdint.h>

int display_ui_init(void);
void display_ui_render_diagnostic(void);

int display_ui_clamp_x(int x);
int display_ui_clamp_y(int y);
uint16_t display_ui_rgb565(uint8_t r, uint8_t g, uint8_t b);

enum display_ui_touch_event {
	DISPLAY_UI_TOUCH_X,
	DISPLAY_UI_TOUCH_Y,
	DISPLAY_UI_TOUCH_PRESSED,
};

struct display_ui_touch_state {
	int x;
	int y;
	bool have_position;
	bool x_seen;
	bool y_seen;
	bool pressed;
	bool dirty;
};

bool display_ui_touch_update(struct display_ui_touch_state *state,
			     enum display_ui_touch_event event, int value, bool sync);

#endif /* DISPLAY_UI_H_ */
