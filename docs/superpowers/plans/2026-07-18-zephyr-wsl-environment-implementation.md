# Zephyr WSL Environment Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Deploy a reproducible Zephyr workspace whose source repository stays on `E:` while west metadata, dependencies, virtual environment, SDK and builds stay on WSL ext4.

**Architecture:** A small checked-in shell toolchain owns workspace creation and rejects any build directory under `/mnt`. The manifest repository is exposed inside the ext4 west workspace through a symlink to `/mnt/e/hardware/bms-firmware`; all build commands use explicit `-s` and `-d` paths.

**Tech Stack:** Ubuntu WSL2, Bash, Python 3 venv, west, Zephyr v4.4 branch, CMake, Ninja, Zephyr SDK, ESP32-C3.

## Global Constraints

- Source repository: `E:\hardware\bms-firmware` / `/mnt/e/hardware/bms-firmware`.
- Workspace root: `${BMS_WEST_ROOT:-$HOME/workspaces/bms-firmware}` on WSL ext4.
- No CMake, Ninja or Zephyr build tree may be created below `/mnt`.
- Full command output goes to `state/logs/`; console output is a concise status summary.
- Python packages are installed only in the workspace `.venv`.
- Existing `bms-c1` v0.3/v0.4 behavior must remain unchanged.

---

### Task 1: Add an ext4-enforcing workspace bootstrap

**Files:**
- Create: `scripts/wsl/bootstrap-zephyr.sh`
- Create: `scripts/wsl/test-bootstrap-guards.sh`
- Modify: `.gitignore`

**Interfaces:**
- Consumes: `BMS_WEST_ROOT` and `BMS_SOURCE_ROOT` environment variables.
- Produces: ext4 west workspace, `.venv`, Zephyr dependencies and SDK; exits `2` for an unsafe `/mnt` workspace.

- [ ] **Step 1: Write the guard test**

```bash
#!/usr/bin/env bash
set -euo pipefail
script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

if BMS_WEST_ROOT=/mnt/e/forbidden "$script_dir/bootstrap-zephyr.sh" --check-only; then
    echo "expected /mnt workspace rejection" >&2
    exit 1
fi

BMS_WEST_ROOT="${HOME}/workspaces/bms-firmware-test" \
    "$script_dir/bootstrap-zephyr.sh" --check-only
```

- [ ] **Step 2: Run the test and confirm the missing script failure**

Run:

```bash
bash scripts/wsl/test-bootstrap-guards.sh
```

Expected: exit nonzero with `bootstrap-zephyr.sh: No such file or directory`.

- [ ] **Step 3: Implement the bootstrap**

```bash
#!/usr/bin/env bash
set -euo pipefail

west_root="${BMS_WEST_ROOT:-${HOME}/workspaces/bms-firmware}"
source_root="${BMS_SOURCE_ROOT:-/mnt/e/hardware/bms-firmware}"

case "$west_root" in
    /mnt/*) echo "west workspace must be on WSL ext4: $west_root" >&2; exit 2 ;;
esac

if [[ "${1:-}" == "--check-only" ]]; then
    exit 0
fi

sudo apt-get update
sudo apt-get install -y --no-install-recommends \
    build-essential ccache cmake device-tree-compiler file gperf \
    git libmagic1 libsdl2-dev ninja-build python3-dev python3-venv wget xz-utils

mkdir -p "$west_root"
if [[ "$(stat -f -c %T "$west_root")" == "9p" ]]; then
    echo "west workspace resolved to a Windows mount: $west_root" >&2
    exit 2
fi

ln -sfn "$source_root" "$west_root/bms-firmware"
python3 -m venv "$west_root/.venv"
"$west_root/.venv/bin/python" -m pip install --upgrade pip west

if [[ ! -d "$west_root/.west" ]]; then
    (cd "$west_root" && .venv/bin/west init -l bms-firmware)
fi

(cd "$west_root" && .venv/bin/west update)
(cd "$west_root" && .venv/bin/west zephyr-export)
"$west_root/.venv/bin/python" -m pip install \
    -r "$west_root/zephyr/scripts/requirements.txt"
(cd "$west_root" && .venv/bin/west sdk install --install-dir "$west_root/zephyr-sdk")
```

Append to `.gitignore`:

```gitignore
# Build trees must live in WSL ext4, never in this repository.
/build/
```

- [ ] **Step 4: Run guard and shell syntax tests**

Run:

```bash
bash -n scripts/wsl/bootstrap-zephyr.sh scripts/wsl/test-bootstrap-guards.sh
bash scripts/wsl/test-bootstrap-guards.sh
```

Expected: both commands exit `0`; the first test branch prints the `/mnt` rejection.

- [ ] **Step 5: Run the bootstrap and capture the full log**

Run:

```bash
mkdir -p state/logs
wsl -d Ubuntu -- bash -lc \
  'cd /mnt/e/hardware/bms-firmware && bash scripts/wsl/bootstrap-zephyr.sh' \
  > state/logs/zephyr-bootstrap.log 2>&1
```

Expected: exit `0`, with `.west`, `.venv`, `zephyr`, modules and `zephyr-sdk` below `~/workspaces/bms-firmware`.

- [ ] **Step 6: Commit**

```bash
git add .gitignore scripts/wsl/bootstrap-zephyr.sh scripts/wsl/test-bootstrap-guards.sh
git commit -m "chore[zephyr]: add ext4 workspace bootstrap"
```

### Task 2: Add deterministic environment verification

**Files:**
- Create: `scripts/wsl/verify-zephyr-env.sh`
- Modify: `state/README.md`

**Interfaces:**
- Consumes: workspace produced by Task 1.
- Produces: version/path evidence and a nonzero result for missing tools, wrong manifest or Windows-mounted build roots.

- [ ] **Step 1: Implement the verifier**

```bash
#!/usr/bin/env bash
set -euo pipefail
west_root="${BMS_WEST_ROOT:-${HOME}/workspaces/bms-firmware}"
source_root="${BMS_SOURCE_ROOT:-/mnt/e/hardware/bms-firmware}"

case "$west_root" in /mnt/*) exit 2 ;; esac
test "$(stat -f -c %T "$west_root")" != "9p"
test "$(realpath "$west_root/bms-firmware")" = "$(realpath "$source_root")"

source "$west_root/.venv/bin/activate"
python --version
west --version
cmake --version | head -n 1
ninja --version
git --version
test "$(west topdir)" = "$west_root"
west boards | grep -q '^bms_c1'
```

- [ ] **Step 2: Run syntax and real-environment checks**

Run:

```bash
bash -n scripts/wsl/verify-zephyr-env.sh
wsl -d Ubuntu -- bash -lc \
  'cd /mnt/e/hardware/bms-firmware && bash scripts/wsl/verify-zephyr-env.sh' \
  > state/logs/zephyr-env-verification.log 2>&1
```

Expected: exit `0`; log contains Python, west, CMake, Ninja and Git versions and no `/mnt` build root.

- [ ] **Step 3: Record resolved versions and commit**

Add the exact versions and workspace paths from the log to `state/README.md`, then run:

```bash
git add scripts/wsl/verify-zephyr-env.sh state/README.md
git commit -m "docs[zephyr]: record verified WSL environment"
```

### Task 3: Reproduce the upstream build and test baseline

**Files:**
- Create: `scripts/wsl/build-bms.sh`
- Modify: `state/TODO.md`

**Interfaces:**
- Consumes: board selector and build name.
- Produces: pristine ext4 build directories and firmware artifacts; rejects unsafe output paths.

- [ ] **Step 1: Implement the build wrapper**

```bash
#!/usr/bin/env bash
set -euo pipefail
board="${1:?board selector required}"
name="${2:?build name required}"
shift 2

west_root="${BMS_WEST_ROOT:-${HOME}/workspaces/bms-firmware}"
build_dir="$west_root/build/$name"
case "$build_dir" in /mnt/*) exit 2 ;; esac

source "$west_root/.venv/bin/activate"
cd "$west_root"
west build -s "$west_root/bms-firmware/app" -d "$build_dir" \
    -b "$board" --pristine=always "$@"
```

- [ ] **Step 2: Build the exact upstream CI targets**

Run:

```bash
wsl -d Ubuntu -- bash -lc \
  'cd /mnt/e/hardware/bms-firmware && \
   bash scripts/wsl/build-bms.sh bms_c1@0.4 baseline-bms-c1-v0.4 && \
   bash scripts/wsl/build-bms.sh bms_c1@0.4 baseline-bms-c1-v0.4-sysbuild --sysbuild' \
  > state/logs/baseline-build.log 2>&1
```

Expected: exit `0`; both build roots are below `~/workspaces/bms-firmware/build/` and contain `zephyr/zephyr.elf` or sysbuild images.

- [ ] **Step 3: Run the upstream integration tests**

Run:

```bash
wsl -d Ubuntu -- bash -lc \
  'source ~/workspaces/bms-firmware/.venv/bin/activate && \
   cd ~/workspaces/bms-firmware && \
   zephyr/scripts/twister -T bms-firmware/tests --integration --inline-logs -n \
     -O build/twister-baseline' \
  > state/logs/baseline-twister.log 2>&1
```

Expected: exit `0` and Twister summary reports zero failed scenarios.

- [ ] **Step 4: Confirm source cleanliness and commit**

```bash
test ! -d build
git status --short
git add scripts/wsl/build-bms.sh state/TODO.md
git commit -m "test[zephyr]: establish bms-c1 build baseline"
```
