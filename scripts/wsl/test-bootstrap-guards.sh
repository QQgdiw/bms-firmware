#!/usr/bin/env bash
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

set +e
BMS_WEST_ROOT=/mnt/e/forbidden "$script_dir/bootstrap-zephyr.sh" --check-only
status=$?
set -e
if [[ "$status" -ne 2 ]]; then
    echo "expected /mnt workspace rejection with exit 2, got $status" >&2
    exit 1
fi

set +e
BMS_WEST_ROOT=/mnt "$script_dir/bootstrap-zephyr.sh" --check-only
status=$?
set -e
if [[ "$status" -ne 2 ]]; then
    echo "expected exact /mnt workspace rejection with exit 2, got $status" >&2
    exit 1
fi

set +e
BMS_WEST_ROOT=/dev/shm/bms-firmware "$script_dir/bootstrap-zephyr.sh" --check-only
status=$?
set -e
if [[ "$status" -ne 2 ]]; then
    echo "expected non-ext4 workspace rejection with exit 2, got $status" >&2
    exit 1
fi

BMS_WEST_ROOT="${HOME}/workspaces/bms-firmware-test" \
    "$script_dir/bootstrap-zephyr.sh" --check-only

mock_dir="$(mktemp -d)"
trap 'rm -rf "$mock_dir"' EXIT
cat > "$mock_dir/sudo" <<'EOF'
#!/usr/bin/env bash
printf '%s\n' "$*" > "${BMS_SUDO_ARGS_FILE:?}"
exit 42
EOF
cat > "$mock_dir/dpkg-query" <<'EOF'
#!/usr/bin/env bash
exit 1
EOF
chmod +x "$mock_dir/sudo" "$mock_dir/dpkg-query"

set +e
PATH="$mock_dir:$PATH" \
    BMS_SUDO_ARGS_FILE="$mock_dir/sudo-args" \
    BMS_WEST_ROOT="${HOME}/workspaces/bms-firmware-sudo-test" \
    "$script_dir/bootstrap-zephyr.sh"
status=$?
set -e

if [[ "$status" -ne 42 ]]; then
    echo "expected mocked sudo failure 42, got $status" >&2
    exit 1
fi
if [[ "$(< "$mock_dir/sudo-args")" != "-n apt-get update" ]]; then
    echo "system package installation must use non-interactive sudo" >&2
    exit 1
fi
rm -rf "$mock_dir"
trap - EXIT

mock_root="$(mktemp -d)"
trap 'rm -rf "$mock_root"' EXIT
mkdir -p "$mock_root/bin" "$mock_root/source"
touch "$mock_root/source/west.yml"
cat > "$mock_root/bin/sudo" <<'EOF'
#!/usr/bin/env bash
touch "${BMS_SUDO_CALLED_FILE:?}"
exit 99
EOF
cat > "$mock_root/bin/dpkg-query" <<'EOF'
#!/usr/bin/env bash
printf 'installed\n'
EOF
cat > "$mock_root/bin/python3" <<'EOF'
#!/usr/bin/env bash
venv_dir="${@: -1}"
mkdir -p "$venv_dir/bin"
cat > "$venv_dir/bin/python" <<'PYTHON'
#!/usr/bin/env bash
exit 0
PYTHON
cat > "$venv_dir/bin/west" <<'WEST'
#!/usr/bin/env bash
printf '%s|%s\n' "$PWD" "$*" >> "${BMS_WEST_ARGS_FILE:?}"
if [[ "${1:-}" == "init" ]]; then
    mkdir -p .west
    touch .west/config
    exit 0
fi
if [[ "${1:-}" == "config" ]]; then
    exit 0
fi
exit 43
WEST
chmod +x "$venv_dir/bin/python" "$venv_dir/bin/west"
EOF
chmod +x "$mock_root/bin/sudo" "$mock_root/bin/dpkg-query" \
    "$mock_root/bin/python3"

set +e
PATH="$mock_root/bin:$PATH" \
    BMS_WEST_ARGS_FILE="$mock_root/west-args" \
    BMS_SUDO_CALLED_FILE="$mock_root/sudo-called" \
    BMS_WEST_ROOT="$mock_root/workspace" \
    BMS_SOURCE_ROOT="$mock_root/source" \
    "$script_dir/bootstrap-zephyr.sh"
status=$?
set -e

if [[ "$status" -ne 43 ]]; then
    echo "expected mocked west failure 43, got $status" >&2
    exit 1
fi
if [[ -e "$mock_root/sudo-called" ]]; then
    echo "bootstrap must not call sudo when system packages are installed" >&2
    exit 1
fi
if [[ ! -f "$mock_root/workspace/.west/config" ]]; then
    echo "west metadata must be created below the ext4 workspace" >&2
    exit 1
fi
if [[ ! -f "$mock_root/workspace/manifest/west.yml" ]]; then
    echo "west manifest copy must be created below the ext4 workspace" >&2
    exit 1
fi
if [[ "$(readlink "$mock_root/workspace/bms-firmware")" != "$mock_root/source" ]]; then
    echo "source must remain a symlink to the configured E: source root" >&2
    exit 1
fi
expected_west_args=$(printf '%s\n%s\n' \
    "$mock_root/workspace|init -l manifest" \
    "$mock_root/workspace|config manifest.path bms-firmware" \
    "$mock_root/workspace|update")
if [[ "$(< "$mock_root/west-args")" != "$expected_west_args" ]]; then
    echo "west must initialize and update from the ext4 workspace" >&2
    exit 1
fi
