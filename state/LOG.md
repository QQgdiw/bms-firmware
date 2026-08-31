# 项目排障与决策日志

## 2026-08-28：BQ76952 Data Memory 诊断 A/B

- 基于实物已确认的前提：VC 采样链修复后 REG18 稳定约 1.8 V，BQ 进入 ACTIVE，地址 0x08、DEVICE_NUMBER、6 节电芯读取正常；当前失败集中在 Data Memory 地址 0x92FA~0x9302 的 0x3E/0x3F 地址 echo 超时。
- `bq769x2_config_update_mode()` 现在在 SET/EXIT 前后及模式确认时打印 Battery Status 原始值和 CFGUPDATE、SEC、SS、PF、SD_CMD、SLEEP 位，用于区分密封状态与配置模式未进入。
- `bq769x2_data_read()` 现在记录失败时第 1、2、100 次 0x3E/0x3F echo；不在循环内逐次打印，避免串口刷屏。
- 仅当目标地址属于 Data Memory（0x9180~0x93FF）时，地址写入后的首次等待从 50 us 临时增加到 2 ms；普通 Subcommand 时序不变。该改动是 A/B 诊断，不代表最终时序结论。
- 诊断 Sysbuild 构建目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-bq-dm-diag1`；构建日志：`state/logs/bq-dm-diag1-build.log`；布局日志：`state/logs/bq-dm-diag1-layout.log`。构建树位于 WSL ext4，布局为 MCUboot `zephyr.bin@0x0`、App `zephyr.signed.bin@0x10000`，App 约 511100 B。
- 本轮未执行 west flash、未修改硬件目录、未提交 Git。实物验证时重点观察：`SEC=...` 是否 SEALED、`CFGUPDATE=1` 是否成立，以及 echo 是否固定为旧地址/全零或跳变为其他合法地址。
- 后续安全诊断增加：当 `SEC=3` 时仅按 BQ76952 要求将默认 UNSEAL `0x0414, 0x3672` 的小端字节直接写入 `0x3E/0x3F`，确认 `SEC=2` 后再写入默认 FULLACCESS `0xFFFF, 0xFFFF`，确认 `SEC=1` 才发送 SET_CFGUPDATE；任一步失败即返回错误并停止配置，不改变 fail-safe。

## 2026-08-27：首轮 6S 实物诊断

- 实测电池包/BAT 为 24.43 V，但 REG18、REG1 均为 0 V；串口首次 I2C 访问连续返回 `-14`，设备号读取失败。
- 结合 BQ76952 数据手册和原理图，REG18=0 V 与 BQ SHUTDOWN 状态一致；BAT 有电不等于芯片处于 NORMAL。当前板上 RST_SHUT 直接接地，WAKE/TS2 通过 TP15、R54=5.1 kΩ 引出，唤醒应优先使用硬件 WAKE 测试，不可由 I2C 软件完成。
- v0.4.2 overlay 原先继承公共 `used-cell-channels = <0xFFFF>`，与 6S 仅使用 VC0..VC5 的接线不符，已覆盖为 `<0x003F>`。同时 v0.4.2 专属 Kconfig 设为 `CONFIG_BAT_CAPACITY_AH=10`、`CONFIG_CELL_TYPE_NMC=y`；旧 revision 不继承这些默认值。
- 实物唤醒前的门禁测量：`+3V3`、SDA(GPIO8)、SCL(GPIO9) 空闲电平约 3.3 V；仅在确认 TP15/WAKE 后使用限流电阻短接到 BMS GND 唤醒，随后等待约 300 ms 并复位 MCU。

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
- 诊断构建 `bms-c1-v0.4.2-status-ui-diag2` 已加入 BMS 启动/关断、fail-closed、BQ mode 和 data-write 地址日志；构建成功，FLASH 使用 508964 B。
- 静态追踪证实启动失败调用 `bms_shutdown()` 只发送 FET_CONTROL；显式 `BQ769X2_SUBCMD_SHUTDOWN (0x0010)` 仅在长按按钮后的 `BMS_IC_MODE_OFF` 路径发送，不能据此解释启动时 REG18 掉电。
- KiCad 只读分析确认 `REG18 -> JP4 -> U3 EN`，`WAKE/TS2` 通过 R54=5.1 kΩ 接 BTN_HIGH/TP15，I2C 地址为 0x08、SDA=GPIO8、SCL=GPIO9。
- BQ76952 数据手册证据：REG18 是内部 1.8 V LDO；SCL/SDA 的数字 VIH 典型门限为 0.66 x VREG18，热敏/ADC 配置下多功能脚输入上限为 VREG18+0.3 V；I2C ACK 错误在 Zephyr ESP32 驱动中返回 -EFAULT(-14)。原理图 R32/R33 当前上拉到 +3V3，需实物核查其与 BQ 1.8 V I/O 电平的兼容性以及是否造成 ACK 失败。

## 2026-08-28：BQ 安全解锁诊断镜像

- `bq769x2_interface.c` 新增最小 `SEC=3 -> UNSEAL -> SEC=2 -> FULLACCESS -> SEC=1` 流程；默认 key 不匹配或状态未变化时返回错误，不继续 `SET_CFGUPDATE`/Data Memory 初始化。
- 安全 key 按 BQ76952 TRM 通过单次两字节 I2C 事务连续写 `0x3E/0x3F`，每个 16 位 word 使用小端字节序；未使用普通 Subcommand checksum/length 封装。key 值不写入日志。
- 最新 Sysbuild 构建目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-bq-security-diag2`；构建成功，MCUboot `zephyr.bin` 32288 B，App `zephyr.signed.bin` 511772 B。
- 最新布局检查通过：MCUboot `zephyr.bin@0x0`，App `zephyr.signed.bin@0x10000`。本轮未执行实物烧录。

## 2026-08-28：Data Memory 50 us A/B 镜像

- 保留已通过实机验证的默认 UNSEAL、FULLACCESS、SET_CFGUPDATE 流程和 Security/BMS 启动诊断日志，仅将 `bq769x2_data_read()` 的首次等待从诊断值 2 ms 恢复为原始 50 us。
- 独立构建目录为 `/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-bq-security-50us-ab`；本轮不处理地址发现、触摸或启动早期 chip-id 日志，也不执行实物烧录。
- Sysbuild 构建和布局检查通过：MCUboot `zephyr.bin` 32288 B 写入 `0x0`，App `zephyr.signed.bin` 511772 B 写入 `0x10000`；是否仍能得到 `activate=0`、`configure=0` 必须由本镜像实机日志判定。

## 2026-08-28：BQ Security 正式收尾

- 50 us A/B 镜像实机确认 `SEC=3 -> 2 -> 1`、`CFGUPDATE=1`、`activate=0`、`configure=0`、`error flags=0`；因此 0x92FA~0x9302 失败根因是 SEALED 状态，2 ms Data Memory 等待不是修复条件。
- 正式实现保留 50 us 原始等待；默认 UNSEAL/FULLACCESS key 集中为 `bq769x2_interface.c` 文件内私有常量，并通过独立 key-pair helper 连续写入，不记录 key 内容。
- 删除 Data Memory echo 第 1/2/100 次采样，以及 UNSEAL/FULLACCESS/CFGUPDATE 正常路径 Battery Status 日志；保留 UNSEAL、FULLACCESS、SET/EXIT_CFGUPDATE 和 CFGUPDATE 状态确认的错误日志。
- 最终 Sysbuild 位于 `/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-bq-security-final`；构建成功，布局检查为 MCUboot `zephyr.bin` 32288 B @ `0x0`、App `zephyr.signed.bin` 511292 B @ `0x10000`。

## 2026-08-30：BQ 电压测量只读诊断镜像

- 实机新现象：真实6S电池在BQ引脚侧约25.12 V；驱动测得 Cell1~6 求和24656 mV、Stack 23740 mV，原有一致性检查按设计返回失败并触发 fail-closed。本轮不调整容差或安全路径。
- `bq769x2_detect_cells()` 在原一致性判断前、每次激活仅执行一次只读诊断：读取Cell1~16，输出STACK/PACK/LD的signed I2 raw和`raw*10 mV`，读取全部16路Cell Gain、PACK/TOS/LD/ADC Gain、Vcell/Vdiv Offset，并完成5组150 ms间隔的Cell1~6和高压通道采样。
- 诊断读取失败只记录错误，不并入原检测算法的错误码；诊断不写Data Memory、不修改`vcell_mode`、Security、50 us时序、FET、fail-safe或硬件目录。
- TI TRM类型证据保存于`state/evidence/bq76952-voltage-diagnostic-sources.json`：Cell/ADC Gain和两项Offset为I2，PACK/TOS/LD Gain为U2。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-bq-voltage-diag1`。构建成功；布局为MCUboot `zephyr.bin` 32288 B @ `0x0`，App `zephyr.signed.bin` 511964 B @ `0x10000`。本轮未烧录、未提交。

## 2026-08-30：BQ 电压诊断 diag2

- diag1实机确认Cell1 direct为3738 mV、Cell2~6约4173~4180 mV、Stack 23690 mV，5组数据稳定；在CFGUPDATE=1读取的Gain/Offset全0不能代表运行时factory trim。
- diag2替换diag1的全16节和5组采样。诊断插入默认Security解锁成功之后、`SET_CFGUPDATE`之前，先输出Battery Status并要求`SEC=1/CFGUPDATE=0`；状态不符时只记录错误并跳过诊断，不改变原流程返回值。
- Calibration只读项：Cell1~6 Gain(I2)、PACK/TOS/LD Gain(U2)、ADC Gain(I2)、Vcell/Vdiv Offset(I2)。Raw ADC只读项：DASTATUS1/2的Cell1~6 Voltage Counts(I4)，以及READ_CAL1的PACK/TOS/LD ADC Counts(I2)与sample counter。
- direct对照项为Cell1~6 mV和STACK/PACK/LD signed raw及`raw*10 mV`；诊断错误不并入启动错误码，不写入任何Data Memory。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-bq-voltage-diag2`。构建成功；布局为MCUboot `zephyr.bin` 32288 B @ `0x0`，App `zephyr.signed.bin` 512380 B @ `0x10000`。本轮未烧录、未提交。

## 2026-08-30：状态 LED 只读链路诊断

- 新现象为 BMS 已进入 NORMAL 且 error flags=0，但红绿 LED 均不亮；本轮未修改 BQ、Security、fail-safe、FET、校准或硬件目录。
- 静态链证据：`app/src/CMakeLists.txt` 无条件编译 `leds.c`；ELF 包含 `_k_thread_data_leds`、`_k_thread_obj_leds`、`_k_thread_stack_leds` 和 `leds_update_thread`，确认 `K_THREAD_DEFINE` 静态线程已进入镜像。是否实际运行仍需实机日志确认。
- 最终生成 DTS：`led-red -> gpio0 pin 1 flags 0`，`led-green -> gpio0 pin 0 flags 0`；flags 0 对应 ACTIVE_HIGH。
- `leds.c` 保留原状态判定，新增端口名/引脚/极性/ready、configure 返回值、set 返回值、BMS state/current/idle threshold/requested output 日志；正常周期日志限速为约2 s一次并在状态或请求变化时立即输出。
- 每次启动且两个 GPIO ready/configure 均成功后执行一次：红亮绿灭、红灭绿亮、红绿全亮，每阶段700 ms，随后回到原 `leds_update()` 控制。该自检仅用于诊断，不作为最终永久行为。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-led-diag1`。构建日志 warning=0、error=0；布局检查为 MCUboot `zephyr.bin` 32288 B @ `0x0`、App `zephyr.signed.bin` 513036 B @ `0x10000`。`git diff --check` 无空白错误，仅有 Windows Git 的 LF→CRLF 提示。本轮未烧录、未提交。

## 2026-08-30：LED 线程栈 A/B 诊断

- `led-diag1` 实机没有任何 LED 诊断日志，GPIO0/GPIO1 也无可见输出，而 BMS 主流程正常到 `DIS -> NORMAL`；当前假设为原 LED 线程 256 B 栈不足。
- 仅修改 `app/src/leds.c`：线程栈由256 B临时提高到1024 B；`printk("LED THREAD ENTRY\\n")` 是线程函数内第一个可执行语句，位于`device_is_ready()`、LOG和GPIO操作之前。原三阶段700 ms自检完整保留。
- ELF证据：`_k_thread_stack_leds`大小为`0x400`（1024 B），且包含`LED THREAD ENTRY`字符串。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-led-stack-diag1`。构建warning=0、error=0；布局为MCUboot `zephyr.bin` 32288 B @ `0x0`、App `zephyr.signed.bin` 513052 B @ `0x10000`。`git diff --check`无空白错误，仅有LF→CRLF提示。本轮未烧录、未提交。

## 2026-08-30：LED 静态线程延迟启动 A/B

- `led-stack-diag1`实机在1024 B栈下仍无`LED THREAD ENTRY`和GPIO输出，基本排除256 B栈不足。
- Zephyr 4.4证据：`CONFIG_GPIO_INIT_PRIORITY=40`；GPIO在POST_KERNEL级初始化；`kernel/init.c`在APPLICATION级初始化完成后调用`z_init_static_threads()`；`K_THREAD_DEFINE`文档明确delay单位为ms。因此零延迟静态线程通常不应早于GPIO设备初始化。
- `CONFIG_MAIN_THREAD_PRIORITY=0`，LED优先级4；理论上主线程若长期不阻塞可使LED饥饿，但当前主循环配置500 ms周期并调用绝对时间`sleep`，故需实机调度证据而非直接断言。
- 最小A/B仅把`K_THREAD_DEFINE(leds, 1024, ..., 4, 0, 0)`改为`K_THREAD_DEFINE(leds, 1024, ..., 4, 0, 2000)`；入口打印、ready/configure/set日志和三阶段自检不变。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-led-delay-diag1`。warning=0、error=0；ELF包含线程data/object、1024 B栈、入口函数和入口字符串；布局为MCUboot `zephyr.bin` 32288 B @ `0x0`、App `zephyr.signed.bin` 513052 B @ `0x10000`。本轮未烧录、未提交。

## 2026-08-30：LED 线程显式启动 A/B

- 用户确认`led-delay-diag1`仍无LED入口日志和GPIO输出，且App烧录地址、大小与Hash校验明确成功。
- `leds.c`将静态线程初始delay改为`SYS_FOREVER_MS`，阻止自动启动；栈保持1024 B，入口`printk`和三阶段自检不变。
- `main.c`在`button_init()`之后输出`MAIN START LED THREAD`并显式调用`k_thread_start(leds)`。该位置位于已经成功的BMS启动之后、主测量循环之前。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-led-explicit-start-diag1`。warning=0、error=0；ELF同时包含`MAIN START LED THREAD`和`LED THREAD ENTRY`，线程栈符号为`0x400`；布局为MCUboot `zephyr.bin` 32288 B @ `0x0`、App `zephyr.signed.bin` 513084 B @ `0x10000`。`git diff --check`无空白错误，仅有LF→CRLF提示。本轮未烧录、未提交。

## 2026-08-30：LED 标准线程入口签名 A/B

- 显式启动版实机确认`main()`打印`MAIN START LED THREAD`并执行`k_thread_start(leds)`，但LED入口标记未出现，问题已收敛到线程启动后的执行/调度链。
- 原`void leds_update_thread()`经`K_THREAD_DEFINE`内部强转为`k_thread_entry_t`，调用不匹配属于C未定义行为；本轮仅改为`void leds_update_thread(void *p1, void *p2, void *p3)`，入口打印仍为第一个可执行语句，随后用`ARG_UNUSED`处理参数。
- 1024 B栈、`SYS_FOREVER_MS`、main显式`k_thread_start`、GPIO日志和三阶段自检均不变。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-led-entry-signature-diag1`。warning=0、error=0；ELF保留线程data/object、`0x400`栈和双标记；布局为MCUboot `zephyr.bin` 32288 B @ `0x0`、App `zephyr.signed.bin` 513084 B @ `0x10000`。本轮未烧录、未提交。

## 2026-08-30：LED 线程状态与强制让出诊断

- 当前配置已启用`CONFIG_THREAD_MONITOR=y`、`CONFIG_THREAD_NAME=y`、`CONFIG_THREAD_STACK_INFO=y`，无需新增Kconfig即可调用公开`k_thread_state_str()`。
- Zephyr 4.4的`k_thread_start()`为`k_wakeup()`封装；main现按before start、after start、主动`k_sleep(20 ms)`、after main sleep顺序打印LED tid和状态。线程优先级仍为4，main优先级仍为0。
- 预期判据：start前应为sleeping；start后若为queued说明wakeup成功；main休眠期间应出现LED入口，随后自检sleep可能使状态再次为sleeping；dead/aborting等状态则指向线程异常终止。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-led-thread-state-diag1`。warning=0、error=0；ELF包含状态API、线程data/object、`0x400`栈及全部诊断字符串；布局为MCUboot `zephyr.bin` 32288 B @ `0x0`、App `zephyr.signed.bin` 513164 B @ `0x10000`。`git diff --check`无空白错误，仅有LF→CRLF提示。本轮未烧录、未提交。

## 2026-08-30：LED 调度饥饿线程清单

- 实机结果为LED tid `0x3fca7570`：start前sleeping，`k_thread_start()`后queued，main显式睡眠20 ms后仍queued；因此线程对象和wakeup正常，问题属于未获得CPU调度。
- 当前`CONFIG_NUM_PREEMPT_PRIORITIES=15`，有效抢占优先级为0..14，LED优先级4合法；main优先级0，system workqueue为协作优先级-1。
- `main.c`使用`k_thread_foreach_unlocked()`在start后和main休眠20 ms后各打印一次全部线程的name/tid/prio/state/current，不修改优先级。该API基于已有`CONFIG_THREAD_MONITOR/NAME`，未新增配置。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-led-thread-dump-diag1`。warning=0、error=0；ELF包含线程遍历API、所有清单字符串、LED对象及`0x400`栈；布局为MCUboot `zephyr.bin` 32288 B @ `0x0`、App `zephyr.signed.bin` 513292 B @ `0x10000`。`git diff --check`无空白错误，仅有LF→CRLF提示。本轮未烧录、未提交。

## 2026-08-30：ThingSet Live周期只读诊断

- 实机线程清单：`thingset_sdk`优先级2在main休眠前后持续queued；LED优先级4、BT LW WQ优先级10、display/input/shell优先级14均queued，确认是系统性低优先级饥饿而非LED专属故障。
- `Address discovery failed -114`来自CAN地址发现异步发送回调；`thingset_can`由queued转pending，不是持续ready源。持续ready源为SDK专用workqueue。
- ThingSet SDK的`live_reporting_period`默认1000 ms但属于可写NVM项。CAN live handler执行后以绝对时间重新调度；代码没有拒绝0，若NVM值为0会立即自重投递并使优先级2 workqueue永久ready。当前只是高概率假设，尚无运行时值证据。
- `main.c`在LED诊断前只读打印`live_reporting_enable`和`live_reporting_period`，不写变量、不保存NVM。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-thingset-live-period-diag1`。warning=0、error=0；布局为MCUboot `zephyr.bin` 32288 B @ `0x0`、App `zephyr.signed.bin` 513324 B @ `0x10000`。本轮未烧录、未提交。

## 2026-08-30：ThingSet报告负长度安全修复诊断

- 实机输出`THINGSET LIVE: enable=1 period_ms=1000`，零周期假设被否定。
- 当前Live subset包含45项，共享TX缓冲区1024 B。`thingset_report_path()`接口明确“成功返回长度、失败返回负ThingSet响应码”。Serial/Bluetooth/WebSocket原实现把`int len`直接传给`size_t len`发送函数；负数会转换为巨大无符号长度。Serial随后在优先级2 SDK workqueue内执行近乎无限的`uart_poll_out()`循环，可完整解释全局低优先级饥饿。
- CAN路径已有`len <= 0`保护，Shell路径已有`len > 0`判断。独立WSL仓库`/home/crocodile/workspaces/bms-firmware/thingset-zephyr-sdk`当前detached HEAD `8b32f7d`，本地修改`src/serial.c`、`src/bluetooth.c`、`src/websocket.c`：非正长度先释放共享锁，负值记录错误并原样返回，不进入发送函数。
- SDK和主固件`git diff --check`均通过。WebSocket当前未启用，Serial/Bluetooth保护字符串已进入最终ELF。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-thingset-report-len-fix-diag1`。warning=0、error=0；布局为MCUboot `zephyr.bin` 32288 B @ `0x0`、App `zephyr.signed.bin` 513436 B @ `0x10000`。本轮未烧录，两个仓库均未提交。

### 实机闭环

- `THINGSET LIVE: enable=1 period_ms=1000`，排除零周期。
- Serial与Bluetooth均稳定返回`-225`；该值等于`-THINGSET_ERR_RESPONSE_TOO_LARGE`（0xE1），证明45项文本Live报告超过1024 B共享TX缓冲区。
- 加入负长度边界后，LED线程立即进入；GPIO1红灯/GPIO0绿灯均ready，configure与全部set返回0；三阶段自检完成，NORMAL/0 mA下请求RED=1、GREEN=1。
- 线程快照由`thingset_sdk queued`、LED/display/input/shell queued恢复为各低优先级线程可运行/休眠，确认原根因是Serial发送接口将-225隐式转换为巨大`size_t`后近乎无限轮询UART。
- 当前保护修复解决了调度安全问题，但Serial/Bluetooth Live报告仍因容量不足每秒丢弃并报错；容量/格式属于后续正式功能决策，不能以提高LED优先级掩盖。

## 2026-08-31：耦合双色LED正式逻辑与诊断清理

- 实机已证明LED线程、GPIO ready/configure/set本身正常；早先不运行的根因是ThingSet负报告长度转换为巨大`size_t`后造成低优先级线程饥饿。
- 删除三阶段自检、入口打印、线程状态/全局清单、显式`k_thread_start()`和ThingSet周期打印；LED静态线程恢复delay=0自动启动，1024 B栈暂时保留。
- GPIO1为红、GPIO0为绿，ACTIVE_HIGH；两路属于互斥耦合输入。切色函数总是先关闭另一颜色，再开启目标颜色，禁止软件请求`RED=1/GREEN=1`。
- 状态表：fail-closed红常亮；其他有效错误红色200 ms亮/200 ms灭；NORMAL绿常亮；CHG/DIS绿色500 ms亮/500 ms灭；OFF每2 s绿亮100 ms；无故障SHUTDOWN熄灭。
- `bq-voltage-diag2`按用户要求暂时保留。Sysbuild目录`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-led-coupled-final1`；warning/error=0；布局为MCUboot 32288 B@0x0、App 512652 B@0x10000。未烧录、未提交。

## 2026-08-31：CFGUPDATE遗留恢复与ThingSet长度诊断

- 实机发现ESP32复位后BQ仍为`SEC=1/CFGUPDATE=1`。源码确认`bq769x2_activate()`在`bq769x2_init_config()`失败时直接返回，未执行`EXIT_CFGUPDATE`；BQ持续由电池供电，因此该状态跨MCU复位保留。
- 进入配置前现读取Battery Status；若发现遗留`CFGUPDATE=1`，先发送并确认`EXIT_CFGUPDATE`，等待250 ms完成一次电压刷新，再运行voltage diag2并重新进入配置。
- 激活配置和常规配置均只在成功进入CFGUPDATE后写Data Memory；配置体失败时仍执行并检查`EXIT_CFGUPDATE`，不改变电压一致性容差或fail-safe。
- v0.4.2临时将`CONFIG_THINGSET_SHARED_TX_BUF_SIZE`由1024提高到4096。SDK Serial/Bluetooth路径仅首次成功生成`mLive`时打印实际长度和缓冲区大小，不持续刷屏。
- Sysbuild目录`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-cfgupdate-recovery-thingset-len-diag1`；warning/error=0；布局为MCUboot 32288 B@0x0、App 513116 B@0x10000。未烧录、未提交。

## 2026-08-31：正式候选版日志与缓冲区收敛

- 实机测得Serial与Bluetooth的`mLive`文本报告长度均为1210 B；v0.4.2共享TX缓冲区由诊断用4096 B收敛为2048 B，保留约838 B增长余量。一次性长度打印已删除，Serial/Bluetooth/WebSocket的`len <= 0`解锁、负错误返回保护仍保留。
- 删除voltage-diag2的Calibration、DASTATUS Raw ADC和READ_CAL1输出；正式启动只打印一条`Voltage:`，汇总Cell1~Cell6与STACK/PACK/LD。普通BQ子命令写入日志已删除，Security解锁、遗留CFGUPDATE恢复、fail-closed及启动失败错误未删除。
- ThingSet CAN地址claim和discovery失败各使用独立30秒限频器，避免未连接CAN时持续刷屏，同时不隐藏首次及周期性故障证据。
- 主固件与独立ThingSet SDK仓库的`git diff --check`均通过。正式Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-formal-rc1`；构建warning=0、error=0；布局检查为MCUboot `zephyr.bin` 32288 B@`0x0`、App `zephyr.signed.bin` 512204 B@`0x10000`。
- 本轮未烧录、未提交。ThingSet SDK当前仍是detached HEAD上的本地修改；正式推送前必须把SDK修复提交到可追踪分支并更新固件manifest引用，否则仅提交固件仓库不会携带这些改动。

## 2026-08-31：长按关机停留soft shutdown初步诊断

- 无USB供电实测：长按3秒后LED熄灭，10秒后执行`BQ769x2 mode OFF: sending SHUTDOWN subcommand`，但BQ REG18持续1.8 V，ESP32未断电。
- 当前BQ始终保持FULLACCESS，TRM SLUUBY2B第68页规定FULLACCESS下`0x0010 SHUTDOWN()`发送一次即可；驱动当前确实发送一次，因此不能把“两次命令”当作默认修复。
- TRM第69至70页规定：若LD高于`VWAKEONLD`或TS2低于`VWAKEONTS2`，器件停留soft shutdown；FET/测量/通信关闭但不会进入最低功耗SHUTDOWN。BQ76952数据手册给出`VWAKEONLD=0.8/1.45/2.25 V(min/typ/max)`。
- 启动日志显示`LD=24.46 V`。KiCad只读追踪确认U4.41(LD)经R30=10 kΩ连接PACK+，U4.22(TS2)经R54=5.1 kΩ连接按钮WAKE网络。当前首要实测是关机后的LD、PACK+和TS2电压。
- 软件另有可观测性缺陷：`main()`调用`bms_ic_set_mode(...OFF)`后忽略返回值，无法区分I2C写失败与命令接受后受LD/TS2阻塞；尚未修改控制逻辑或建立调试分支。

### LD/TS2复测与shutdown-diag1

- 无USB、长按关机并释放按钮后实测LD约0.40 V、TS2约3.26 V。LD低于数据手册`VWAKEONLD`最小0.8 V，TS2高于`VWAKEONTS2`最大1.1 V，已排除这两个外部电平继续阻塞完整SHUTDOWN的直接解释。
- 新建`debug/bms-c1-v0.4.2-hw-bringup`。`BMS_IC_MODE_OFF`发送命令前只读Battery Status、FET Status、PACK、LD、Shutdown FET Off Delay和Shutdown Command Delay；随后打印`0x0010`写入返回值，并在2 ms后只探测一次Battery Status。仍只发送一次SHUTDOWN，不改Security、CFGUPDATE、FET控制或fail-safe。
- `main()`现检查并记录`bms_ic_set_mode(...OFF)`返回值，解决原先静默丢弃写入错误的问题。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-shutdown-diag1`；warning/error=0；布局MCUboot `zephyr.bin` 32288 B@`0x0`、App `zephyr.signed.bin` 512652 B@`0x10000`。未烧录、未提交。

### 实机关机日志闭环

- 关机前日志：Battery Status `raw=0x0300`、`SEC=3`、`CFGUPDATE=0`、`SD_CMD=0`；FET Status可读，PACK约770 mV、LD约760 mV。结合TS2约3.26 V，外部关机电平条件满足。
- 单次`0x0010`写返回0，但2 ms后Battery Status仍可读且`SD_CMD=0`，证明I2C写成功不等于SEALED关机序列已启动。
- TRM规定SEALED必须在4秒内连续发送两次`0x0010`，UNSEALED/FULLACCESS只需一次。当前驱动固定发送一次，因此在运行时重新SEALED后必然无法关机。
- Security:Settings:Security Settings[SEAL]会在复位或退出CONFIG_UPDATE/DEEPSLEEP时进入SEALED，解释了启动配置前`SEC=1`、配置完成后关机时`SEC=3`的迁移。关机时读取`0x9252/0x9253`失败是SEALED禁止Data Memory直接读取的预期结果。
- 由该日志得到的修复要求是按关机时实时SEC决定命令次数；SEALED两次命令必须连续，中间不得插入状态、延时配置或其他BQ命令。此阶段尚未实施，随后由`shutdown-diag2`完成。

### shutdown-diag2：SEC感知关机修复

- 将SEC状态常量集中到`bq769x2_registers.h`，Security解锁和关机路径共享同一组`FULLACCESS=1/UNSEALED=2/SEALED=3`定义。
- 关机先读取Battery Status；SEALED选择2次SHUTDOWN，UNSEALED/FULLACCESS选择1次，非法SEC或状态读取失败时明确返回错误。SEALED第一次写入成功后仅等待500 µs，再立即执行第二次写入；中间没有日志、状态读取或Data Memory访问。
- 两次写入完成后统一打印结果；2 ms后若Battery Status仍可读则要求`SD_CMD=1`，仍为0时返回`-EIO`；若I2C已不可用则按BQ已进入关机/soft-shutdown序列记录，不进行自动重试。
- 删除关机时对`0x9252/0x9253`的读取，因为退出CFGUPDATE后Security Settings[SEAL]使芯片SEALED，此时Data Memory直接读取必然失败。FET/PACK/LD只读快照和`main()`返回值检查保留。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-shutdown-diag2`；warning/error=0；布局MCUboot `zephyr.bin` 32288 B@`0x0`、App `zephyr.signed.bin` 512844 B@`0x10000`。未烧录、未提交。

### shutdown-diag2实机通过与冷唤醒新问题

- 实机关机日志为`SEC=3 commands=2`、两次写入结果均为0，2 ms后Battery Status为`raw=0x2300/SD_CMD=1`，随后原生USB端口随设备掉电消失；用户确认关机和按钮重新开机均恢复，SEALED双命令修复通过。
- 冷唤醒后出现红灯先闪后常亮；再按ESP32复位键后绿灯先闪后常亮。红灯常亮对应`last_fault_errno<0`的fail-closed，说明首次冷唤醒的`bms_startup()`失败，而BQ稳定后仅复位ESP即可成功。
- 当前激活重试仅覆盖DEVICE_NUMBER读取（3次、间隔10秒），后续detect_cells/电压一致性与配置阶段没有等价的冷启动ready重试。尚无首次冷唤醒串口日志，不能在I2C未就绪、ADC未刷新或配置失败之间作最终判断。
- 原生USB终端若通过DTR/RTS触发`USB_UART_CHIP_RESET`会改变被测启动过程；下一步应在设备关机时预先运行不操纵调制解调器控制线的端口等待/读取命令，再按键冷唤醒并保存日志。
- 首次尝试使用`picocom --noinit --noreset`时，未初始化的终端处理使Zephyr Shell ANSI控制序列被回送为输入，产生大量`command not found`，不适合作为冷启动捕获方式。改为保留picocom默认初始化、仅使用`--noreset`，同时省略`--lower-dtr/--raise-dtr`。
- 冷唤醒红灯状态下执行带`--lower-dtr`的picocom后立即转为绿色，证明该选项触发ESP复位并使已经稳定的BQ启动成功；该日志只能证明复位后正常，不能代表首次冷唤醒。

### cold-start-delay-diag1

- 采用最小A/B：仅在v0.4.2进入`bms_startup()`前固定等待5秒，并在等待后打印`Cold-start A/B: 5000 ms guard complete; starting BMS IC`。该版本既让原生USB主机有时间打开端口，也让BQ从SHUTDOWN完成冷唤醒。
- 固定延时不改变I2C、Security、CFGUPDATE、FET、fail-safe或后续重试；它只用于判断启动失败是否对冷唤醒时间敏感。若A/B通过，正式修复仍需换成有边界的可观测ready/retry，而不是永久保留5秒睡眠。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-cold-start-delay-diag1`；warning/error=0；布局MCUboot `zephyr.bin` 32288 B@`0x0`、App `zephyr.signed.bin` 512908 B@`0x10000`。ELF确认guard字符串存在；未烧录、未提交。

### startup-replay-diag1

- 5秒固定延时实机仍由绿色频闪转为红色频闪，不能证明是单纯BQ启动不足5秒；该临时guard已删除。
- usbipd必须在设备枚举后手工attach，无法可靠接收原生USB上电瞬间日志。诊断不跨复位保存，改为在`bms_startup()`返回后将activate/configure/overall结果、BMS状态、锁存错误、原始fault errno及shutdown errno暂存在本次运行RAM。
- 独立低优先级线程在快照完成后15、30、60秒使用`printk()`重放同一条结构化记录；即使启动失败导致`main()`返回，该线程仍可运行，方便attach后抓取。诊断只观察现有结果，不发起额外BQ访问。
- `bms_startup()`使用`-EINPROGRESS`标记未到达的configure阶段，因此activate失败可与configure失败直接区分；现有fail-closed及返回路径不变。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-startup-replay-diag1`；warning/error=0；布局MCUboot `zephyr.bin` 32288 B@`0x0`、App `zephyr.signed.bin` 513036 B@`0x10000`。ELF确认重放字符串存在；未烧录、未提交。
- 实机冷唤醒重放在30秒和60秒均为`activate=0 configure=0 overall=0 state=0 flags=0 fault=0 shutdown=0`。这证明BQ激活、配置和启动期fail-closed均成功；`state=0`是`bms_startup()`结束瞬间的OFF快照，不是重放时刻的实时状态。
- 实物随后由绿色频闪转为红色频闪。按当前灯效，OFF无错误时为低占空比绿色脉冲，红色频闪对应后续`bms_effective_error_flags()`非零；下一步应重放实时状态/错误字段，不能继续归因于BQ尚未启动。

### startup-live-replay-diag2

- 保留diag1启动快照，并在每个15/30/60秒重放点增加实时RAM只读快照：BMS state、`ic_data.error_flags`、`latched_error_flags`、effective flags、last fault/shutdown errno、连续采集失败数及完整快照标记。
- 实时重放不调用BQ驱动、不发起I2C事务、不改变错误标志或状态机，专门区分IC实时保护错误、软件锁存错误和连续采集失败。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-startup-live-replay-diag2`；warning/error=0；布局MCUboot `zephyr.bin` 32288 B@`0x0`、App `zephyr.signed.bin` 513180 B@`0x10000`。ELF确认`STARTUP DIAG REPLAY`和`STARTUP DIAG LIVE`字符串均存在；未烧录、未提交。
- 实机15/30/60秒实时值稳定为`state=0 ic_flags=0 latched=0x00008000 effective=0x00008000 fault=0 shutdown=0 acquisition_failures=0 snapshot=1`。`0x00008000`为`BMS_ERR_TEMP_SENSOR_FAILURE`；BQ无实时保护错误、完整采集持续成功，红灯来自软件板载温度有效性锁存。
- 该位仅在一次fresh完整采集中MOSFET或分流器温度不处于−40～125°C时置位，且不会自动清除。v0.4.2的MOSFET温度来自DCHG、分流器温度来自DFETOFF；需记录首次与后续温度值，验证是否为退出CFGUPDATE后首帧温度ADC尚未稳定。

### temperature-first-sample-diag3

- 在主循环第一次`BMS_IC_DATA_ALL`成功后、调用`bms_process_measurement_cycle()`进行温度有效性判断前，将MOSFET(DCHG)、分流器(DFETOFF)温度和IC错误标志缓存到本次运行RAM。
- 15/30/60秒重放同时打印首次温度快照和当前温度，单位为m°C；非有限浮点值使用`INT32_MIN`表示。该诊断复用正常采集结果，不新增I2C事务、不清除`0x8000`锁存。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-temperature-first-sample-diag3`；warning/error=0；布局MCUboot `zephyr.bin` 32288 B@`0x0`、App `zephyr.signed.bin` 513308 B@`0x10000`。ELF确认FIRST/LIVE温度字符串存在；未烧录、未提交。
- 实机首次完整采集为`mosfet_mC=-273150 shunt_mC=-273150 ic_flags=0`，15/30秒实时温度稳定为`27150/27750 m°C`。两路首帧均为BQ温度寄存器原始值0，后续硬件和通道读数正常。
- 当前`bms_temperature_update()`在任一fresh样本越过−40～125°C时立即永久置位`BMS_ERR_TEMP_SENSOR_FAILURE`；因此首帧未就绪值触发`0x8000`，后续正常温度不会自动清除，状态持续OFF。正式修复必须在温度资格确认前保持OFF，并对持续无效设置有界失败，不能简单忽略首帧或放宽温度范围。

### board-temp-qualification-rc1

- 新增板载温度启动资格状态：第一次有效MOSFET/分流器温度出现前，完整采集仍可用于数据刷新，但`bms_process_measurement_cycle()`返回`-EAGAIN`且不执行状态机，因此FET保持OFF。
- 第一次fresh无效温度启动5秒单调时间窗口；窗口内出现有效样本即资格通过，持续5秒无效才锁存`BMS_ERR_TEMP_SENSOR_FAILURE`。资格通过后，运行期任何fresh无效板载温度仍沿用立即锁存策略。
- 删除启动REPLAY/LIVE和首帧温度诊断线程/快照。正式ELF不含`STARTUP DIAG`或`STARTUP TEMP`字符串，仅保留“等待、资格通过、资格超时”三条有界日志。
- BQ模拟器补齐默认`0x0414/0x3672` UNSEAL和`0xFFFF/0xFFFF` FULLACCESS状态迁移，并在每个测试初始化时恢复SEALED，使测试环境与实机Security协议一致；生产Security代码未修改。
- 定向BMS测试92/92通过；完整native_sim回归6/6 configurations、165/165 cases通过且无warning。
- Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-board-temp-qualification-rc1`；warning/error=0；布局MCUboot `zephyr.bin` 32288 B@`0x0`、App `zephyr.signed.bin` 513004 B@`0x10000`。未烧录、未提交。
- 实机冷关机再按键唤醒验证通过：启动行为与资格确认设计一致，BMS最终进入NORMAL且绿灯保持常亮，未再出现`0x00008000/BMS_ERR_TEMP_SENSOR_FAILURE`锁存。冷启动首帧温度问题完成闭环。

### formal-cleanup-final

- ThingSet SDK 的Serial/Bluetooth/WebSocket非正报告长度保护和CAN错误30秒限频已提交到`QQgdiw/thingset-zephyr-sdk`，提交`c75f513d7efc89004931c79333444a57b3501b58`；固件`west.yml`固定到该提交。
- 删除临时启动重放、温度首帧、LED线程/自检、报告长度和SHUTDOWN正常路径诊断；保留Security/CFGUPDATE、fail-closed、启动失败和SHUTDOWN协议错误日志。
- 完整native_sim回归6/6 configurations、165/165 cases通过且无warning。
- 最终Sysbuild目录：`/home/crocodile/workspaces/bms-firmware/build/bms-c1-v0.4.2-status-ui-formal-final`；构建warning/error=0；布局MCUboot `zephyr.bin` 32288 B@`0x0`、App `zephyr.signed.bin` 512588 B@`0x10000`。
