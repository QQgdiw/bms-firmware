#!/usr/bin/env bash
set -euo pipefail

v042="${1:?v0.4.2 build directory required}"
v040="${2:?v0.4.0 build directory required}"
v030="${3:?v0.3.0 build directory required}"

grep -q 'ts1-pin-config = < 0xb >' "$v042/zephyr/zephyr.dts"
grep -q 'ts3-pin-config = < 0xb >' "$v042/zephyr/zephyr.dts"
grep -q 'hdq-pin-config = < 0xb >' "$v042/zephyr/zephyr.dts"
grep -q 'cfetoff-pin-config = < 0xb >' "$v042/zephyr/zephyr.dts"
grep -q 'ddsg-pin-config = < 0xb >' "$v042/zephyr/zephyr.dts"
grep -q 'dchg-pin-config = < 0xf >' "$v042/zephyr/zephyr.dts"
grep -q 'dfetoff-pin-config = < 0xf >' "$v042/zephyr/zephyr.dts"
grep -q 'cell-temp-pins = < 0x3 0x5 0x6 0x0 0x8 >' "$v042/zephyr/zephyr.dts"
grep -q 'CONFIG_BMS_IC_MAX_THERMISTORS=5' "$v042/zephyr/.config"

grep -q 'ts1-pin-config = < 0x7 >' "$v040/zephyr/zephyr.dts"
grep -q 'ts3-pin-config = < 0x7 >' "$v040/zephyr/zephyr.dts"
grep -q 'cell-temp-pins = < 0x3 0x5 >' "$v040/zephyr/zephyr.dts"

grep -q 'ts1-pin-config = < 0x7 >' "$v030/zephyr/zephyr.dts"
grep -q 'ts3-pin-config = < 0x7 >' "$v030/zephyr/zephyr.dts"
grep -q 'cell-temp-pins = < 0x3 0x5 >' "$v030/zephyr/zephyr.dts"

echo "temperature DTS contract check passed: v0.4.2, v0.4.0, v0.3.0"
