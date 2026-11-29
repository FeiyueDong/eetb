# GMTools 第七阶段验收记录

日期：2026-11-29。基线 `3c9afbcf6113343423af4db1010b3bdb895fb1b0`（`feat: finish P6`）。范围：`docs/9.GMTOOLS_PHASE7_DEVELOPMENT.md` 的 M0–M8。本记录只登记实际执行过的检查；没有执行的项标为 NOT RUN，缺少依赖或样本的标为 SKIPPED/BLOCKED，不以前几阶段的 PASS 代替。

## 构建与依赖

- Linux x86_64，Qt 6.12.0（`/home/yue/Qt/6.12.0/gcc_64`），Eigen 3.5.0（`/usr/include/eigen3`），nlohmann_json 3.12.0，xmake 3.1.2，Linguist 工具 `/usr/lib/qt6/bin/{lupdate,lrelease}`。
- libmseed v3.5.3 由项目内联配方从 GitHub tag 源码构建，锁定 SHA-256 `1173bf3bcdb16a94b3d360d46ab4b3b7f2e22733a894babd625e9671d7cd9278`，静态库安装于构建缓存 `$XMAKE_GLOBALDIR/.xmake/packages/l/libmseed/3.5.3/…`。
- 命令：
  ```bash
  cd GMTools
  env XMAKE_GLOBALDIR="$PWD/build/xmake-global" XMAKE_CONFIGDIR="$PWD/build/xmake-phase6-config" \
      XMAKE_SKIP_HISTORY=y xmake f -c -y --build_gui=y -o build/xmake-phase6
  env XMAKE_GLOBALDIR="$PWD/build/xmake-global" XMAKE_CONFIGDIR="$PWD/build/xmake-phase6-config" \
      XMAKE_SKIP_HISTORY=y xmake build -j 8
  ```
- 结果：`build ok`，产出 `build/xmake-phase6/linux/x86_64/release/{gmtools,gmtools_gui,translations/gmtools_zh_CN.qm}`。翻译共 558 条，`lrelease` 报 558 finished / 0 unfinished。

## 结果状态表

| 项 | 状态 | 证据 |
| --- | --- | --- |
| T0 遗留缺陷 | PASS | 对数轴按有效正坐标建域、平移在对数空间、Welch 先验段长、非有限结果失败、显式 `--channel` 优先、抽稀单调性缓存（见下） |
| T1 运行时/数值 | PASS | Butterworth 系数、零相位输出、重采样、积分、微分均与 SciPy/NumPy 对照 |
| T2 截取/去均值/去趋势 | PASS | 1–20 s 截取 1901 样本、偏移 1.0 s；去均值/线性趋势与解析值一致 |
| T3 滤波 | PASS | 5 组系数最大相对误差 8.6e−16；`filtfilt` 最大绝对差 9.5e−13；CLI 全链路 1.8e−14 |
| T4 积分/微分 | PASS | 与 `numpy.cumtrapz(x·9.80665, dt)` 差 0；中心差分与 NumPy 差 0 |
| T5 重采样 | PASS | 100→50 Hz 差 1.4e−14；200→50 Hz 的 5 Hz 幅值 1.0，70 Hz 混叠被压制（>30 dB） |
| T6 配方与 CLI | PASS | 保存/载入配方输出逐字节一致；配方错误与参数校验均有明确退出码；JSON 摘要正确 |
| T7 处理窗口 | PARTIAL | 离屏构造、计算、三页与截图通过；真实鼠标交互、取消按钮点击与关闭流程 NOT RUN |
| T8 集成与文档 | PARTIAL | 主窗口入口已编译；完整 GUI 手工闭环 NOT RUN；Windows 构建 NOT RUN |

## 运行证据

### 滤波器与重采样对照

参考数据由 SciPy 1.18.1 / NumPy 2.5.5 生成（`build/phase7/ref_coeffs.h`、`filtfilt_ref.csv`、`resample_ref.csv`），测试程序 `build/phase7/filter_test.cpp`：

```
Butterworth coefficient checks: 5/5 within 1e-12 (max relative 8.6e-16)
zero-phase bandpass vs scipy.signal.filtfilt: max abs diff 9.49e-13
resample 100 -> 50 Hz vs filtered linear reference: max abs diff 1.39e-14
PASS
```

CLI 全链路（Helena AT2，5093 点、dt 0.01、g）：

```bash
gmtools process <AT2> --filter-mode bandpass --filter-low 0.1 --filter-high 20 --to csv -o filtered.csv
# 与 scipy filtfilt 比较：max abs diff 1.84e-14
gmtools process <AT2> --integrate --differentiate
# 积分峰值 0.058739 m/s，与 cumtrapz 差 0；再微分与中心差分差 0
gmtools process <AT2> --crop 0.5:10.5
# 1001 样本，relative_start 0.5，CSV 头 time_basis elapsed
gmtools process <200 Hz 5 Hz + 70 Hz> --resample 50
# 1000 样本，dt 0.02，5 Hz 幅值 1.0，混叠比 ~0，RMS 0.7071
```

配方往返：

```bash
gmtools process <AT2> --crop 1:5000 --remove-mean --detrend 1 \
  --filter-mode bandpass --filter-low 0.2 --filter-high 15 --filter-order 2 \
  --resample 50 --save-recipe recipe.json --to csv -o a.csv
gmtools process <AT2> --recipe recipe.json --to csv -o b.csv
cmp a.csv b.csv   # 无输出，逐字节一致
```

错误路径（均以非零退出）：

```
process accepts either --recipe FILE or inline steps, not both            (exit 2)
process requires --recipe FILE or at least one step                       (exit 2)
operations[0].type: expected crop, remove_mean, detrend, filter, integrate, differentiate or resample (exit 1)
process requires --to FORMAT together with --output PATH                  (exit 2)
```

### M0 遗留缺陷

- 对数轴：`AnalysisPlot` 用全量有限正值构造对数完整域，DC 仍保留在线性域与导出数据中；无有效正值时拒绝并回退线性，不伪造正数。
- 对数平移：`AxisView::pan` 在变换空间位移，`zoom` 与 `apply` 共用同一约束。
- Welch：`segment_length > n` 在计算 `n − segment_length` 之前报错（`the Welch segment length (M samples) exceeds the record length (N samples)`）。
- 非有限：统计、强度、频谱、反应谱在结果非有限时报错并返回不可用，不再输出 null 却标记成功。
- 显式通道：`--channel N` 清除预设的 quantity 筛选；同时给出 `--channel` 与显式筛选规则报参数错误。
- 抽稀：`display_points` 在曲线绑定时一次性判断单调性，后续二分查找；`AnalysisPlot::draw_readout` 对无序数据退化为有界线性扫描。

### GUI 离屏检查

`build/phase7/gui_smoke.cpp`（`QT_QPA_PLATFORM=offscreen`）载入 Helena AT2，构造 `ProcessingDialog`，设置裁剪 1–20 s、0.2–10 Hz 零相位带通、去均值，点击 Process，等待结果就绪后逐页截图：

- `build/phase7/gui/processing_0.png`：Comparison，Original 蓝 / Processed 橙，处理后曲线从 1.0 s 开始；
- `build/phase7/gui/processing_1.png`：Spectrum 对比，10 Hz 以上与近 DC 被压低的可见；
- `build/phase7/gui/processing_2.png`：Summary，5093 → 1901 样本、dt 0.01 s、acceleration (g)、3 步、诊断为空。
- 程序输出 `processed=1`，退出正常；stderr 仅有 offscreen 平台的 `propagateSizeHints()` 提示。

## 未验证 / 未完成

| 项 | 状态 | 原因 |
| --- | --- | --- |
| 真实鼠标缩放/拖动/读数交互 | NOT RUN | 无 X 服务器，离屏平台无法产生真实指针事件 |
| 取消按钮与关闭窗口时的协作停止 | NOT RUN | 需要长任务的人工时序；Core 已有 stop 检查点，离屏未覆盖 |
| 主窗口完整手工闭环（导入→处理→导出→分析） | PARTIAL | 主窗口入口与编译已验证，离屏只覆盖处理窗口 |
| 多通道同时处理 | IMPLEMENTED / NOT RUN | Core `process_file` 支持多通道原子处理，GUI 首版按单通道编辑 |
| Windows / MSVC 构建 | NOT RUN | 无 Windows 环境 |
| 科研级重采样（多相、精确分数延迟） | 明确不做 | 第一版只交付 `linear_v1` 与基础抗混叠 |
| 批处理多个文件 | 明确不做 | 本阶段不新增批量处理命令 |
| 处理配方进入转换预设 | 明确不做 | 配方是独立文件，预设 schema 不变 |

## 已知限制

- 滤波与处理均在内存快照上执行，不修改磁盘原文件，也不改变主窗口用于转换的波形；处理结果通过导出或分析窗口使用。
- 频率响应在 `[1/8, 8]` 采样率比内有效；超出范围明确拒绝，而不是静默截断。
- 积分使用零初值或用户给定的常数初值；不对结果做基线校正，积分峰值标注为估计值。
- GUI 首版一次只处理一个通道；所有步骤一次性顺序执行，步骤编辑后必须重新处理才能导出。
