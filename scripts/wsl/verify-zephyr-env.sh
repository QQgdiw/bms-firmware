#!/usr/bin/env bash
set -euo pipefail

west_root="${BMS_WEST_ROOT:-${HOME}/workspaces/bms-firmware}"
source_root="${BMS_SOURCE_ROOT:-/mnt/e/hardware/bms-firmware}"
west_root="$(realpath -e "$west_root")"
source_root="$(realpath -e "$source_root")"

case "$west_root" in
    /mnt|/mnt/*)
        echo "west workspace must be on WSL ext4: $west_root" >&2
        exit 2
        ;;
esac

workspace_fs="$(stat -f -c %T "$west_root")"
workspace_mount_fs="$(findmnt -T "$west_root" -no FSTYPE)"
if [[ "$workspace_fs" != "ext2/ext3" || "$workspace_mount_fs" != "ext4" ]]; then
    echo "west workspace must be on WSL ext4 (reported as ext2/ext3), got $workspace_fs: $west_root" >&2
    exit 2
fi

manifest_source="$(realpath -e "$west_root/bms-firmware")"
if [[ "$manifest_source" != "$source_root" ]]; then
    echo "workspace source mismatch: expected $source_root, got $manifest_source" >&2
    exit 2
fi

# shellcheck disable=SC1091
source "$west_root/.venv/bin/activate"
cd "$west_root"

echo "west workspace: $west_root"
echo "west workspace filesystem: $workspace_fs"
echo "firmware source: $manifest_source"
python --version
west --version
cmake_version="$(cmake --version)"
echo "${cmake_version%%$'\n'*}"
ninja --version
git --version

west_topdir="$(realpath -e "$(west topdir)")"
if [[ "$west_topdir" != "$west_root" ]]; then
    echo "west topdir mismatch: expected $west_root, got $west_topdir" >&2
    exit 2
fi
echo "west topdir: $west_topdir"

boards="$(west boards)"
if ! grep -q '^bms_c1' <<<"$boards"; then
    echo "bms_c1 board was not discovered by west" >&2
    exit 2
fi
echo "board discovered: bms_c1"
