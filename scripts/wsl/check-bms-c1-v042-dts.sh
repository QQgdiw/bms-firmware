#!/usr/bin/env bash
set -euo pipefail

west_root="${BMS_WEST_ROOT:-${HOME}/workspaces/bms-firmware}"
dts="$west_root/build/bms-c1-v0.4.2/zephyr/zephyr.dts"
kconfig="$west_root/build/bms-c1-v0.4.2/zephyr/.config"

grep -q 'version-str = "v0.4.2"' "$dts"
grep -q 'shunt-resistor-uohm = < 0xc8 >' "$dts"
can_phy="$(sed -n '/can-phy0 {/,/};/p' "$dts")"
! grep -q 'standby-gpios' <<<"$can_phy"
grep -q 'status = "disabled"' <<<"$can_phy"
twai="$(sed -n '/twai: can@/,/};/p' "$dts")"
grep -q 'phys = < &transceiver0 >' <<<"$twai"
# Encoded forms of I2C0_SDA_GPIO8 and I2C0_SCL_GPIO9 in generated DTS.
grep -q 'pinmux = < 0x1b0d88 >,' "$dts"
grep -q '< 0x1a8d49 >;' "$dts"
grep -q '^CONFIG_BOARD_REVISION="0.4.2"$' "$kconfig"
grep -q '^CONFIG_BOARD_REVISION_0_4_2=y$' "$kconfig"
