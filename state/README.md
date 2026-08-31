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
- 2026-08-28 BQ76952 主故障已完成实机闭环：VC/Stack 修复后 REG18 稳定；默认 UNSEAL/FULLACCESS 使 `SEC=3 -> 2 -> 1`，`SET_CFGUPDATE` 后 `CFGUPDATE=1`，50 us Data Memory 原始时序下激活与配置均返回 0。根因确认是固件缺少 SEALED 解锁流程，而非 Data Memory 时序不足。
- 2026-08-30 新的实机阻塞位于电压一致性检查：Cell1~6 求和 24656 mV，而 Stack direct command 为 23740 mV。已生成只读电压诊断镜像，等待用全16节、STACK/PACK/LD、校准 Data Memory 和5组重复采样日志区分校准、时序与内部测量链问题。
- `bq-voltage-diag2` 已替代首版诊断：在默认Security解锁完成、发送`SET_CFGUPDATE`前确认`SEC=1/CFGUPDATE=0`，读取实际Calibration、DASTATUS1/2的Cell1~6 I4 ADC counts及READ_CAL1的PACK/TOS/LD I2 ADC counts，并与direct command并列输出。
- 2026-08-30 BQ 电压诊断实机已恢复正常，当前独立问题为 BMS 进入 NORMAL 后红绿状态 LED 均不亮。`led-diag1` 保持原状态控制，新增每次启动一次的 700 ms 三阶段自检及 GPIO ready/configure/set 返回值日志；等待实机区分软件输出与 LED 硬件链路。
- LED 首版诊断实机未出现任何线程日志或 GPIO0/GPIO1 输出；`led-stack-diag1` 已将 LED 静态线程栈由 256 B 临时提高到 1024 B，并在任何日志、ready 检查和 GPIO 操作之前直接 `printk("LED THREAD ENTRY")`，用于验证线程是否在入口附近因栈不足失效。
- `led-stack-diag1` 实机仍无入口标记和GPIO输出；`led-delay-diag1` 保持1024 B栈并把静态线程启动delay由0改为2000 ms。Zephyr 4.4源码显示静态线程在APPLICATION初始化完成后才调度，因此“早于GPIO ready”不是高概率根因；本A/B主要排查早期USB日志不可见、提前退出及调度时序。
- `led-delay-diag1` 实机仍无输出；`led-explicit-start-diag1` 将LED静态线程设为`SYS_FOREVER_MS`不自动启动，并由已确认运行的`main()`在`button_init()`后打印`MAIN START LED THREAD`、调用`k_thread_start(leds)`。该镜像用于直接区分主线程执行、显式启动调用和LED线程入口。
- 显式启动版实机出现`MAIN START LED THREAD`但没有`LED THREAD ENTRY`。`led-entry-signature-diag1`仅将原无参数入口改成Zephyr标准三参数`k_thread_entry_t`签名，排查宏内强制函数指针转换掩盖的调用约定未定义行为。
- `led-thread-state-diag1`使用当前已启用的`CONFIG_THREAD_MONITOR/NAME`，在显式start前、start后和main主动休眠20 ms后打印LED线程状态；用于区分线程仍sleeping、已queued但饥饿、进入entry后再次sleeping或异常dead。
- 实机确认LED线程`start`前为sleeping、start后及main休眠20 ms后均为queued，证明wakeup成功但线程被调度饥饿。`led-thread-dump-diag1`在休眠前后各打印一次所有线程的名称、tid、优先级、状态及current标记，用于识别持续ready的高优先级线程。
- 线程清单确认优先级2的`thingset_sdk`持续queued并阻塞LED/display/input/shell等较低优先级线程。`thingset-live-period-diag1`只读打印NVM加载后的Live reporting enable/period；用于验证period=0导致work立即自重投递的高概率假设。
- 实机确认Live周期为1000 ms，排除零周期。进一步定位到ThingSet文本报告生成失败时负返回值未经检查即转换为`size_t`发送长度；Serial会因此进入近乎无限的UART轮询。WSL独立SDK仓库已本地修复Serial/Bluetooth/WebSocket的`len <= 0`边界，等待实机验证LED与低优先级线程恢复。
- 实机闭环：Serial/Bluetooth均返回`-225`（ThingSet Response Too Large），SDK边界修复后`thingset_sdk`转为pending，LED线程进入、自检三阶段及NORMAL双灯请求均成功，GPIO ready/configure/set返回0。主故障确认是1024 B文本报告溢出后的负长度转`size_t`，不是LED硬件线程本身。
- 2026-08-31 LED诊断已收尾：临时自检/线程打印/显式启动已删除，静态线程恢复自动启动并保留1024 B栈。v0.4.2耦合双色LED采用GPIO1红/GPIO0绿互斥状态语义：故障红、健康绿，任何切色都先关闭另一通道。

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

## 当前候选正式版本（2026-08-31）

- BQ配置入口可恢复跨ESP32复位遗留的`CFGUPDATE=1`，且所有成功进入CFGUPDATE的激活/配置路径都会在返回前尝试`EXIT_CFGUPDATE`。
- ThingSet `mLive`文本报告实测为1210 B，v0.4.2共享TX缓冲区正式设为2048 B；Serial/Bluetooth/WebSocket保留非正长度边界保护，长度测量日志已删除。
- BQ启动诊断收敛为一条`Voltage:`汇总，包含Cell1~Cell6、STACK、PACK和LD；Calibration、Raw ADC及普通`0x0095/0x0097`子命令日志已删除，Security/CFGUPDATE/fail-closed/启动错误仍保留。
- ThingSet CAN地址claim与discovery发送失败分别限制为每30秒最多一条错误日志。
- 当前构建目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-formal-rc1`。

## 当前硬件调试分支（2026-08-31）

- 分支：`debug/bms-c1-v0.4.2-hw-bringup`。该分支承接 v0.4.2 实物调试与正式收尾；稳定节点同时同步到 `feat/bms-c1-v0.4.2-status-ui`。
- 长按关机后实测LD约0.40 V、TS2约3.26 V，已分别低于/高于BQ进入完整SHUTDOWN所需的最坏情况阈值，因此继续检查`0x0010 SHUTDOWN()`实际写入和状态迁移。
- `shutdown-diag2`按关机时实时SEC选择协议：SEALED连续发送两次`0x0010`，UNSEALED/FULLACCESS发送一次；SEALED两次写入间仅等待500 µs，不插入其他BQ访问。命令后保留一次SD_CMD/通信状态验证。
- 当前构建目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-shutdown-diag2`。
- 5秒冷启动延时A/B实机仍表现为先绿色频闪、再红色频闪，已删除固定延时；BQ启动失败不是“固定多等5秒”即可解决的问题。
- 冷启动首帧板载温度原始值0问题已按安全资格确认修复：温度未有效前状态机保持OFF，首个有效MOSFET/分流器温度出现后才放行；持续5秒无效则锁存`BMS_ERR_TEMP_SENSOR_FAILURE`。运行期无效温度仍立即锁存。
- 启动重放和首帧温度临时诊断已删除；当前正式候选构建目录为`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-board-temp-qualification-rc1`。
- `board-temp-qualification-rc1`已通过实机冷关机再唤醒验证：行为与预期相符，最终进入NORMAL并保持绿灯常亮，不再锁存`0x00008000`。
- ThingSet SDK 修复已提交到 `QQgdiw/thingset-zephyr-sdk` 的 `fix/bms-c1-live-reporting` 分支，提交为`c75f513d7efc89004931c79333444a57b3501b58`；`west.yml`固定使用该提交，避免依赖WSL中的未提交源码。
- 正式清理后完整native_sim回归为6/6 configurations、165/165 cases，无warning；最终Sysbuild目录为`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-formal-final`，布局为MCUboot 32288 B@`0x0`、App 512588 B@`0x10000`。
