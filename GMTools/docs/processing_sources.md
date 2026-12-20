# 处理算法来源与许可

本文件记录第七阶段信号处理功能的参考来源、方法选择、与参考实现的差异，以及许可结论。只提取一维数值算法并在 GMTools 内重写，不链接、不修改上游项目。

## 参考项目与固定版本

| 项目 | 提交 | 参考文件 | 用途 |
| --- | --- | --- | --- |
| REST | `ff483351ceabd68ef60a92866c73b44a8f6ced8b` | `src/rest_algorithm/intensity_measures/intensity_measures/intensity_measures.hpp` | 累积梯形积分、逐级线性去趋势、采样边界峰值 |
| MSL | `03513d44e9c185597589534569aac6ce27ad290a` | `include/msl/signal/butterworth_filter.hpp`、`filter_design.hpp`、`filter.hpp`、`filtfilt.hpp` | Butterworth 设计、单向递推、反射填充、初始状态 |
| MSL | 同上 | `include/msl/signal/detrend.hpp`、`include/msl/integral/trapz.hpp`、`include/msl/difference/difference.hpp` | 一维去趋势、梯形积分、同长度中心差分 |
| REST GUI | `75c6d91254cc5af87838570dee0017e17bea8807` | `docs/developer/gui/plotting.md`、`src/rest_gui/visualization/channel_plot.cpp`、`src/rest_gui/core/preprocess_preview_spec.*` | 原始/处理后/对比显示与状态身份绑定（行为参考） |
| GMTools | `3c9afbc` | `src/analysis/intensity.cpp`、`src/gui/analysis_plot.*`、`plot_range.*`、`plot_points.*`、`src/core/files.cpp` | 复用本项目已验收的积分、绘图与安全导出能力 |

仓库：<https://github.com/FeiyueDong/rest>、<https://github.com/FeiyueDong/MSL>、<https://github.com/FeiyueDong/rest_gui>。

## 实际实现

### Butterworth 滤波（`src/processing/filter.cpp`）

- 模拟原型极点按 `exp(iπ(2k+n+1)/(2n))` 生成，双线性变换前以 `Ω = tan(πf/fs)` 预畸变。
- 低通/高通/带通/带阻分别构造零点与极点；带通、带阻的原型阶数等于请求阶数，数字滤波器的阶数为原型阶数的两倍，与 `scipy.signal.butter(2, [f1, f2], "bandpass")` 的语义一致。
- 分子增益：低通乘 `Ω^n`，带通乘 `BW^n`，带阻为 `(s²+Ω0²)^n`，高通为 `s^n`；双线性替换 `s = (1−w)/(1+w)`（`T = 2`）后按 `a[0]` 归一化。
- 递推使用转置直接 II 型（DF2T）。初始状态由解析稳态 `y₀ = Σb / Σa` 从末往首反推得到：`s[k] = b[k+1] − a[k+1]·y₀ + s[k+1]`。
- 零相位：`padlen = 3·max(len(a), len(b))`，奇反射填充 `2x[0] − x[padlen−i]`；正向初始状态用**填充后**首样本，反向初始状态用正向末输出。与 `scipy.signal.filtfilt` 的默认策略一致。
- 差异：MSL 使用矩阵/多项式形式与自己的稳定性处理；GMTools 只保留 1–4 阶、一维、实系数的最小实现，并在每 4096 点检查协作取消。

### 积分、微分、去趋势（`src/processing/steps.cpp`）

- 积分：`y[0] = y0`，`y[i] = y[i−1] + (x[i−1] + x[i])·dt/2`，与 REST/MSL 的累积梯形定义一致；输入先换算到 SI，输出物理量提升一级。
- 微分：内部点 `(x[i+1] − x[i−1])/(2dt)`，首末点单侧差商，保持长度与时间轴不变；这是 MSL `difference` 与 REST 强度积分配套的离散方式。
- 去趋势：1 阶使用中心化时间的最小二乘，避免大绝对时间造成病态；与 REST 的逐级去趋势一致。

### 重采样（`src/processing/resample.cpp`）

- `linear_v1` 为本阶段新写的实现，没有上游对应代码。
- 新网格按 `N_new = floor(D·fs_new) + 1` 生成，`D = (N−1)·dt`。只在接近整数时修正浮点舍入误差。在 `t_new[j]` 处线性插值，整数坐标直接取原样本。目标采样率与原始采样率在浮点容差内相等时保留原网格。
- 降采样先做 4 阶 Butterworth 零相位低通，截止 `0.8·(fs_new/2)`，再插值；`[1/8, 8]` 比例限制与 1000 万点上限为第一版风险控制，不是理论限制。

## 许可结论

- REST 与 MSL 仓库中未找到明确的可再分发授权文件，因此**只参考算法行为，不复制代码**。GMTools 的实现按本文描述独立编写，并用 SciPy/NumPy 作为第三方数值参考验证（见 `docs/validation/GMTOOLS_PHASE7_RESULTS.md`）。
- REST GUI 的绘图交互仅作行为参考，未复制 GPL/QCustomPlot 代码；GMTools 继续使用自研的 `AnalysisPlot`。
- 既有依赖：Eigen（MPL-2.0，含少量 BSD 组件）、nlohmann/json（MIT）、libmseed（Apache-2.0）、Qt（LGPL/GPL 双许可，按项目既有方式使用）。重采样与滤波没有新增第三方运行时依赖。

## 第八阶段的契约修正（无新增算法来源）

第八阶段没有引入新的数值算法，只修正了参考实现与项目契约之间的偏差，并补充界面与历史记录：

- **截取**：REST 的截取语义是“时间区间闭区间、首样本为零时刻”。GMTools 现在用 `ceil(t0/dt)`、`floor(t1/dt)` 并带机器精度容差，先校验后转换，避免负数或无符号除法造成的越界；GUI 的“按时间/按样本点”模式与 CLI `--crop-time`/`--crop-samples` 一一对应。
- **滤波参数**：MSL 的 Butterworth 接口以单截止频率（低通/高通）或 `[low, high]`（带通/带阻）表达。GMTools 沿用同一语义并把它们拆成 `cutoff_hz` 与 `low_hz/high_hz` 两组字段，历史与配方记录实际使用的那一组；带通/带阻仍要求两端都进入历史，不再只记录下界。
- **去趋势**：REST 的“去均值”等价于零阶去趋势。GMTools 不再保留独立的 `remove_mean` 类型，统一为 `detrend(order=0)`；旧配方与 `--remove-mean` 只作为迁移入口。
- **历史**：REST/MSL 不定义处理历史的序列化格式。GMTools 的事件序列（`processing`、`calibration`、`scale`、`unit_conversion`、`archive`）与 `provenance.steps` 是本项目自己的契约，`archive` 事件用于“派生结果前归档活动标定”，避免回读时重复标定。
- **绘图**：REST GUI 的 `docs/developer/gui/plotting.md` 与 `channel_plot.cpp` 只作为行为参考（可见区间、极值分桶、状态身份绑定），GMTools 的缓存、图例显隐与双图比较为独立实现，未复制代码。
