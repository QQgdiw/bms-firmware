#!/usr/bin/env bash
set -euo pipefail

board="${1:?board selector required}"
name="${2:?build name required}"
shift 2

if [[ ! "$name" =~ ^[A-Za-z0-9][A-Za-z0-9._-]*$ ]]; then
    echo "build name must contain only letters, digits, dot, underscore, and hyphen: $name" >&2
    exit 2
fi

west_root="${BMS_WEST_ROOT:-${HOME}/workspaces/bms-firmware}"
west_root="$(realpath -m "$west_root")"

case "$west_root" in
    /mnt|/mnt/*) echo "west workspace must be on WSL ext4: $west_root" >&2; exit 2 ;;
esac

workspace_fs="$(stat -f -c %T "$west_root")"
workspace_mount_fs="$(findmnt -T "$west_root" -no FSTYPE)"
if [[ "$workspace_fs" != "ext2/ext3" || "$workspace_mount_fs" != "ext4" ]]; then
    echo "west workspace must be on WSL ext4: $west_root" >&2
    exit 2
fi

build_root="$(realpath -m "$west_root/build")"
if [[ "$build_root" != "$west_root/build" ]]; then
    echo "build root must remain inside the west workspace: $build_root" >&2
    exit 2
fi
build_dir="$(realpath -m "$build_root/$name")"
case "$build_dir" in
    "$build_root"/*) ;;
    *) echo "build directory escaped workspace: $build_dir" >&2; exit 2 ;;
esac
build_mount_fs="$(findmnt -T "$build_root" -no FSTYPE)"
if [[ "$build_mount_fs" != "ext4" ]]; then
    echo "build directory must be on WSL ext4: $build_root" >&2
    exit 2
fi

if [[ ! -f "$west_root/.venv/bin/activate" ]]; then
    echo "Zephyr virtualenv not found: $west_root/.venv" >&2
    exit 2
fi

source "$west_root/.venv/bin/activate"
cd "$west_root"
west build -s "$west_root/bms-firmware/app" -d "$build_dir" \
    -b "$board" --pristine=always "$@"
