/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef LEDS_H_
#define LEDS_H_

/**
 * Coupled red/green status LED control, called every 100 ms.
 *
 * Fail-closed: solid red; other errors: flashing red; NORMAL: solid green;
 * CHG/DIS: flashing green; OFF: green heartbeat; SHUTDOWN: off. Red and green
 * are mutually exclusive.
 */
void leds_update(void);

/**
 * Thread that calls leds_update() in regular interval
 */
void leds_update_thread(void *p1, void *p2, void *p3);

#endif // LEDS_H_
