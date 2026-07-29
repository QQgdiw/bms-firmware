#!/usr/bin/env bash
set -euo pipefail

checker="${1:-$(dirname "$0")/check-bms-c1-v042-temperature.sh}"
fixture_root="$(mktemp -d)"
trap 'rm -rf -- "$fixture_root"' EXIT

make_fixture()
{
    local version="$1"
    mkdir -p "$fixture_root/$version/zephyr"
}

make_fixture v042
make_fixture v040
make_fixture v030

printf '%s\n' \
    'ts1-pin-config = < 0xb >' \
    'ts3-pin-config = < 0xb >' \
    'hdq-pin-config = < 0xb >' \
    'cfetoff-pin-config = < 0xb >' \
    'ddsg-pin-config = < 0xb >' \
    'dchg-pin-config = < 0xf >' \
    'dfetoff-pin-config = < 0xf >' \
    'cell-temp-pins = < 0x3 0x5 0x6 0x0 0x8 >' \
    > "$fixture_root/v042/zephyr/zephyr.dts"
printf '%s\n' 'CONFIG_BMS_IC_MAX_THERMISTORS=5' \
    > "$fixture_root/v042/zephyr/.config"
printf '%s\n' \
    'ts1-pin-config = < 0x7 >' \
    'ts3-pin-config = < 0x7 >' \
    'cell-temp-pins = < 0x3 0x5 >' \
    > "$fixture_root/v040/zephyr/zephyr.dts"
printf '%s\n' \
    'ts1-pin-config = < 0xb >' \
    'ts3-pin-config = < 0x7 >' \
    'cell-temp-pins = < 0x3 0x5 >' \
    > "$fixture_root/v030/zephyr/zephyr.dts"

if "$checker" \
    "$fixture_root/v042" "$fixture_root/v040" "$fixture_root/v030"; then
    echo "expected malformed v0.3.0 contract to be rejected" >&2
    exit 1
fi

printf '%s\n' \
    'ts1-pin-config = < 0x7 >' \
    'ts3-pin-config = < 0x7 >' \
    'cell-temp-pins = < 0x3 0x5 >' \
    > "$fixture_root/v030/zephyr/zephyr.dts"

"$checker" \
    "$fixture_root/v042" "$fixture_root/v040" "$fixture_root/v030"

echo "temperature contract checker tests passed"
