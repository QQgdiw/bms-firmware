#!/usr/bin/env bash
set -euo pipefail

west_root="${BMS_WEST_ROOT:-${HOME}/workspaces/bms-firmware}"
source_root="${BMS_SOURCE_ROOT:-/mnt/e/hardware/bms-firmware}"
west_root="$(realpath -m "$west_root")"

case "$west_root" in
    /mnt|/mnt/*)
        echo "west workspace must be on WSL ext4: $west_root" >&2
        exit 2
        ;;
esac

if (( EUID == 0 )); then
    echo "bootstrap must run as a normal user; install system packages separately as root" >&2
    exit 3
fi

if ! source_root="$(realpath -e "$source_root")"; then
    echo "firmware source root does not exist: $source_root" >&2
    exit 2
fi

probe_path="$west_root"
while [[ ! -e "$probe_path" && "$probe_path" != "/" ]]; do
    probe_path="$(dirname "$probe_path")"
done
workspace_fs="$(stat -f -c %T "$probe_path")"
workspace_mount_fs="$(findmnt -T "$probe_path" -no FSTYPE)"
if [[ "$workspace_fs" != "ext2/ext3" || "$workspace_mount_fs" != "ext4" ]]; then
    echo "west workspace must be on WSL ext4 (reported as ext2/ext3), got $workspace_fs: $west_root" >&2
    exit 2
fi

if [[ "${1:-}" == "--check-only" ]]; then
    exit 0
fi

magic_package=libmagic1
if dpkg-query -W -f='${db:Status-Status}\n' libmagic1t64 2>/dev/null \
    | grep -qx installed; then
    magic_package=libmagic1t64
elif [[ "$(apt-cache policy "$magic_package" 2>/dev/null \
    | awk '$1 == "Candidate:" { print $2 }')" == "(none)" ]]; then
    magic_package=libmagic1t64
fi
system_packages=(
    build-essential ccache cmake device-tree-compiler file gperf \
    git "$magic_package" libsdl2-dev ninja-build python3-dev python3-venv wget xz-utils
)
missing_packages=()
for package in "${system_packages[@]}"; do
    if ! dpkg-query -W -f='${db:Status-Status}\n' "$package" 2>/dev/null \
        | grep -qx installed; then
        missing_packages+=("$package")
    fi
done

if (( ${#missing_packages[@]} > 0 )); then
    echo "installing missing system packages with non-interactive sudo: ${missing_packages[*]}" >&2
    sudo -n apt-get update
    sudo -n apt-get install -y --no-install-recommends "${system_packages[@]}"
fi

if [[ ! -f "$source_root/west.yml" ]]; then
    echo "firmware source root does not contain west.yml: $source_root" >&2
    exit 2
fi

mkdir -p "$west_root"

manifest_root="$west_root/manifest"
if [[ -e "$west_root/bms-firmware" && ! -L "$west_root/bms-firmware" ]]; then
    echo "refusing to replace existing non-symlink: $west_root/bms-firmware" >&2
    exit 2
fi
mkdir -p "$manifest_root"
cp "$source_root/west.yml" "$manifest_root/west.yml"
ln -sfn "$source_root" "$west_root/bms-firmware"
python3 -m venv "$west_root/.venv"
"$west_root/.venv/bin/python" -m pip install --upgrade pip west

if [[ ! -d "$west_root/.west" ]]; then
    (cd "$west_root" && .venv/bin/west init -l manifest)
fi

(cd "$west_root" && .venv/bin/west config manifest.path bms-firmware)
(cd "$west_root" && .venv/bin/west update)
(cd "$west_root" && .venv/bin/west zephyr-export)
"$west_root/.venv/bin/python" -m pip install \
    -r "$west_root/zephyr/scripts/requirements.txt"
(cd "$west_root" && .venv/bin/west sdk install --install-dir "$west_root/zephyr-sdk")
