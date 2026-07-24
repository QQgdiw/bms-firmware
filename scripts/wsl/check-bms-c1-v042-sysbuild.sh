#!/usr/bin/env bash
set -euo pipefail

west_root="${BMS_WEST_ROOT:-${HOME}/workspaces/bms-firmware}"
build_dir="${1:-${west_root}/build/bms-c1-v0.4.2-sysbuild}"

mcuboot_dts="${build_dir}/mcuboot/zephyr/zephyr.dts"
app_dts="${build_dir}/app/zephyr/zephyr.dts"
mcuboot_runners="${build_dir}/mcuboot/zephyr/runners.yaml"
app_runners="${build_dir}/app/zephyr/runners.yaml"
mcuboot_bin="${build_dir}/mcuboot/zephyr/zephyr.bin"
app_signed_bin="${build_dir}/app/zephyr/zephyr.signed.bin"

require_pattern()
{
    local file="$1"
    local pattern="$2"
    local description="$3"

    if ! grep -q -- "$pattern" "$file"; then
        echo "sysbuild layout check failed: ${description}: ${file}" >&2
        return 1
    fi
}

for file in \
    "$mcuboot_dts" "$app_dts" \
    "$mcuboot_runners" "$app_runners" \
    "$mcuboot_bin" "$app_signed_bin"; do
    if [[ ! -f "$file" ]]; then
        echo "sysbuild layout check failed: missing generated file: $file" >&2
        exit 2
    fi
done

require_pattern "$mcuboot_dts" \
    'zephyr,code-partition = &boot_partition' \
    "MCUboot code partition is not boot_partition"
require_pattern "$app_dts" \
    'zephyr,code-partition = &slot0_partition' \
    "application code partition is not slot0_partition"
require_pattern "$mcuboot_runners" \
    '\--flash-address=0x0' \
    "MCUboot flash address is not 0x0"
require_pattern "$app_runners" \
    '\--flash-address=0x10000' \
    "application flash address is not 0x10000"
require_pattern "$mcuboot_runners" \
    'bin_file: zephyr.bin' \
    "MCUboot runner does not use zephyr.bin"
require_pattern "$app_runners" \
    'bin_file: zephyr.signed.bin' \
    "application runner does not use zephyr.signed.bin"

mcuboot_size="$(stat -c %s "$mcuboot_bin")"
app_size="$(stat -c %s "$app_signed_bin")"
if (( mcuboot_size > 0x0f000 )); then
    echo "sysbuild layout check failed: MCUboot image exceeds boot_partition: ${mcuboot_size}" >&2
    exit 1
fi
if (( app_size > 0x100000 )); then
    echo "sysbuild layout check failed: application image exceeds slot0_partition: ${app_size}" >&2
    exit 1
fi

echo "sysbuild layout check passed: MCUboot@0x0 (${mcuboot_size} B), app@0x10000 (${app_size} B)"
