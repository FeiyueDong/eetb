# 第八阶段验收记录

本文件记录第八阶段（P7 收尾、修复与交互/性能优化）在**当前工作树**中的实际运行证据。状态词含义：

- **IMPLEMENTED**：代码已完成，但本轮没有运行验证。
- **COMPILED**：参与构建并通过编译。
- **PASS**：本轮实际运行并核对结果。
- **PARTIAL**：运行了主要路径，仍有子项未验证。
- **NOT RUN**：本轮未运行。
- **SKIPPED / BLOCKED**：缺少数据或依赖。

## 基线与环境

| 项 | 值 |
| --- | --- |
| 基线提交 | `ddfb420`（feat: finish P7） |
| 工作树 | 第八阶段改动未提交（README、`include/gmtools/processing.hpp`、`src/cli`、`src/processing`、`src/formats/text_provenance.cpp`、`src/core/data.cpp`、`src/gui/{analysis_plot,processing_dialog}`、翻译、文档） |
| 工具链 | xmake 3.1.2、Qt 6.12.0（`/home/yue/Qt/6.12.0/gcc_64`）、g++（C++20）、Eigen 3.5 |
| miniSEED | libmseed 3.5.3（源码回退，xmake 内置配方；默认 `enable_mseed=true`） |
| 构建 | `XMAKE_GLOBALDIR="$PWD/build/xmake-global" xmake build -j 8` → `build ok`，产物 `build/xmake-phase6/linux/x86_64/release/` |
| 翻译 | `lupdate` 589 条、`lrelease` 589 finished / 0 unfinished |

## 模块状态

| 模块 | 内容 | 状态 |
| --- | --- | --- |
| M0 | 对数轴/平移、Welch 段长、非有限结果、显式通道优先、抽稀绑定 | IMPLEMENTED + PASS（前两项在 P7 已实测，本轮回归） |
| M1 | 可见区间抽稀、两级缓存、重绘合并 | IMPLEMENTED + PASS（悬停/缩放计时） |
| M2 | 图例显隐、可见曲线纵轴域、读数只取可见曲线 | IMPLEMENTED + PASS（截图与纵轴刻度） |
| M3 | 双图比较、按需异步频谱 | IMPLEMENTED + PARTIAL（切页计算与分图已验证，迟到结果/取消未单独构造） |
| M4 | 截取模式分离、去趋势统一、滤波参数契约 | IMPLEMENTED + PASS（CLI 等价性与错误路径） |
| M5 | 多通道处理、查看/处理分离、导出筛选 | IMPLEMENTED + PARTIAL（处理两通道、切换查看已验证；子集导出仅代码检查） |
| M6 | 历史事件、标定归档、报告、侧车 | IMPLEMENTED + PASS（归档链数值等价、报告与侧车生成） |
| M7 | 翻译、README、来源与验收文档 | IMPLEMENTED |

## T0–T8

| 编号 | 检查 | 结果 |
| --- | --- | --- |
| T0 | 构建与既有功能回归 | **PARTIAL**：默认完整构建通过；三通道 `convert` 写出 3 个 CSV 且源文件哈希不变；`analyze`/`process` 冒烟正常 |
| T1 | 24 万点绘图性能 | **PASS**：双曲线首帧 0–1 ms、悬停 50 帧 2 ms、缩放 10 帧 103–110 ms（离屏软件渲染）；悬停不触发抽稀或频谱计算 |
| T2 | 图例显隐与纵轴自适应 | **PASS**：隐藏振幅 1.0 的曲线后纵轴缩到 ±0.4；全部隐藏时曲线清空但图例保留、可恢复 |
| T3 | 截取契约 | **PASS**：`--crop-time 0:20` 与 `--crop-samples 1:2001` 输出逐字节一致；负数、混合模式、越界、`end<start` 均报错；GUI 模式下拉与参数回填已实现（未截图该对话框） |
| T4 | 滤波/去趋势/重采样契约 | **PASS**（滤波部分）：lowpass `--filter-cutoff 15` 成功；LP 传 `--filter-low`、band 传 `--filter-cutoff`、band 只给一端均退出 2 并给出指引；重采样末端变化只在该步记录的修复为代码检查 |
| T5 | 按需频谱与状态 | **PARTIAL**：未切到频谱页时不计算；切页后后台计算并显示两侧谱；迟到结果用 `spectrum_signature()` 丢弃（构造性验证未做） |
| T6 | 多通道处理 | **PARTIAL**：`three.csv` 三通道中选两个处理成功，切换查看通道不重跑；导出对话框默认全选（子集导出未运行） |
| T7 | 历史、报告、侧车 | **PASS**：counts→手动标定→数值缩放→积分→CSV（metadata 头）→回读再处理，`analyze stats` 的 `absolute_peak 0.19998000000000002`、`mean 0.06765` 与处理前完全一致；`provenance.steps` 保留 `archive` 与 `processing`；报告与侧车文件生成且结构正确 |
| T8 | 真实桌面 GUI | **NOT RUN**：本机无显示服务器，只有离屏渲染 |

## 运行证据

```sh
# 构建
cd GMTools
XMAKE_GLOBALDIR="$PWD/build/xmake-global" XMAKE_CONFIGDIR="$PWD/build/xmake-phase6-config" \
  XMAKE_SKIP_HISTORY=y xmake build -j 8

# 多通道发布与源文件保护
gmtools convert build/phase5-fixtures/three.csv --first-line 2 --layout columnar \
  --time-column 1 --dt 0.01 --to csv --output build/p8v/out
# three_Ch1.csv / three_Ch2.csv / three_Ch3.csv；sha256(输入) 不变

# 截取两种模式等价
gmtools process record.at2 --crop-time 0:20   --to csv -o a.csv --text-header metadata
gmtools process record.at2 --crop-samples 1:2001 --to csv -o b.csv --text-header metadata
cmp a.csv b.csv   # 相同

# 滤波参数契约
gmtools process record.at2 --filter-mode lowpass --filter-cutoff 15 --to csv -o lp.csv
gmtools process record.at2 --filter-mode lowpass --filter-low 15  --to csv -o x.csv   # exit 2
gmtools process record.at2 --filter-mode bandpass --filter-cutoff 5 --to csv -o y.csv # exit 2

# 历史归档与报告/侧车
gmtools process counts.csv --first-line 2 --dt 0.01 --input-unit counts --quantity acceleration \
  --calibration manual --calibration-factor 0.002 --calibration-unit "m/s2" --numeric-factor 2 \
  --integrate --to csv -o counted.csv --text-header metadata \
  --processing-report build/p8h/report.json --history-sidecar
gmtools info counted.csv | grep -E "history.original_quantity|history.steps"
gmtools process counted.csv --crop-samples 1:100 --to csv -o counted_again.csv --text-header metadata
gmtools analyze counted_again.csv --type stats   # 与处理前绝对值、均值一致
```

## 离屏界面截图

| 文件 | 内容 |
| --- | --- |
| `GMTools/build/phase8/processing_0.png` | 处理窗口 Comparison：三通道中选两个、只画当前通道、Original/Processed 双色、细线 |
| `GMTools/build/phase8/processing_1.png` | Spectrum：切页后后台计算，两侧谱叠加/分图 |
| `GMTools/build/phase8/processing_2.png` | Summary：样本数、dt、步数、诊断 |
| `GMTools/build/phase8/legend_one.png` | 隐藏较大曲线后纵轴自动缩到 ±0.4，图例灰化删除线 |
| `GMTools/build/phase8/legend_none.png` | 全部隐藏：曲线为空、图例保留可恢复 |

## 已知限制与未完成项

1. **真实桌面 GUI 未验收**：本机无 X/Wayland 显示，仅有 `QT_QPA_PLATFORM=offscreen`。鼠标滚轮/拖动、框选、图例点击的真实事件路径、高 DPI 与主题切换均为 NOT RUN。
2. **频谱取消/迟到结果**：代码有 generation 与 signature 检查，但没有构造“计算中切换配方/通道”的自动化用例。
3. **导出子集**：处理窗口导出对话框允许取消勾选通道，本轮未运行该路径。
4. **性能数据**：计时在离屏软件渲染下取得；Qt 的宽笔 `drawPolyline` 在该环境异常慢，已改用 cosmetic 笔并记录微基准，真实桌面数值可能不同。
5. **历史侧车**：只写 JSON，不写 SAC/miniSEED 专用注释；读入侧车并恢复历史的工具尚未提供。
6. **Windows/MSVC**：未构建。
7. 本阶段没有新增数值算法，P7 的滤波/重采样/积分数值验证结论继续有效。

## 结论

第八阶段要求的 M0 缺陷修复、绘图性能与交互、双图比较与按需频谱、截取/滤波/去趋势契约、多通道处理、历史归档与报告侧车均已实现，并在 Linux 精简/完整构建下取得可复现的运行证据；真实桌面交互与 Windows 构建仍待后续验收。
