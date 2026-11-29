# 第六阶段验收记录

范围：修复与完善（M0 标准 miniSEED 依赖恢复、M1 分析导出保护、M2 强度/频谱/反应谱边界、M3 分析状态与取消、M4 绘图范围、M5 交互与抽稀、M6 预设与分析页、M7 文档与安装）。实施要求见 [`8.GMTOOLS_PHASE6_DEVELOPMENT.md`](../8.GMTOOLS_PHASE6_DEVELOPMENT.md)。

状态标记：`IMPLEMENTED` 代码已实现；`COMPILED` 已通过当前配置编译；`PASS` 有运行证据；`PARTIAL` 部分完成或仅有间接证据；`NOT RUN` 未运行；`SKIPPED` 缺少样本或依赖；`BLOCKED` 环境阻塞。

## 基线与工作树

- 基线提交：`dd5f0a11f12a54c45047be3fd168a210bceb36a9 feat: finish P5`。
- 本阶段改动未提交；工作树同时包含第四、五阶段遗留的文档重命名（用户改动），未做批量重写。
- 依赖：Qt `6.12.0`（`/home/yue/Qt/6.12.0/gcc_64`）、Eigen 3.5、nlohmann/json、xmake `3.1.2`、Qt Linguist `lrelease/lupdate`（`/usr/lib/qt6/bin`）。

## libmseed 依赖（M0）

- 版本锁定 `v3.5.3`，commit `2d34a80a2edd8ea8c1adc3169726fb6f8e0c2578`，GitHub 标签归档 SHA-256 `1173bf3bcdb16a94b3d360d46ab4b3b7f2e22733a894babd625e9671d7cd9278`。
- `xmake.lua` 内联 `package("libmseed")`：`add_urls`（tarball 与 git）、`add_versions`、CMake 静态构建（`BUILD_SHARED_LIBS=OFF`、`BUILD_STATIC_LIBS=ON`、示例与测试关闭）、`on_test` 探测 `msr3_parse`。
- 解析顺序：显式 `--mseed_sdk` → 系统 `mseed.pc`（版本 `>=3.5.3 <4.0.0`）→ xmake 包缓存 → 下载固定版本源码构建。`--enable_mseed` 默认 `y`；`--enable_mseed=n` 保留精简构建，格式表明确提示适配器不可用。
- 本次构建首次联网下载失败一次（`curl: (28) Failed to connect ... after 134000 ms`），重试成功；随后 `install libmseed 3.5.3 .. ok`，构建命令加入 include/lib 路径。

## 构建与入口

```sh
env XMAKE_GLOBALDIR="$PWD/build/xmake-global" \
    XMAKE_CONFIGDIR="$PWD/build/xmake-phase6-config" xmake build -j 8
```

产物：`build/xmake-phase6/linux/x86_64/release/{gmtools, gmtools_gui, translations/gmtools_zh_CN.qm}`。安装规则仍为 `bin/gmtools`、`bin/gmtools_gui` 与 `bin/translations/gmtools_zh_CN.qm`；libmseed 静态链接进 `gmtools_core`，无需额外的运行库文件。

## 验收项

| 编号 | 内容 | 状态 | 证据 |
| --- | --- | --- | --- |
| T0 | 完整依赖构建 | PASS | 默认配置从 v3.5.3 源码构建 libmseed 并完成 Core/CLI/GUI；`--mseed_sdk=<有效前缀>` 配置成功；`--mseed_sdk=/nonexistent` 报 `libmseed.h not found under --mseed_sdk=/nonexistent`；`--enable_mseed=n --build_gui=n` 精简构建成功，`formats` 对 `mseed` 显示 `miniSEED signatures recognized; libmseed 3 adapter unavailable in this build` |
| T1 | 标准/Modified miniSEED | PARTIAL | 花莲 `example/20240902_Hualian_TAPBA0.mseed`：`info` 得到 28 条 Trace、72000 点、dt 0.005、起始 `2024-09-02T08:26:25Z`；`analyze --channel 1 --type stats` 得 `absolute_peak = 5.226511001586914`；同通道导出 v3 后回读数值一致；导出 v2 因两字符通道 `01` 报 `miniSEED 2 requires an FDSN source identifier that fits SEED 2 NSLC codes`（符合约束）。Helena AT2 → v3 → `stats` 得 `absolute_peak = 0.1607605`，与原始 AT2 一致；v3 无工程单位，`intensity` 需显式 `--quantity acceleration --input-unit g` 才可用。Modified 样本 `build/phase3/modified-le.mseed`（247 点、counts、`modified.dimension = acceleration`）可正常读取。真实武汉 wc 与花莲 v2 双字符往返仍 `NOT RUN`（样本未随仓库提供） |
| T2 | 分析导出的源文件保护 | PARTIAL | `gmtools analyze <AT2> --type amplitude -o <AT2>` 报 `target refers to the input file`，源文件 SHA-256 前后一致；GUI 侧 CSV/JSON/PNG 均走 `detail::save_text_file`/`save_bytes_file` 且绑定源路径，静态与编译验证通过，但“已存在目标的确认对话框”未在无头环境点击验证 |
| T3 | 统计与强度 | PASS | 常值加速度 2 m/s²、101 点、dt 0.1：`pga = 2`、`cav = 19.99999999999996`、`ia = 6.407065926875717`、D5-75 `6.999999999999998`、D5-95 `9`；去 `--dt` 后仅 `pga` 可用，其余为 `null`；速度记录 `pgv = 1.0` 直接给出而 `pgd` 标记估计；Helena 实录 PGA `1.576521957325` 与第五阶段一致；GUI 参数页显示 `PGV/PGD unavailable` |
| T4 | 频谱与 Welch | PASS | `--type amplitude --welch` 报 `Welch averaging applies only to the power spectral density; use a full-record FFT for this spectrum type` 并退出 1；`--type psd --welch` 正常写出；GUI 切换 PSD 自动套用 Hann、勾选逐段去均值并启用分段/重叠，实测 `segments 1`、`0.0244141 Hz` 分辨率（5093 点、M=4096）；第五阶段的 NumPy 对照（最大相对差 `3.2e-14`）仍适用 |
| T5 | 反应谱边界 | PASS | 周期网格 `--period-max 1e9 --period-step 1e-9` 报 `the period grid is not representable; increase the step or narrow the range`；FOH 与 RK4 对照（差 < `1e-15`）沿用第五阶段证据；短周期提示为 `short periods below five sample intervals may be poorly resolved by the sampled record`；取消检查点已加入（按周期），实际取消 `NOT RUN` |
| T6 | 分析状态与绑定 | PARTIAL | 无头冒烟中修改窗口后立即显示 `Parameters changed; compute the spectrum again.`，曲线清空且导出按钮禁用；切换 Sa/PSA 只换列不失效；分析窗口持有 `FileData` 快照与源路径，主窗口换文件不影响已打开窗口（代码路径）；取消/关闭流程 `NOT RUN` |
| T7 | 绘图范围与交互 | PASS | 独立测试：缩放至最小跨度 5 后不再缩小、缩放到完整范围后不再外扩、平移越界被夹紧、对数轴在含 0 数据时拒绝、10 万点抽稀保留真实峰值位置（x ≈ 543.21）与首末点；离屏截图确认按光标缩放（18.9–29.1 Hz）、完整复位、标题与刻度不再重叠、科学计数法标签一致 |
| T8 | 预设与集成 | PARTIAL | `apply_preset` 改为“校验 → 解析 → 筛选 → 重建格式/单位 → 恢复 Writer 选项”；未指定单位回落 `Keep input unit`；CLI `--channel` 与 `--select-all/--select-quantity` 互斥（报 `--channel cannot be combined with --select-all or --select-quantity`，退出码 2）。GUI 预设与批量对话框的实际点击流程 `NOT RUN` |

## 运行证据

```sh
# 依赖与构建
xmake f -c -y -o build/xmake-phase6            # 自动获取 libmseed 3.5.3
xmake build -j 8

# 花莲 v2 实录
gmtools info example/20240902_Hualian_TAPBA0.mseed
gmtools analyze example/20240902_Hualian_TAPBA0.mseed --channel 1 --type stats
gmtools convert example/20240902_Hualian_TAPBA0.mseed --channel 1 --to mseed -o build/phase6/rt/hl_ch1_v3.mseed

# 频谱语义
gmtools analyze example/RSN1_HELENA.A_A-HMC180.AT2 --type amplitude --welch -o /tmp/a.csv   # 退出 1
gmtools analyze example/RSN1_HELENA.A_A-HMC180.AT2 --type psd --welch -o /tmp/psd.csv

# 源文件保护
gmtools analyze example/RSN1_HELENA.A_A-HMC180.AT2 --type amplitude -o example/RSN1_HELENA.A_A-HMC180.AT2

# 独立格式核验
python3 scripts/verify_core_formats.py --gmtools build/xmake-phase6/linux/x86_64/release/gmtools \
  --examples example --output build/phase6/verify
```

`verify_core_formats.py` 本次结果：Helena/Trinidad `PASS`、Taiwan SAC `PASS`、legacy v1 `PASS`；花莲 `SKIPPED`（未安装 ObsPy）、武汉与 Modified BTime `SKIPPED`（未提供本地样本）。

## 离屏 GUI 检查

`QT_QPA_PLATFORM=offscreen` 下用 `moc` + `g++` 链接 `libgmtools_core.a` 构造 `AnalysisDialog`，以 Helena AT2 为输入点击 Compute 并截图：

- `build/phase6/gui_spectrum.png`：单边幅值谱，摘要 `5093 samples · 1 segments · window: Rectangular · 0.0196348 Hz resolution · peak 2.47398 Hz`。
- `build/phase6/gui_spectrum_zoom.png` / `gui_spectrum_pan.png`：按光标缩放后视域 18.9–29.1 Hz；过度缩小/平移被夹紧回完整范围。
- `build/phase6/gui_spectrum_logrefused.png`：勾选对数频率轴被拒绝并自动取消勾选。
- `build/phase6/gui_spectrum_psd.png`：PSD 自动 Hann + 逐段去均值，Y 轴统一科学计数法。
- `build/phase6/gui_spectrum_invalidated.png`：修改窗函数后结果失效提示。
- `build/phase6/gui_response.png` / `gui_response_psa.png`：Sa 与 PSA 切换。
- `build/phase6/gui_parameters.png`：参数表与 `unavailable` 标注。

这些文件位于被忽略的 `build/` 目录，不随仓库提交。真实 X11 桌面下的鼠标交互、中英文切换与深浅主题仍未做人工目视验收。

## 已知限制与未完成项

- 真实武汉 Modified wc 实录（240000 点、3 路加速度 + 2 辅助）与花莲 v2 双字符通道导出未运行：仓库只保留花莲 v2 与 197 点的 Modified 夹具。
- GUI 取消（FFT/Welch/反应谱）、关闭窗口时的协作退出、批量对话框与预设对话框的点击流程未在无头环境验证。
- `scripts/verify_core_formats.py` 的花莲与武汉分支依赖 ObsPy 与本地样本，本次 `SKIPPED`。
- Windows/MSVC 构建、安装后翻译加载与高 DPI 布局未验收。
- 绘图框选缩放未实现（首版提供滚轮、拖动、双击复位与复位按钮）；主窗口概览波形沿用第五阶段实现，未迁移到新的范围模型。
