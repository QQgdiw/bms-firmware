# BMS-C1 v0.4.2 实物 Bring-up 清单

本清单用于 `bms_c1@0.4.2` 的低风险首次验证。任何 BQ 通信、采样合理性或 FET-off 基线失败都必须停止后续功率路径测试；显示/触摸失败只降级 UI，但仍需记录。

## 1. 本次构建身份

- 源码 commit：`656dc5c`（后续文档/状态提交不改变固件源码）。
- Sysbuild 目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-sysbuild`。
- MCUboot：`mcuboot/zephyr/zephyr.bin`，32288 B，地址 `0x0`。
  - SHA-256：`8a78323fae049f269b28fbbea8edfd17912f7392ee9ac322a6e455a1fecf55a5`
- App：`app/zephyr/zephyr.signed.bin`，510380 B，地址 `0x10000`。
  - SHA-256：`cae587840e60d6b151d8f131cd933ecdd4396ee425e2c414498d7fa2523a3234`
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
sed 's/\r$//' bms-firmware/scripts/wsl/check-bms-c1-v042-sysbuild.sh | \
  bash -s -- build/bms-c1-v0.4.2-status-ui-sysbuild
west flash -d build/bms-c1-v0.4.2-status-ui-sysbuild --domain mcuboot -H
west flash -d build/bms-c1-v0.4.2-status-ui-sysbuild --domain app -H
```

确认 MCUboot 为 `zephyr.bin@0x0`、App 为 `zephyr.signed.bin@0x10000` 后，才按顺序烧录：

```bash
west flash -d build/bms-c1-v0.4.2-status-ui-sysbuild --domain mcuboot --no-rebuild
west flash -d build/bms-c1-v0.4.2-status-ui-sysbuild --domain app --no-rebuild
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

- [ ] 状态首页出现后，长按约 1.5 秒进入诊断模式。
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
- [ ] 再次长按约 1.5 秒退出诊断模式。

## 8. 状态页面验收

- [ ] 短按释放每次只切换一页，并按总览、单体、温度、故障顺序循环。
- [ ] 总览页 SOC、总压、电流、最高温度和单体压差均未越界或重叠。
- [ ] 单体页固定显示 C1-C6；拔除或异常通道不会导致后续电芯编号前移。
- [ ] 温度页能区分未接入 `--`、当前断线 `LOST`、恢复后锁存 `LATCH`、无效、陈旧、正常和当前过温状态。
- [ ] 故障页在无故障时显示正常，在注入可恢复测试故障时显示对应文字。
- [ ] 制造一次可恢复采集失败；页头显示 `STALE`，电压、电流、SOC、单体数和均衡数均为占位符，不出现混合新旧值。
- [ ] 长按实体关机键触发关机后，10 秒等待期间页头状态更新为 `SHUT`。
- [ ] 聚合 OTF 故障显示为 `BOARD OTF`；仅实测达到运行时 OTF 阈值的 FET 或 SHNT 行高亮，不虚构具体触发源。
- [ ] 连续刷新期间 BMS 500 ms 采集、BLE、ThingSet 和 USB 日志无明显停顿。
- [ ] 使用栈分析或 sentinel 记录 `display_ui` workqueue 的最小剩余栈。

## 9. 结果边界

- [ ] USB/烧录/启动通过。
- [ ] FET-off 核心门禁通过。
- [ ] 显示几何和色带通过。
- [ ] 触摸四角、方向和松手清除通过。
- [ ] 四页状态 UI、刷新和 workqueue 栈余量通过。

只有对应实测记录齐全时，才能在 `state/TODO.md` 标记实物项完成。大电流、电机/电调和真实过温测试不属于本清单的低功率显示/触摸验收范围。
