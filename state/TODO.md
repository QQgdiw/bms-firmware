# 任务状态

## 设计阶段

- [x] 确认 WSL ext4 外部构建策略。
- [x] 确认 ESP32-C3 原生 USB Serial/JTAG。
- [x] 只读核对硬件改动列表和固件上游板定义。
- [x] 选择 `bms_c1@0.4.2` overlay 方案。
- [x] 编写设计规格。
- [x] 用户复核书面设计规格。
- [x] 编写详细实施计划。
  - [x] 环境与上游基线计划。
  - [x] v0.4.2 板级、BQ76952 和功率路径计划。
  - [x] ST7735S/CST816D 与实物验证计划。
- [x] 用户选择顺序式子代理实施方式，并授权仓库内隔离 worktree。
- [x] 批准五路外接 NTC 自动识别与板载 OTF 硬保护设计。
- [x] 编写并自检温度监测与保护设计规格。
- [x] 用户复核书面温度设计规格。
- [x] 编写温度监测与保护详细实施计划。
- [x] 用户选择温度功能实施执行方式：顺序式子代理开发。

## 实施阶段

- [x] 创建隔离 worktree 并确认干净 Git 基线、Ubuntu WSL 2。
- [x] 部署并验收 WSL west/Zephyr 环境（ext4 bootstrap、west update、Python requirements、SDK）。
- [x] 增加确定性环境 verifier，并验证 west topdir、工具版本、ext4、源码 symlink 与 `bms_c1` board discovery。
- [x] 复现 normal/sysbuild 上游基线构建并运行 Twister integration（4/4 配置、51/51 cases）。
- [x] 注册 v0.4.2 board revision 并完成 overlay/DTS/Kconfig contract 与旧 revision 回归。
- [x] 构建上游 bms_c1@0.4.0 基线。
- [x] 修复 BMS-C1 sysbuild MCUboot/App 地址重叠，并完成 v0.4/v0.4.2 离线构建布局回归。
- [x] 实现并构建 bms_c1@0.4.2。
- [x] 适配 BQ76952、功率路径、显示和触摸。
  - [x] 适配 BQ76952 并联 FET、PCHG/PDSG 配置与 PCHG 阈值校验。
  - [x] 实现五路外接 NTC 自动识别、飞控报警和遥测。
  - [x] 实现 DCHG/DFETOFF 共享 OTF 硬保护与人工恢复锁存。
  - [x] 适配显示和触摸。
    - [x] 声明 v0.4.2 ST7735S SPI/MIPI-DBI 与 CST816D 轮询设备，并完成旧板/Sysbuild 回归。
    - [x] 实现可降级的显示/触摸诊断 UI 与 native_sim 测试。
- [x] 完成温度功能离线自动化测试、四套构建、三版本 DTS 契约、Sysbuild 布局和调试指南。
- [x] 修复整分支审查的 3 Critical、6 Important、2 Minor，并在 `9345dd8` 上完成 5/5、145/145 新鲜回归和四套重建。
- [ ] 完成 USB 与实物板分阶段验证。
  - [x] 生成当前镜像指纹、双 domain 烧录和低功率显示/触摸实物清单。
  - [ ] 显式烧录 MCUboot、App 两个 Sysbuild domain，并验证 App USB console。
  - [ ] 完成五路外接 NTC 热插拔、45/40°C 报警回差和断线锁存实物验收。
  - [ ] 完成 DCHG/DFETOFF OTF、人工清除和持续 I²C 故障 fail-closed 实物验收。
  - [ ] 完成 ST7735 四边边框/RGB 色带和 CST816D 四角坐标实物验收。
