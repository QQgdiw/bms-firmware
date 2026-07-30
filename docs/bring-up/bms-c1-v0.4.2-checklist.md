# BMS-C1 v0.4.2 实物 Bring-up 清单

本清单用于 `bms_c1@0.4.2` 的低风险首次验证。任何 BQ 通信、采样合理性或 FET-off 基线失败都必须停止后续功率路径测试；显示/触摸失败只降级 UI，但仍需记录。

## 1. 本次构建身份

- 源码 commit：`fa6167c`（后续 `4076b88` 仅更新文档/状态）。
- Sysbuild 目录：`/home/crocodile/workspaces/bms-firmware/build/display-task2-touch-fix-sysbuild`。
- MCUboot：`mcuboot/zephyr/zephyr.bin`，32288 B，地址 `0x0`。
  - SHA-256：`587b7310682df462a52a30a69f2270bda02ac9a2c987032f2ca36be25c4c87da`
- App：`app/zephyr/zephyr.signed.bin`，509228 B，地址 `0x10000`。
  - SHA-256：`dfb566fb9e066d8f5a3ed9336d116609f47dc4157f68b8772083f87a9411ef65`
- 离线合同：MCUboot/App 布局、DTS、runner context 已通过；这不代表镜像已写入实物。

## 2. 接线和安全前置条件

- [ ] 记录日期、操作者、板号、固件 commit。
- [ ] 记录电池/台式电源连接方式、限流值、充电器和负载状态。
- [ ] 首次 UI 验证不连接电机、电调或大电流负载。
- [ ] 确认 GPIO9 只在进入 ROM 下载模式时拉低，烧录后释放。
- [ ] 万用表确认没有短路；记录 CHG/DSG/PCHG/PDSG 上电前基线。
- [ ] 准备随时断开板端电源，异常发热、异味或电流突升立即断电。

## 3. 将原生 USB 接入 WSL

当前生成清单时，Windows `usbipd list` 未显示已连接的 ESP32-C3，WSL 也没有 `/dev/ttyACM*`。设备接入后在管理员终端确认实际 BUSID，再执行：

```powershell
usbipd list
usbipd bind --force --busid <BUSID>
usbipd attach --wsl --busid <BUSID>
```

在 WSL 验证：

```bash
lsusb | grep 303a:1001
ls -l /dev/ttyACM*
```

- [ ] 记录 BUSID：`________`
- [ ] 记录 WSL 串口：`________`
- [ ] 记录 VID:PID：`________`

## 4. 烧录两个 Sysbuild domain

先做无硬件写入的合同检查：

```bash
cd /home/crocodile/workspaces/bms-firmware
source .venv/bin/activate
bash bms-firmware/scripts/wsl/check-bms-c1-v042-sysbuild.sh \
  build/display-task2-touch-fix-sysbuild
west flash -d build/display-task2-touch-fix-sysbuild --domain mcuboot -H
west flash -d build/display-task2-touch-fix-sysbuild --domain app -H
```

确认 MCUboot 为 `zephyr.bin@0x0`、App 为 `zephyr.signed.bin@0x10000` 后，才按顺序烧录：

```bash
west flash -d build/display-task2-touch-fix-sysbuild --domain mcuboot --no-rebuild
west flash -d build/display-task2-touch-fix-sysbuild --domain app --no-rebuild
```

- [ ] MCUboot 写入和 hash verify 成功。
- [ ] App 写入和 hash verify 成功。
- [ ] 释放 GPIO9，重新上电；记录完整烧录日志：`________`

## 5. FET-off 与核心功能门禁

- [ ] App USB console 出现，记录启动日志：`________`
- [ ] BQ76952 初始化成功，无持续 I2C/配置错误。
- [ ] 六节电压、总压、温度和静态电流均合理；逐项记录实测值。
- [ ] 在任何功率路径测试前，实测 CHG/DSG/PCHG/PDSG 处于预期关闭状态。
- [ ] CAN 工作时 GPIO10 只作为显示 DC，不存在 CAN standby 冲突。

任何一项失败：停止，不连接负载，不把显示正常当作 BMS 核心正常。

## 6. ST7735S 显示验收

- [ ] 四条白色单像素边框均完整可见，无裁切或回卷。
- [ ] 内部从左到右为红、绿、蓝色带，无红蓝互换或异常字节色。
- [ ] 当前 `x-offset=24`、`y-offset=0` 的结果已拍照并记录。
- [ ] 若需调整 offset/MADCTL，记录调整前后值、照片和新 commit，不覆盖失败证据。

## 7. CST816D 触摸验收

依次按左上、右上、右下、左下和中心：

| 位置 | 十字是否出现 | X 方向正确 | Y 方向正确 | 松手是否清除 | 备注/照片 |
|---|---|---|---|---|---|
| 左上 | [ ] | [ ] | [ ] | [ ] | |
| 右上 | [ ] | [ ] | [ ] | [ ] | |
| 右下 | [ ] | [ ] | [ ] | [ ] | |
| 左下 | [ ] | [ ] | [ ] | [ ] | |
| 中心 | [ ] | [ ] | [ ] | [ ] | |

- [ ] 20 ms 轮询没有造成持续日志刷屏。
- [ ] 触摸失败只产生 UI warning，BMS 保护循环仍运行。

## 8. 结果边界

- [ ] USB/烧录/启动通过。
- [ ] FET-off 核心门禁通过。
- [ ] 显示几何和色带通过。
- [ ] 触摸四角、方向和松手清除通过。

只有对应实测记录齐全时，才能在 `state/TODO.md` 标记实物项完成。大电流、电机/电调和真实过温测试不属于本清单的低功率显示/触摸验收范围。
