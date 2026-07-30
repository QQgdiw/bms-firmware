/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef DISPLAY_UI_H_
#define DISPLAY_UI_H_

#include <stdint.h>

int display_ui_init(void);
void display_ui_render_diagnostic(void);

int display_ui_clamp_x(int x);
int display_ui_clamp_y(int y);
uint16_t display_ui_rgb565(uint8_t r, uint8_t g, uint8_t b);

#endif /* DISPLAY_UI_H_ */
