# 项目排障与决策日志

## 2026-07-19：环境 Task 1 验收

- 真实 bootstrap 日志：`state/logs/zephyr-bootstrap.log`；guard 与验证日志分别为 `environment-task-1-guard-green.log`、`environment-task-1-verify.log`。
- Ubuntu 24.04 使用 `libmagic1t64`，而不是可安装的 `libmagic1`；bootstrap 先检测已安装替代包，避免无密码 sudo 误失败。
- 不得以 root 身份运行完整 bootstrap：系统包缺失分支使用 `sudo -n`，环境创建必须由普通用户执行，否则 west/venv/SDK 会变成 root 所有。
- west `init -l` 会解析 E 盘 symlink 的真实路径并把 `.west` 放到 Windows worktree 父目录。修复为把 `west.yml` 复制到 ext4 的 `manifest/`，在 ext4 中 `west init -l manifest`，源码仍通过 `bms-firmware` symlink 保持在 E 盘。
- 验收结果：`west topdir=/home/crocodile/workspaces/bms-firmware`；`.west`、`.venv`、`zephyr`、`zephyr-sdk` 的 `stat -f` 均为 `ext2/ext3`，所有权为 `crocodile:crocodile`；源码 symlink 类型为 `v9fs`。
- 复审修复：canonicalize `BMS_WEST_ROOT` 后拒绝 `/mnt` 及其子路径，`--check-only` 也检查文件系统；仅接受 WSL ext4 的 `ext2/ext3` 报告值，并拒绝 root 执行。重复运行已成功，workspace 所有权保持普通用户。
- 最终边界：`BMS_SOURCE_ROOT` 使用 `realpath -e` 规范化；若 workspace 中已有真实的 `bms-firmware` 目录，bootstrap 在任何复制/覆盖前拒绝继续，避免破坏数据。
- Task 2 verifier 首次发现普通 `west boards` 无法发现 `bms_c1`：`.west/config` 仍指向 ext4 manifest 副本，E 盘源码没有作为 manifest/module 被发现。bootstrap 现在只用副本创建 `.west`，随后执行 `west config manifest.path bms-firmware` 切回源码 symlink；普通 `west boards` 已实测输出 `bms_c1`。
- Task 2 verifier 真实通过：`state/logs/zephyr-env-final-verification.log`；`west topdir`、Python 3.12.3、west 1.5.0、CMake 3.28.3、Ninja 1.11.1、Git 2.43.0、`bms_c1` board discovery 均有输出。`findmnt` 额外确认目标挂载类型为 ext4，避免仅凭 `stat` 的 ext2/ext3 兼容名称。
- Task 3 基线证据：`baseline-build.log` 中 normal/sysbuild 均 `EXIT_CODE=0`；`baseline-twister.log` 报告 4/4 configurations、51/51 test cases passed、0 failed/errored。首次构建因缺少 ESP HAL blob 失败，按 Zephyr 明确提示执行 `west blobs fetch hal_espressif` 后重建通过。
- Task 3 复审修复：构建 wrapper 对 workspace/build 做 canonical + `findmnt ext4` 校验，拒绝不安全 build name、`/mnt` 路径和 symlink 逃逸；负向证据见 `task3-final-negative-*.log`，强化后构建见 `task3-final-build-hardening.log`。
- Core Task 1 证据：`333c536` 注册 `bms_c1@0.4.2`；v0.4.2 构建、DTS/Kconfig contract、v0.4/v0.3 回归均通过。CAN always-on 通过禁用 GPIO PHY driver、保留 `twai.phys` 元数据表达，不复用 GPIO10。
- WSL Git 无法读取 Windows worktree 的 `.git` 文件，因此 review package 用同一提交范围的 Windows Git 生成；源码 Git 状态和提交仍由 Windows Git 验证。
- Core Task 2 审查发现非法 PCHG 阈值在进入 CONFIG_UPDATE 后直接返回，芯片可能滞留配置模式；红灯日志 `core-task2-invalid-red.log` 明确报出 `case 0 left CONFIG_UPDATE enabled`。
- 修复把有限值、0..32.767 V 范围和 start/stop 顺序校验移到 CONFIG_UPDATE 入口之前。`core-task2-invalid-green.log` 为 22/22，`core-task2-all-tests.log` 为 4/4 configurations、53/53 cases。
- `core-task2-board-builds.log` 记录 v0.4/v0.4.2 normal 与 sysbuild 四次构建；west 顶层的源码是 `bms-firmware/` symlink，因此 wrapper 从顶层调用时路径必须是 `bms-firmware/scripts/wsl/build-bms.sh`。

## 2026-07-19：实施隔离

- 用户选择顺序式子代理开发，并明确授权在固件仓库 `.worktrees/` 下创建隔离 worktree。
- `.worktrees/` 原先未被 Git 忽略；创建前先加入 `.gitignore`，避免隔离目录污染仓库状态。
- 隔离实施分支为 `feat/bms-c1-v0.4.2-implementation`；本地 SDD 账本 `.superpowers/` 也被忽略，不进入固件提交历史。
- 源码仍位于 E 盘；west 元数据、Zephyr 依赖、Python 虚拟环境、SDK 与所有构建树仍必须位于 WSL ext4。

## 2026-07-18：设计基线

- 硬件仓库存在未提交设计修改和生成物，整个 `E:\hardware\bms-c1` 必须保持只读。
- 固件 Fork 与上游 `main` 初始 HEAD 相同，均为 `654aabb4fb5ea7f015d1c41a9913800a018bb2d3`。
- 上游 BMS-C1 已使用 ESP32-C3 和原生 USB Serial/JTAG，不需要从其他 MCU 重做基础移植。
- 上游 DTS 的分流器为 300 µΩ，改版为 200 µΩ；该值会影响所有电流计算和保护阈值。
- 上游 GPIO10 用于 CAN standby，改版 GPIO10 用于 ST7735S RS/DC，CAN 收发器常开。
- 上游 v0.4 overlay 将 GPIO6/7 作为旧 RS485 禁用脚；改版复用为显示 SPI。
- 2026-07-03 的硬件分析报告输入哈希与当前原理图不一致，不得作为当前结论。
- CST816D 无 INT、ST7735S 无软件 CS/RESET、分口并联 MOS 控制均需用真实驱动和硬件验证，当前不宣称已支持。

## 2026-07-18：实施计划证据

- Zephyr v4.4 自带 `hynitron,cst8xx` 驱动；没有 `irq-gpios` 时使用定时轮询，`rst-gpios` 可省略。
- Zephyr v4.4 的 `sitronix,st7735r` 支持 ST7735S，但面板分辨率、X/Y offset 和 gamma 仍需供应商资料确认。
- 当前原理图中 U4 PDSG（39 脚）经 Q12 从 BAT+ 向 PACK+ 形成母线预放电；PCHG（40 脚）经 Q13 从 CPACK+ 向 BAT+ 形成低电芯电压预充电。
- TI TRM SLUUBY2B 第 168 页确认：改版的并联充放电路径要求 `FET Options[SFET]=0`，不得沿用上游串联模式的 `SFET=1`。
- TI TRM SLUUBY2B 第 35、169 页确认 PCHG/PDSG 的启动、停止、超时与压差语义；详细哈希和参数证据见 `datasheets/manifest.json`。
- 淘宝短链解析到商品 ID `679102912929`，但当前会话浏览器列表为空，详情 SSR/API 又被登录与反爬页阻断；只把用户提供的标题用于确认 80x160，不宣称已读取淘宝 SKU 或详情图。
- Adafruit `INITR_MINI160x80` 在 commit `62112b90...` 使用 colstart 24、rowstart 0；插件变体为 26、1。两者只能作为试验 profile，最终 offset 由实物四边边框测试决定。

- 2026-07-19：新增根目录 GUIDE.md，记录源码树、关键文件、WSL ext4 构建路径、普通/sysbuild 产物、west 烧录、USB 串口、ESP USB-JTAG/OpenOCD 调试和常见故障排查。

## 2026-07-24：Sysbuild 首次实物烧录地址冲突

- 实物日志显示 MCUboot 与 App 均写入 `0x10000`；App 的第二次擦除覆盖了刚写入的 MCUboot。两次 `Hash of data verified` 只能证明各次写入正确，不能证明多镜像布局正确。
- 根因是公共 `bms_c1.dts` 的 `zephyr,code-partition = &slot0_partition` 被 MCUboot 子镜像继承；MCUboot 专属 overlay 原先只覆盖 console，没有选择 `boot_partition`。
- 红灯证据 `state/logs/sysbuild-layout-red.log` 明确失败于 MCUboot code partition。修复后 MCUboot runner 使用 `zephyr.bin@0x0`，App runner 使用 `zephyr.signed.bin@0x10000`。
- `state/logs/sysbuild-layout-rebuild.log` 记录 v0.4.2 sysbuild 重建成功，`sysbuild-layout-green.log` 记录布局检查通过；`sysbuild-layout-v040-regression.log` 记录 v0.4 sysbuild 回归通过。
- 生成 `.config` 证实 MCUboot 的 `CONFIG_SERIAL`、`CONFIG_CONSOLE` 和 `CONFIG_BOOT_BANNER` 均关闭；修复后不应期待 MCUboot 串口 banner，实物验证目标是 App 的 USB console。
- 本轮只完成离线构建验证；按用户要求未访问 `/dev/ttyACM0`、未执行 `west flash`、未擦除 Flash，因此尚未宣称实物启动恢复。

## 2026-07-26：温度监测与硬保护设计

- TI TRM 的复用引脚配置确认：测量类型 `01` 参与电芯温度保护，`10` 只报告而不参与保护，`11` 参与 FET 温度保护；CFETOFF、HDQ 和 DDSG 均支持 ADC/热敏电阻模式。
- 用户确认五路外接探头均为 10 kΩ、B3435 K，并批准将 TS1、TS3、HDQ、CFETOFF、DDSG 配置为 `0x0B`，采用逐路自动识别、45°C 软件报警和断线锁存报警，不直接关闭放电。
- 原理图 `TEMP_DCHG` 实际连接 DDSG；固件必须按物理引脚配置并保留误命名说明。
- 用户批准将 DCHG 和 DFETOFF 配置为 `0x0F`，共用 BQ76952 OTF：100°C、2 秒触发，80°C 硬件恢复；应用层继续锁存关断，冷却且低电流后人工清除。
- 当前 `BMS_ERR_FET_OVERTEMP` 已由驱动读取，但未包含在充、放电禁止掩码中；实施必须补齐并测试。
- 设计规格：`docs/superpowers/specs/2026-07-26-bms-c1-v0.4.2-temperature-protection-design.md`。
- 用户已复核书面规格；详细实施计划拆分为板级 DTS、BQ OTF、纯状态机、BMS 热锁存、ThingSet/NVM、启动失败关断、全量构建与低功率验收七个任务。

## 2026-07-29：温度功能离线实现与验收

- 完整 Twister 回归为 4/4 configurations、111/111 cases；旧的 51 cases 记录不再代表当前完整测试规模。
- 公共 BMS IC 测试不能断言所有驱动都返回 `BMS_IC_CONF_ALL`；驱动允许只返回实际 applied flags。测试必须检查返回成功并包含当前用例必需的 flags。
- ThingSet `Conf` 组回调的 `obj` 只代表最后一个 child，不能据此判断整组字段。温度配置采用 PRE_WRITE 整组快照、POST_WRITE 差异检测与事务回滚，并用真实 parser 的混合字段顺序测试约束。
- 当前 west 对 Sysbuild 根目录执行 `west flash` 会要求选择单个 domain；首次烧录必须显式烧录 `mcuboot` 和 `app`，并在烧录前核对 runners 与 `0x0`/`0x10000` 地址。
- BQ76952 `FET_CONTROL` 为 write-only。离线测试只能证明关断命令成功送达；实际 MOSFET 栅极和电流路径仍需低功率板级测量。
- 本轮完成离线测试、四套构建和布局验证，未连接、烧录或启动实物，温度保护实物验收仍未完成。

## 2026-07-30：整分支审查修复与新鲜回归

- 初次整分支审查报告为 3 Critical、6 Important、2 Minor。修复波 `d9069ab..9345dd8` 增加首次完整快照门禁、持续采集故障 fail-closed、统一 checked shutdown、legacy 温度校验、BQ 配置回读、旧板 capability 隔离、异步命令结果、freshness/恢复遥测和单调时间恢复计时。
- 最终新鲜 Twister：BQ769x2 32/32、BMS 90/90、完整 integration 5/5 configurations 与 145/145 cases，均无 warning。完整回归包含新增 `bq769x2_legacy` 配置，不能继续沿用旧的 4/4、111/111 作为当前规模。
- 四套构建均成功：`bms_c1@0.4.2` 普通/Sysbuild、`bms_c1@0.4.0`、`bms_c1@0.3.0`；所有输出目录由 `findmnt` 确认为 WSL ext4。
- Sysbuild 新鲜布局为 MCUboot `zephyr.bin@0x0`（32288 B）与 App `zephyr.signed.bin@0x10000`（506732 B）；两个 domain 的 `west flash -H` 只读上下文一致，未连接或烧录设备。
- `git diff --check 654aabb..9345dd8` 通过。GUIDE 已移除临时 worktree 硬编码，改用规范 checkout 和可配置 `BMS_SOURCE_ROOT`。
- 离线结果仍不能证明 write-only `FET_CONTROL` 对应的实际 MOS 栅极状态；五路外接 NTC、真实 OTF、持续 I2C 故障和人工恢复必须继续做实物验收。

## 2026-07-30：显示/触摸 Task 1

- `01aa2b7` 为 v0.4.2 声明 ST7735S 和 CST816D；显示 Kconfig 放在 revision-specific `app/boards/bms_c1_0_4_2.conf`，避免 v0.4.0/v0.3.0 因缺少 DT node 产生依赖警告。
- 第一次构建在 DTS 阶段发现启用 ESP32 `spi2` 后必须补齐 `#address-cells`/`#size-cells`；第二次编译发现启用 INPUT 后已有 `gpio-keys` 必须声明 `zephyr,code`，现为 GPIO3 电源键补充 `INPUT_KEY_POWER`。
- 新鲜普通构建、Sysbuild、v0.4.0、v0.3.0 均成功且无 warning；Sysbuild 保持 MCUboot `32288 B@0x0`、App `509116 B@0x10000`。最终 checker 对新 normal/sysbuild 返回 0，对旧无显示构建返回 1。
- 当前只证明 DTS、Kconfig 和编译合同；ST7735 offset、色序、四边边框和 CST816D 坐标仍必须通过实物验证。

## 2026-07-30：显示/触摸 Task 2

- `59c7407` 增加可降级诊断 UI：四边单像素白框、RGB 色带和触摸十字；UI 初始化失败只记录 warning，BMS 安全启动和保护循环继续运行。
- 主审发现通用 `CONFIG_DISPLAY && CONFIG_INPUT` 会让其他显示/输入组合误编译 v0.4.2 专属 `cst816d` 模块，`fa6167c` 改为 revision + ST7735R + CST8XX 三重 capability guard。
- 初次触摸回调只消费 X/Y，未消费 CST8xx 以 `INPUT_BTN_TOUCH + sync` 表达的松手帧；修复后纯状态 helper 覆盖 press/move/release，松手会清除十字。
- Zephyr 4.4 的笼统 big-endian 注释与具体枚举容易混淆：`PIXEL_FORMAT_RGB_565` 的内存图和官方 sample 都使用 native `uint16_t`，`RGB_565X` 才显式交换字节。本板 `madctl=0` 报告 `RGB_565`，因此不额外交换 `scanline`。
- 最终新鲜结果：显示聚焦 3/3，完整 integration 6/6 configurations、148/148 cases，无 warning；v0.4.2 普通/Sysbuild 通过，Sysbuild 为 MCUboot `32288 B@0x0`、App `509228 B@0x10000`。此前同一 Task 的 v0.4.0/v0.3.0 重建也通过且显示符号未启用。
- 离线测试不能确定面板实际 offset、MADCTL 色序或 CST816D 坐标方向，必须用实物四边/三色/四角测试验收。

## 2026-07-30：实物 Bring-up 准备

- 清单已生成于 `docs/bring-up/bms-c1-v0.4.2-checklist.md`，记录当前 Sysbuild 的镜像大小、SHA-256、runner 地址、FET-off 门禁和显示/触摸验收表。
- 只读检查时 Windows `usbipd list` 未显示当前连接的 ESP32-C3，WSL 中也没有 `303a:1001` 或 `/dev/ttyACM*`，因此本轮未执行烧录、复位或实物测试。
- 当前 runner context 仍为 MCUboot `zephyr.bin@0x0` 和 App `zephyr.signed.bin@0x10000`；设备接入后必须显式烧录两个 domain。

## 2026-08-03：四页 BMS 状态 UI

- 将本地最新实现节点 `6f0ebb1` 推送为 `origin/feat/bms-c1-v0.4.2-implementation`，并从该节点创建独立 worktree 分支 `feat/bms-c1-v0.4.2-status-ui`；原实现 worktree 的三份未跟踪 evidence 未进入新分支。
- 不启用 CFB/LVGL。ST7735 RGB565 使用静态 `80 * 160 * 2 = 25600 B` 全帧缓冲和单次 `display_write()`；自有 5x7 字体只覆盖固定的大写仪表标签。
- BMS 主循环在每个完整采集周期后复制显示快照；渲染与 SPI 写入在独立、最低应用优先级、3072 B 栈的 workqueue 中执行，不持有快照锁。触摸设备未就绪只关闭翻页，不关闭状态显示。
- 6S 页面固定保留原始 C1-C6 索引，不过滤压紧无效单体，避免中间通道异常时后续编号错位。显示侧 SOC 15/25% 与单体压差 30/80 mV 颜色只用于视觉提示，不改变 BQ76952 或 BMS 保护决策。
- 正式四页之外保留隐藏诊断模式：长按约 1.5 秒进入/退出，模式内显示四边白框、纯 RGB 色带和按压十字，正常短按仍只循环四个状态页。
- 首次聚焦构建因 `bms_common.h` 的错误位宏依赖未显式包含 `BIT()` 定义而失败；补充 Zephyr util 依赖后，第二次红灯为故障数量格式缓冲的静态截断告警。扩大固定缓冲后初版聚焦为 12/12，完整回归为 6/6 configurations、157/157 cases，均无 warning。
- v0.4.2 普通构建 FLASH 508644 B、DRAM 205424 B/378640 B；Sysbuild App FLASH 510180 B、DRAM 199136 B/365328 B。v0.4.0、v0.3.0 回归均无 warning。
- Sysbuild 布局检查通过：MCUboot `32288 B@0x0`，App `510348 B@0x10000`。Windows checkout 的脚本为 CRLF，WSL 直接执行会命中 `bash\r`；只读校验通过 `sed` 去除输入流行尾后交给 `bash -s`，没有改写脚本。
- 本轮只完成离线实现与验证；实物仍需核验 RGB/BGR、面板 offset、触摸方向、刷新撕裂、状态文本边界和 UI workqueue 栈峰值。

## 2026-08-03：状态 UI 审查收口

- 只读审查发现采集失败后可能显示 BQ 驱动部分更新值；最终实现将非 fresh 的 SOC、电压、电流、单体、单体数和均衡数全部失效为占位符，页头显示 `WAIT` 或 `STALE`。
- 可选 NTC 明确区分从未接入 `--`、当前断线 `LOST` 和恢复后仍锁存 `LATCH`；当前过温优先于历史锁存。FET、SHNT、AFE 的有限越界温度按 `-40..125°C` 显示有效范围判为 `INVALID`。
- BQ76952 的 OTF 为聚合状态，故障文字改为 `BOARD OTF`；FET/SHNT 仅按实测值与运行时 `fet_ot_limit` 比较后分别高亮。实体按钮调用 `bms_shutdown()` 后会在 10 秒等待前补交 `SHUT` 快照。
- 最终新鲜结果：显示聚焦 18/18，完整 integration 6/6 configurations、163/163 cases，均无 warning。v0.4.2 普通构建 FLASH 508692 B、DRAM 205424/378640 B；Sysbuild App FLASH 510212 B、DRAM 199152/365328 B；v0.4.0、v0.3.0 回归无 warning。
- 最终布局为 MCUboot `32288 B@0x0`、App signed `510380 B@0x10000`。对应日志为 `status-ui-focused-final.log`、`status-ui-full-final.log`、`status-ui-v042-build-final.log`、`status-ui-v042-sysbuild-final.log` 和 `status-ui-layout-final.log`。
