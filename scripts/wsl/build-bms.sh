#!/usr/bin/env bash
set -euo pipefail

board="${1:?board selector required}"
name="${2:?build name required}"
shift 2

west_root="${BMS_WEST_ROOT:-${HOME}/workspaces/bms-firmware}"
build_dir="$west_root/build/$name"

# Never permit build output on a Windows-mounted filesystem.
case "$west_root" in
    /mnt/*) echo "west workspace must be on WSL ext4: $west_root" >&2; exit 2 ;;
esac
case "$build_dir" in
    /mnt/*) echo "build directory must be on WSL ext4: $build_dir" >&2; exit 2 ;;
esac

if [[ ! -f "$west_root/.venv/bin/activate" ]]; then
    echo "Zephyr virtualenv not found: $west_root/.venv" >&2
    exit 2
fi

source "$west_root/.venv/bin/activate"
cd "$west_root"
west build -s "$west_root/bms-firmware/app" -d "$build_dir" \
    -b "$board" --pristine=always "$@"
