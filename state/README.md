# 项目状态概览

## 项目目标

为改版 BMS-C1 v0.4.2 部署 Zephyr 开发环境并完成 ESP32-C3 固件适配。硬件仓库 `E:\hardware\bms-c1` 只读。

## 当前基线

- 固件 Fork：`https://github.com/QQgdiw/bms-firmware.git`
- 上游：`https://github.com/LibreSolar/bms-firmware.git`
- 初始 HEAD：`654aabb4fb5ea7f015d1c41a9913800a018bb2d3`
- 远程实现基线：`origin/feat/bms-c1-v0.4.2-implementation`，节点 `6f0ebb1`
- 当前开发分支：`feat/bms-c1-v0.4.2-status-ui`
- 实施方式：仓库内 `.worktrees/` 隔离 worktree，顺序式子代理开发
- 目标 MCU：ESP32-C3-MINI-1-N4
- 默认调试接口：GPIO18/19 原生 USB Serial/JTAG
- 构建策略：源码在 E 盘，west 工作区和构建产物在 WSL ext4
- 已验收环境：`/home/crocodile/workspaces/bms-firmware`，west 1.5.0，Zephyr v4.4-branch，Zephyr SDK 安装完成
- WSL 中的 `bms-firmware` symlink 指向当前 E 盘隔离 worktree；`.west`、`.venv`、Zephyr、modules、SDK 均留在 ext4
- 环境 verifier：`scripts/wsl/verify-zephyr-env.sh`；在隔离 worktree 上运行时显式设置 `BMS_SOURCE_ROOT`，默认值仍为主 checkout。
- 构建 wrapper：`scripts/wsl/build-bms.sh`；构建名只允许安全字符，canonical build root 与 `findmnt` ext4 校验防止路径穿越或 symlink 逃逸。
- Core Task 1 已注册 `bms_c1@0.4.2`；生成 DTS/Kconfig contract 与 v0.3/v0.4 回归均通过。
- Core Task 2 已适配并联 FET 与 PCHG 阈值：v0.4.2 使用 `FET Options=0x1C`，旧板保持 `0x1D`；非法/非有限阈值在进入 CONFIG_UPDATE 前返回 `-EINVAL`。
- Sysbuild 正确布局为 MCUboot `boot_partition@0x0`、App `slot0_partition@0x10000`；烧录前用 `scripts/wsl/check-bms-c1-v042-sysbuild.sh` 检查生成 DTS 与 runners。
- 温度方案已批准：五路可选外接 10 kΩ/B3435 NTC 使用 `0x0B` 自动识别并仅向飞控报警；DCHG/DFETOFF 板载 NTC 使用共享 OTF 硬保护，默认 100°C/2 s 触发、80°C 恢复，应用层保持人工清除锁存。
- 2026-07-30 最终修复后新鲜离线回归：BQ769x2 32/32、BMS 90/90、完整 integration 5/5 配置及 145/145 cases 均通过且无警告。
- `bms_c1@0.4.2` 普通/Sysbuild、`bms_c1@0.4.0`、`bms_c1@0.3.0` 均构建成功，所有构建目录位于 WSL ext4。
- v0.4.2 Sysbuild runner 映射为 MCUboot `zephyr.bin@0x0`、App `zephyr.signed.bin@0x10000`；上述结果只证明编译、分区和映射，不代表本轮已完成实物烧录、启动或温度保护验收。
- 初次整分支审查的 3 Critical、6 Important、2 Minor 已完成修复和范围化复核；修复波为 `d9069ab..9345dd8`，完整证据位于 `state/logs/final-9345dd8-*.log`。
- v0.4.2 显示/触摸离线适配已完成：ST7735S 使用 SPI2 GPIO6/7、GPIO10 DC、无软件 CS/RESET；CST816D 位于 I2C0 `0x15`，无 IRQ/RST，以 20 ms 轮询。
- 状态 UI 使用深色飞行仪表配色和固定 80x160 RGB565 framebuffer，提供总览、6 节单体、温度、故障四页；点击释放循环换页，长按约 1.5 秒进入/退出边框、RGB 色带和触摸十字诊断模式。触摸不可用时显示仍保持工作。主循环只提交 BMS 快照，非完整采集的数据不进入可见测量值；渲染和 SPI 传输位于独立低优先级 3 KiB workqueue。
- 当前完整离线回归为 6/6 configurations、163/163 cases；显示聚焦测试为 18/18。v0.4.2 普通/Sysbuild、v0.4.0、v0.3.0 构建均无 warning。该结果不代表实物颜色、offset、触摸方向、刷新撕裂或 UI 线程栈峰值已验收。

## 设计入口

- `docs/superpowers/specs/2026-07-18-bms-c1-v0.4.2-firmware-adaptation-design.md`
- `docs/superpowers/specs/2026-07-26-bms-c1-v0.4.2-temperature-protection-design.md`
- `docs/superpowers/plans/2026-07-26-bms-c1-v0.4.2-temperature-protection-implementation.md`
- `docs/superpowers/plans/2026-07-18-zephyr-wsl-environment-implementation.md`
- `docs/superpowers/plans/2026-07-18-bms-c1-v0.4.2-core-implementation.md`
- `docs/superpowers/plans/2026-07-18-bms-c1-v0.4.2-display-bring-up-implementation.md`

## 显示资料

- 淘宝商品 ID：`679102912929`
- 标题确认：0.96 英寸 IPS、80x160、ST7735 系列 SPI。
- 首次上电 profile：x-offset 24、y-offset 0；最终值必须通过四边单像素边框实测。
- 来源与访问限制：`state/evidence/display-panel-sources.json`
