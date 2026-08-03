# BMS-C1 固件调试指南

本文面向 `QQgdiw/bms-firmware` 的 BMS-C1 v0.4.2 适配工程，说明源码结构、Zephyr 环境、构建产物、烧录、串口日志和 JTAG 调试方法。

当前工程约定：

- 硬件仓库：`E:\hardware\bms-c1`，只读，不在其中修改文件。
- 固件源码：规范 checkout 为 `E:\hardware\bms-firmware`；若使用其他 checkout，在 WSL 中通过 `BMS_SOURCE_ROOT` 指定。
- WSL west 工作区：`/home/crocodile/workspaces/bms-firmware`。
- 源码在 E 盘；Zephyr、west 元数据、Python 虚拟环境、SDK 和构建树在 WSL ext4。
- 目标 MCU：ESP32-C3-MINI-1-N4。
- 原生 USB Serial/JTAG：USB D- 使用 GPIO18，USB D+ 使用 GPIO19。
- 默认串口速率：115200。

## 1. 文件树

```text
bms-firmware/                         # 当前固件仓库（源码）
├── app/                              # 最终 BMS 应用
│   ├── src/                          # BMS 主逻辑、ThingSet、LED、按键和状态 UI
│   ├── boards/                       # 应用级 Kconfig/overlay 选择
│   ├── prj.conf                      # 普通构建配置
│   ├── sysbuild.conf                 # MCUboot/sysbuild 配置
│   └── sysbuild/                     # MCUboot 子镜像配置
├── boards/libresolar/bms_c1/         # BMS-C1 板定义
│   ├── bms_c1.dts                    # 共用硬件描述
│   ├── bms_c1_0_3_0.overlay           # v0.3 revision
│   ├── bms_c1_0_4_0.overlay           # v0.4 revision
│   ├── bms_c1_0_4_2.overlay           # v0.4.2 revision
│   ├── board.cmake                    # ESP32/OpenOCD runner
│   ├── board.yml / bms_c1.yaml        # board 元数据
│   └── support/openocd.cfg            # ESP USB-JTAG OpenOCD 配置
├── drivers/bms_ic/bq769x2/            # BQ76952 驱动、数据存储器和 emulator
├── include/drivers/bms_ic.h           # BMS IC 公共 API
├── dts/bindings/bms_ic/               # 自定义 DTS binding
├── tests/                              # Zephyr Twister 测试
│   └── bms_ic/bq769x2/                # BQ76952 接口和功能测试
├── scripts/wsl/                       # WSL 环境验证和构建脚本
├── docs/                               # 上游开发文档、设计规格和实施计划
└── state/                              # 本项目状态、排障日志和验证日志

WSL ext4 工作区：

/home/crocodile/workspaces/bms-firmware/
├── .west/                              # west 元数据
├── .venv/                              # Zephyr Python 虚拟环境
├── zephyr/                             # Zephyr 源码
├── modules/                            # west 依赖模块
├── zephyr-sdk/                         # Zephyr SDK
├── bms-firmware -> /mnt/e/.../worktree # 源码 symlink
└── build/                              # 所有构建和 Twister 中间文件
```

不要把 `build/`、`.west/`、`.venv/` 或 SDK 复制到 `/mnt/e`。源码可以在 E 盘，但构建中间文件必须留在 WSL ext4。

## 2. 关键文件

### 板级和硬件描述

- `boards/libresolar/bms_c1/bms_c1.dts`：ESP32-C3、USB console、I²C、CAN、分区、LED 和按键的共用定义。
- `boards/libresolar/bms_c1/bms_c1_0_4_2.overlay`：v0.4.2 的核心差异，包括 200 µΩ 分流器、并联 FET、PDSG 和 CAN 常开配置。
- `boards/libresolar/bms_c1/board.cmake`：声明 ESP32 board runner 和 OpenOCD。
- `boards/libresolar/bms_c1/support/openocd.cfg`：使用 `esp_usb_jtag` 和 `esp32c3` target。

### BQ76952

- `drivers/bms_ic/bq769x2/bq769x2.c`：高层配置入口、OVP/UVP、OCP/SCP、FET 和 PCHG/PDSG 配置。
- `drivers/bms_ic/bq769x2/bq769x2_interface.c`：I²C、subcommand、CONFIG_UPDATE 进入/退出和数据存储器访问。
- `drivers/bms_ic/bq769x2/bq769x2_registers.h`：寄存器和 subcommand 地址。
- `drivers/bms_ic/bq769x2/bq769x2_emul.c`：native_sim emulator。
- `include/drivers/bms_ic.h`：上层调用 `bms_ic_configure()` 的公共契约。

### 应用和配置

- `app/src/main.c`：启动流程和 BMS 初始化入口。
- `app/src/data_objects.c`：ThingSet 数据对象、配置持久化和调试输出。
- `app/src/leds.c`、`app/src/button.c`：状态指示和电源按键。
- `app/prj.conf`、`app/boards/bms_c1.conf`：应用 Kconfig。
- `app/sysbuild/`：启用 MCUboot 时的 sysbuild 子工程。

### 测试和日志

- `tests/bms_ic/bq769x2/src/functions.c`：阈值转换、FET/PCHG/PDSG 和保护参数测试。
- `tests/bms_ic/bq769x2/src/interface.c`：I²C/subcommand 接口测试。
- `state/logs/`：完整构建、Twister 和排障输出；不要把大段日志直接贴到聊天窗口。

## 3. 准备 WSL 环境

在 WSL 中执行：

```bash
export BMS_WEST_ROOT=/home/crocodile/workspaces/bms-firmware
export BMS_SOURCE_ROOT=/mnt/e/hardware/bms-firmware

cd "$BMS_WEST_ROOT"
source .venv/bin/activate
bash bms-firmware/scripts/wsl/verify-zephyr-env.sh
```

验证输出应包含：

- west workspace 位于 `/home/...`，不是 `/mnt/e`；
- 文件系统为 ext4；
- firmware source 指向当前 worktree；
- `west topdir` 正确；
- `bms_c1` 能被 `west boards` 发现。

ESP32 首次使用或 SDK blob 缺失时：

```bash
cd "$BMS_WEST_ROOT"
source .venv/bin/activate
west blobs fetch hal_espressif
```

## 4. 构建固件

### 普通构建（不含 MCUboot）

```bash
cd /home/crocodile/workspaces/bms-firmware
source .venv/bin/activate

bash bms-firmware/scripts/wsl/build-bms.sh \
  bms_c1@0.4.2 \
  bms-c1-v0.4.2
```

`bms_c1@0.4` 可用于旧板回归：

```bash
bash bms-firmware/scripts/wsl/build-bms.sh \
  bms_c1@0.4 \
  bms-c1-v0.4
```

### MCUboot/sysbuild 构建

需要 OTA、回滚或 signed image 时使用：

```bash
bash bms-firmware/scripts/wsl/build-bms.sh \
  bms_c1@0.4.2 \
  bms-c1-v0.4.2-sysbuild \
  --sysbuild
```

构建脚本会强制执行以下保护：

- build name 只能使用安全字符；
- west workspace 必须在 WSL ext4；
- build 目录必须位于 workspace 内；
- 使用 `--pristine=always`，避免旧生成文件污染结果。

### 运行测试

只运行 BQ76952 focused 测试：

```bash
cd /home/crocodile/workspaces/bms-firmware
source .venv/bin/activate
west twister \
  -T bms-firmware/tests/bms_ic/bq769x2 \
  -p native_sim \
  --inline-logs \
  -O build/twister-bq769x2
```

运行全量 integration tests：

```bash
west twister \
  -T bms-firmware/tests \
  --integration \
  --inline-logs \
  -O build/twister-all
```

## 5. 构建产物在哪里

构建产物不在 E 盘，而在：

```text
/home/crocodile/workspaces/bms-firmware/build/<构建名>/
```

例如：

```text
build/bms-c1-v0.4.2/
└── zephyr/
    ├── zephyr.elf       # JTAG 调试符号完整
    ├── zephyr.bin       # 普通烧录镜像
    ├── zephyr.hex       # 若该 runner 生成
    ├── zephyr.map       # 链接映射和内存占用分析
    └── include/generated/ # 生成的 Kconfig/DTS 头文件
```

sysbuild 构建通常为：

```text
build/bms-c1-v0.4.2-sysbuild/
├── app/zephyr/
│   ├── zephyr.elf
│   ├── zephyr.bin
│   └── zephyr.signed.bin # MCUboot OTA/升级使用
└── mcuboot/zephyr/
    ├── zephyr.elf
    └── zephyr.bin
```

正确的 sysbuild 烧录布局必须为：

| 镜像 | code partition | runner 使用的文件 | 烧录地址 |
|---|---|---|---:|
| MCUboot | `boot_partition` | `mcuboot/zephyr/zephyr.bin` | `0x000000` |
| App | `slot0_partition` | `app/zephyr/zephyr.signed.bin` | `0x010000` |

构建后、烧录前运行布局检查：

```bash
bash bms-firmware/scripts/wsl/check-bms-c1-v042-sysbuild.sh \
  build/bms-c1-v0.4.2-sysbuild
```

只有输出 `MCUboot@0x0, app@0x10000` 才能继续烧录。如果两者都是 `0x10000`，App 会在第二次写入时擦除并覆盖 MCUboot。

这项检查只证明本次 Sysbuild 的编译、分区和产物映射正确，不证明镜像已经写入实物，也不证明 MCUboot 或 App 已在实物上启动。本轮离线验证不得写成“已烧录”或“已启动”。

当前 MCUboot 配置关闭了 `CONFIG_SERIAL`、`CONFIG_CONSOLE` 和 `CONFIG_BOOT_BANNER`，所以 MCUboot 阶段没有串口启动日志属于预期行为。地址修复后的可观察成功标准是 MCUboot 跳转后出现 App 的 USB console，而不是必须看到 MCUboot banner。

中间文件还包括 `CMakeCache.txt`、`build.ninja`、生成的 DTS、Kconfig 和 `runners.yaml`。不要手工删除单个生成文件；需要干净重建时重新运行构建脚本，脚本会使用 `--pristine=always`。

## 6. 如何使用构建产物

### 推荐：让 west 根据构建目录烧录

不要直接猜测 ESP32 flash 地址。构建目录包含 runner 配置和分区信息，优先使用：

```bash
west flash -d /home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2
```

sysbuild 镜像：

```bash
bash bms-firmware/scripts/wsl/check-bms-c1-v042-sysbuild.sh \
  build/bms-c1-v0.4.2-sysbuild

# 只读检查两个 domain 各自将使用的文件和地址。
west flash -d build/bms-c1-v0.4.2-sysbuild --domain mcuboot -H
west flash -d build/bms-c1-v0.4.2-sysbuild --domain app -H

# 接入实物并进入 ROM bootloader 后，按顺序明确写入两个 domain。
west flash -d build/bms-c1-v0.4.2-sysbuild --domain mcuboot --no-rebuild
west flash -d build/bms-c1-v0.4.2-sysbuild --domain app --no-rebuild
```

`mcuboot -H` 必须显示 `mcuboot/zephyr/zephyr.bin` 和地址 `0x0`，`app -H` 必须显示 `app/zephyr/zephyr.signed.bin` 和地址 `0x10000`。不要只运行不带 `--domain` 的 `west flash -d <sysbuild>` 后假定两个镜像都已写入；当前 west 会要求选择一个 domain。两条烧录命令都成功后，断电重启并检查 App 的 USB console，才能记录实物启动结果。

### MCUboot/OTA 镜像

`app/zephyr/zephyr.signed.bin` 是带 MCUboot 签名的应用镜像，可用于后续 DFU 流程。不要把它当作从 flash 地址 0 开始的完整 bootloader 镜像直接烧录；首次刷机应使用 sysbuild 的 `west flash`，让 runner 按分区布局写入 bootloader 和应用。

### CAN DFU

上游 ThingSet CAN DFU 流程使用 signed image，例如：

```bash
python ../thingset-zephyr-sdk/scripts/thingset-dfu-can.py \
  -c can0 \
  -t 0x01 \
  /home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-sysbuild/app/zephyr/zephyr.signed.bin
```

执行前先确认 CAN 接口和目标节点地址，且目标板已经运行 MCUboot/sysbuild 固件。

## 7. 烧录前安全检查

首次给改版板上电前：

1. 断开或限制负载，使用限流电源。
2. 确认 CHG、DSG、PCHG、PDSG 不会因旧配置直接导通。
3. 只连接 USB D- / D+ 和必要的电源、地。
4. 确认 ESP32-C3 原生 USB 设备已经出现在主机中。
5. 先观察启动日志，再连接高压电池或大电流负载。
6. BQ76952 通讯、单体电压、温度和零电流读数合理后，才进入功率路径测试。

### v0.4.2 低功率温度保护验收

以下步骤只使用 USB、限流辅助电源、万用表和电阻箱或绝缘良好的测试电阻。全程断开大电流充电器、动力负载和电机，不做带载加热，也不允许 CHG/DSG 回路传输大电流。电阻值是 10 kΩ/B3435 NTC 在相应温度附近的等效阻值：

| 温度 | NTC 等效电阻 |
|---:|---:|
| 25°C | 10.0 kΩ |
| 40°C | 5.76 kΩ |
| 45°C | 4.85 kΩ |
| 80°C | 1.66 kΩ |
| 100°C | 0.99 kΩ |

外接通道索引和 BQ76952 引脚映射如下；`TEMP_DCHG` 在原理图上实际连接到 DDSG：

| 接口索引 | BQ76952 引脚 | mask bit |
|---:|---|---:|
| 0 | TS1 | `BIT(0)` |
| 1 | TS3 | `BIT(1)` |
| 2 | HDQ | `BIT(2)` |
| 3 | CFETOFF | `BIT(3)` |
| 4 | DDSG / `TEMP_DCHG` | `BIT(4)` |

逐路验证接口 0 到 4，不要用一条通道的结果推断其他通道：

1. 上电时保持该接口开路，确认对应位暂时不出现在 `rExtTempPresentMask`。启动时从未接入的可选探头应视为缺席，不应仅因开路产生断线历史。
2. 热插入 10.0 kΩ，保持至少 5 秒并确认 `rCellTemps_degC` 接近 25°C、`rExtTempPresentMask` 对应位为 1。
3. 在保持无负载的条件下热拔为开路，保持至少 3 秒；确认 `rExtTempHistoryMask` 对应位锁存。重新接回 10.0 kΩ 后 present 状态应恢复，但断线历史在本次运行中仍保持。这个外接探头事件是 warning，不应触发 `rThermalShutdownLatched`，放电允许状态也不应因该 warning 单独关闭。
4. 换成 4.85 kΩ，保持至少 3 秒；确认约 45°C，`rExtTempOvertempMask` 对应位置 1。
5. 换成 5.76 kΩ，保持至少 10 秒；确认约 40°C，过温 warning 按迟滞恢复。
6. 短接该输入只用于短时验证越界/无效检测；确认 `rExtTempInvalidMask` 对应位后立即恢复 10.0 kΩ。不要让短路夹具接触其他网络。

五路均应分别完成上述开路、10 kΩ、4.85 kΩ、5.76 kΩ和短路检查，并记录实际温度、四个 mask 和放电允许状态。外接探头只参与测量和 warning；它们不等同于板载 OTF 硬件保护通道。

板载 DCHG 和 DFETOFF NTC 分别用于 MOSFET 与分流器温度保护。只能在无负载条件下使用可控电阻替代、经计算的并联电阻或局部低功率加热模拟；表中阻值是引脚看到的目标等效阻值，不是有原 NTC 时可直接并联的电阻值。断电测量并确认等效阻值后再上电：

1. 先确认 `sFetOTLimit_degC=100`、`sFetOTRecovery_degC=80`、`sFetOTDelay_s=2`，并记录正常温度下的 CHG/DSG 栅极电压。
2. 分别对 DCHG、DFETOFF 模拟约 100°C（目标等效值约 0.99 kΩ）并持续超过 2 秒。确认 OTF 错误出现、`rThermalShutdownLatched` 置位、充放电逻辑均被禁止。
3. 用万用表或示波器相对正确的板级参考点直接测量 CHG/DSG MOS 栅极，确认实际功率 MOS 已关闭。BQ76952 的 `FET_CONTROL` 是 write-only；软件或仿真只能证明关断命令已送达，不能用缓存命令值替代实际 MOS 状态测量。
4. 恢复到约 80°C（1.66 kΩ）后确认不会自动重新开启。应用层恢复条件使用严格的 `<80°C`，因此恰好 80°C 仍不能人工清除。
5. 让 MOSFET 与分流器温度都低于 80°C、温度数据持续新鲜至少 30 秒，并确认绝对电流 `<1 A`，然后调用 `xClearThermalShutdown`。只有这些条件同时满足时才应清除锁存；清除后仍先保持无负载，只验证栅极控制。
6. 分别在温度仍为 80°C 或以上、冷却不足 30 秒、`|I|>=1 A`、温度数据无效或不新鲜时调用一次，确认人工清除被拒绝。

持续 I2C 或配置错误必须按 fail-closed 验收。只用可控故障注入夹具、调试固件或 native_sim emulator 制造错误，不要直接短接 SDA/SCL：启动前应先建立关断基线；连续激活、配置、回读或写入失败后，状态机必须停留在 shutdown，`BMS_ERR_TEMP_CONFIG_FAILURE` 保持锁存，充电和放电逻辑均不允许。若 `FET_CONTROL` 写入本身也失败，只能证明固件报告失败并继续保持逻辑禁止，不能声称 MOS 已物理关断；仍需板级测量栅极，并在测量不明确时立即断开板上电源。

完成上述步骤前，只能记录“离线和低功率模拟准备完成，实物温度保护尚未验收”。实物验收至少包括五路映射与热插拔、45/40°C warning 迟滞、已接入通道断线锁存但放电保持、DCHG/DFETOFF OTF 关断、80°C 以下仍保持应用层锁存，以及人工清除的成功和拒绝条件。

## 8. 串口日志

### Linux/WSL 可见 USB CDC 时

先确认设备名：

```bash
ls -l /dev/ttyACM* /dev/ttyUSB* 2>/dev/null
```

推荐使用 `picocom`：

```bash
picocom /dev/ttyACM0 --baud 115200 --lower-dtr
```

退出：按 `Ctrl-a`，再按 `q`。

### Windows 主机

如果 USB 设备只在 Windows 枚举，使用设备管理器确认 COM 号，再用 PuTTY、Tera Term 或串口终端连接该 COM 口，参数为：

- 115200 baud
- 8 data bits
- no parity
- 1 stop bit
- no flow control

WSL 中的 `/dev/ttyACM0` 不出现时，不要把它当成固件失败；先检查 USB 是否已通过 usbipd 转发到 WSL，或直接在 Windows 串口工具中观察日志。

## 9. JTAG 调试

板定义已经使用 ESP USB-JTAG/OpenOCD，配置位于：

```text
boards/libresolar/bms_c1/board.cmake
boards/libresolar/bms_c1/support/openocd.cfg
```

启动 GDB/OpenOCD 调试会话：

```bash
west debug \
  -d /home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2
```

只启动调试服务器：

```bash
west debugserver \
  -d /home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2
```

连接已有服务器：

```bash
west attach \
  -d /home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2
```

调试时优先使用 `zephyr/zephyr.elf`，不要使用 `.bin`，因为 ELF 包含符号和源码行号。断点建议从以下位置开始：

- `app/src/main.c`：启动和 BMS 初始化
- `drivers/bms_ic/bq769x2/bq769x2.c`：配置和保护阈值
- `drivers/bms_ic/bq769x2/bq769x2_interface.c`：I²C/subcommand
- `app/src/data_objects.c`：ThingSet 和运行时数据

如果 `west debug` 找不到 USB-JTAG，依次检查：

1. USB D-/D+ 是否正确连接到 GPIO18/19。
2. Windows 是否占用了设备，或 WSL 是否未完成 USB 转发。
3. OpenOCD 是否能找到 `esp_usb_jtag` 接口。
4. 目标板是否有稳定 3.3 V 和共地。
5. 是否选择了正确的 build 目录和 `bms_c1@0.4.2` revision。

## 10. 常见问题定位

### 编译写入了 `/mnt/e`

检查命令是否在 WSL ext4 workspace 执行，且没有手工指定 `/mnt/e/.../build`。正确路径必须类似：

```text
/home/crocodile/workspaces/bms-firmware/build/<name>
```

### 找不到 `bms_c1`

```bash
cd /home/crocodile/workspaces/bms-firmware
source .venv/bin/activate
west boards | grep '^bms_c1'
```

如果没有输出，重新运行 `verify-zephyr-env.sh`，并确认 `bms-firmware` symlink 指向当前 worktree。

### 构建结果疑似未更新

构建脚本默认 `--pristine=always`。检查构建名是否写错，并查看：

```bash
grep -E 'BOARD|BOARD_REVISION|CONF_FILE|DTS' \
  build/<name>/CMakeCache.txt \
  build/<name>/zephyr/.config \
  build/<name>/zephyr/include/generated/zephyr/devicetree_generated.h
```

### Sysbuild 烧录后完全没有启动日志

首先检查两个子镜像的生成地址，不要立即重复烧录：

```bash
bash bms-firmware/scripts/wsl/check-bms-c1-v042-sysbuild.sh \
  build/bms-c1-v0.4.2-sysbuild
```

MCUboot 子镜像必须通过 `app/sysbuild/mcuboot/boards/bms_c1.overlay` 将 `zephyr,code-partition` 指向 `boot_partition`。App 必须继续指向 `slot0_partition`。如果两份 `runners.yaml` 都是 `--flash-address=0x10000`，后写入的 App 已覆盖 MCUboot，不能以 `Hash of data verified` 判断整套 sysbuild 布局正确。

此外，当前 MCUboot 配置明确关闭 console 和 boot banner，因此重新烧录后应检查 App 的 USB console，不应等待 MCUboot 自身输出。

### PCHG/BQ76952 配置异常

先运行 focused Twister，再连接实物：

```bash
west twister -T bms-firmware/tests/bms_ic/bq769x2 -p native_sim \
  --inline-logs -O build/twister-bq769x2
```

不要通过修改 emulator 数据或跳过测试来掩盖配置错误。重点检查 `CONFIG_UPDATE` 是否进入并正常退出、PCHG start/stop 是否为有限值、以及 `FET Options` 是否符合板 revision。

### 显示偏移或触摸坐标异常

当前固件默认显示深色飞行仪表状态 UI，短按释放依次切换总览、C1-C6 单体、温度和故障四页。长按约 1.5 秒进入或退出诊断模式；诊断模式保留四边白色单像素边框、红绿蓝色带，以及按下时显示并在松开后清除的白色触摸十字。

显示初始化失败只记录 warning，BMS 保护继续运行；触摸初始化失败时状态首页仍持续刷新，仅无法切页。不要用触摸故障冒充显示故障。

页头的 `WAIT` 表示尚无完整采集，`STALE` 表示本周期采集不完整；这两种状态下电压、电流、SOC、单体数量和均衡数量都使用占位符，不会显示 BQ76952 部分更新的数据。温度页中 `--` 表示可选 NTC 从未稳定接入，`LOST` 表示已确认接入后当前断线，`LATCH` 表示探头已恢复但断线历史尚未人工清除，`INVALID` 表示新鲜读数越界或无效。

初始 ST7735 profile 使用 `x-offset=24`、`y-offset=0`。最终值必须通过四边边框和四角触摸测试确认；若边框被裁切或坐标方向错误，应先记录照片、触点原始方向和当前 commit，再调整 offset/MADCTL，不能仅凭编译成功判定正确。

## 11. 调试记录要求

每次关键调试至少记录：

- Git commit、board revision 和构建名；
- 使用的 build 目录；
- 供电、电池和负载状态；
- USB 设备路径或 Windows COM 号；
- 完整日志文件路径；
- 失败现象、复现步骤和最终根因；
- 是否实际烧录/接入高压电池。

大日志写入 `state/logs/`，聊天窗口只报告摘要。修改完成后检查：

```bash
git diff --check
git status --short
```

只有在测试、构建和实物验证都有证据时，才把对应 TODO 项标记为完成。
