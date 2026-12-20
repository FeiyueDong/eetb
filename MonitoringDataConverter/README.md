# MonitoringDataConverter

EETB 中的轻量级监测数据转换工具，用于读取、查看和转换 REST 项目中已处理的三类监测文件：二进制 DAT、TDMS 和 Modified mSEED。程序使用 C++20、Dear ImGui、ImPlot、GLFW/OpenGL 3 和 xmake 独立构建，不依赖 Qt 或 REST 完整工程环境。

## 功能

- 按文件内容识别格式（不只看扩展名），也允许显式指定输入格式。
- 读取 DAT、TDMS、Modified mSEED 的真实通道信息、采样率、起始时间、灵敏度和物理量维度。
- 三张垂直排列的 EW / NS / UD 时程图：
  - 同步数据共享横轴，各自纵轴独立缩放；
  - 滚轮缩放、拖动平移、恢复完整视图；
  - 可见区间 Min-Max 显示降采样，悬停值始终取自实际采样序列；
  - 缺失方向留空并提示；时间间断按时间段分段绘制，不连线。
- 当前文件参数：通道方向映射、通道选择、灵敏度手动修正、输出单位（`m/s²`、`cm/s²`、`g`）和显示/导出顺序。
- CSV / TXT 导出：通道顺序、表头、TXT 分隔符、相对时间列、数值精度、单位换算、默认不覆盖已有文件以及源文件保护。
- 批量转换：多文件/目录添加（目录不递归）、固定任务列表、前缀/后缀/顺序编号、输出目录、冲突跳过、覆盖选项、进度、安全停止和逐文件结果。
- 默认配置持久化（JSON）和 ImGui 布局文件保存。
- 后台读取、导出和批量转换，界面主线程只处理窗口/ImGui/ImPlot 与文件对话框。

## 目录

```text
MonitoringDataConverter/
├── xmake.lua                独立构建配置
├── src/
│   ├── main.cpp
│   ├── app.cpp / app.hpp    窗口、后台任务和状态
│   ├── core/                数据模型、读取调度、换算/导出校验、批量任务、配置
│   ├── readers/             DAT / TDMS / Modified mSEED 读取
│   ├── writers/             CSV / TXT 安全写出
│   └── ui/                  主界面、时程图、导出/批量/设置弹窗、文件对话框
├── third_party/implot/      ImPlot v0.16（MIT，随仓库保存）
├── tests/test_core.cpp      核心与端到端转换测试
├── scripts/package.py       ZIP 发布打包脚本
├── licenses/                项目引用的第三方许可与声明
├── docs/                    格式说明、开发与验证记录
└── resource/data/           本地测试样本（不随发布包分发）
```

## 构建

要求：

- xmake >= 3.0（开发验证使用 xmake 3.1.3）
- 支持 C++20 的编译器（Linux 验证使用 GCC 16）
- Linux：X11、OpenGL 和 GTK3 开发库（用于原生文件对话框），以及 `pkg-config`、CMake（xmake 构建依赖包时使用）
- Windows：MSVC（运行库统一为 `MD`/`MDd`）

常用命令（在 `MonitoringDataConverter/` 目录执行）：

```bash
xmake f -m release
xmake
xmake run monitoring_data_converter
```

只构建核心库或关闭 GUI：

```bash
xmake f -m release --build_gui=n
xmake build mdc_core
```

构建并运行核心测试：

```bash
xmake f -m release --build_tests=y
xmake build mdc_tests
xmake run mdc_tests

# 可选：无窗口界面绘制冒烟测试（不创建 GLFW 窗口、不截图）
xmake build mdc_ui_smoke
xmake run mdc_ui_smoke
```

> 测试命令需要从项目目录启动，读取 `resource/data/` 下的本地样本。也可以给可执行文件传入项目目录：`mdc_tests /path/to/MonitoringDataConverter`。`mdc_ui_smoke` 只创建 ImGui/ImPlot 上下文并绘制空状态、主界面/三张时程图、导出、批量、设置和错误弹窗，用于捕捉界面代码中的 API 误用/断言；不替代真实桌面窗口和人工视觉检查。

仅当目录权限受限（例如当前用户主目录只读）时，可把 xmake 配置与包缓存放到项目内：

```bash
XMAKE_CONFIGDIR="$PWD/.xmake" XMAKE_GLOBALDIR="$PWD/.xmake-global" xmake f -m release -y
XMAKE_CONFIGDIR="$PWD/.xmake" XMAKE_GLOBALDIR="$PWD/.xmake-global" xmake
```

### 实际采用的依赖版本

| 依赖 | 版本 | 获取方式 | 许可 |
| --- | --- | --- | --- |
| Dear ImGui | v1.91.9 | xmake 包，`glfw=true`、`opengl3=true` | MIT |
| GLFW | 3.4 | xmake 包（X11，Linux） | zlib |
| ImPlot | v0.16 | 随仓库保存于 `third_party/implot/`（xmake-repo 未提供包；固定版本避免与 ImGui 组合失配） | MIT |
| Native File Dialog Extended | v1.4.1 | 本地 xmake 包 `xmake/packages/n/nfd.lua`，CMake 静态构建，Linux 使用 GTK3、X11 | zlib |
| nlohmann/json | 3.12.0 | xmake 包 | MIT |

渲染使用 OpenGL 3：Linux/Windows 请求 3.0 上下文（GLSL 130），macOS 使用 3.2 Core（GLSL 150，仅为保留基本可移植性，未作为验证平台）。只使用一个 ImGui 实例和一套后端，ImPlot 直接与 ImGui 包一起编译。

## 使用说明

1. **打开文件**：点击“打开文件”，或把文件拖放到窗口。默认“自动识别”；也可以在工具栏明确选择 DAT、TDMS 或 Modified mSEED。识别失败不会仅凭扩展名当成成功读取。
2. **文件和通道信息**：上方信息区显示文件名、格式、通道数、采样率、起始时间、样本数、时长和单位，以及每个通道的原始通道名、方向、灵敏度来源和状态。警告在“提示”中列出。
3. **当前文件参数**：
   - 在通道表中勾选需要显示/导出的通道，并设置方向；
   - 可修改灵敏度，单位固定为 `count/(m/s²)`；输入正数后来源显示“手动”，换算始终从原始计数开始，不会在已换算结果上累乘；
   - 可恢复文件原值；文件没有灵敏度时可通过设置中的各格式备用灵敏度提供，或在此手动补充；
   - 输出单位改变时显示和导出同步使用换算后的同一套数值。
4. **时程图**：默认顺序 EW / NS / UD，可在“当前文件参数”中改为其他排列。横轴默认相对时间（秒，首样本为 0），采样率缺失时使用样本索引。可见点数超过约 5000 点时按绘图区像素宽度做 Min-Max 显示降采样，导出仍使用完整原始序列。
5. **导出数据**：只列出实际选中且满足条件的通道；CSV 固定输出一行表头，TXT 表头可选；时间列启用时位于最后一列，使用 `t[i] = i / fs`。目标文件已存在时默认不覆盖，单文件导出会再次确认；任何情况下都不会覆盖源文件。默认数值精度为 17 位有效数字（double 的 `max_digits10`），使用与 locale 无关的英文小数点格式。
6. **批量转换**：
   - 添加多个文件或一个目录（不递归子目录，目录中只加入 `.dat`、`.tdms`、`.mseed`、`.miniseed`），重复路径自动忽略；
   - 目录中的每个文件默认按自动识别格式读取，混合格式也可分别处理；
   - 开始前固定文件列表与转换配置；单个文件失败后继续，原因保留在列表状态提示中；
   - 输出文件名规则为 `前缀 + 原文件名主干 + (_0001 等顺序号，可选) + 后缀 + .csv/.txt`。编号按任务列表顺序生成，不因失败或跳过变化；
   - 任务内输出路径冲突的文件会标为“跳过”，不会因为允许覆盖而互相覆盖；磁盘上已有目标文件默认跳过，勾选覆盖后才会替换；
   - “停止”会让当前文件安全结束，其余文件标为“未执行”，不计入失败；关闭窗口或退出程序时会等待后台任务安全收尾。
7. **设置**：可设置深浅主题、字体缩放、三种格式的备用灵敏度、默认输出格式/表头/分隔符/时间列/单位/顺序/精度以及批量默认覆盖选项。只有点击“保存默认值”才会修改全局默认；当前文件参数和批量任务参数不会自动成为全局默认值。

## 格式与换算规则

详细说明、真实样本核对结果和与 REST/GMTools 的差异见 [docs/formats.md](docs/formats.md)。简要规则：

- **Modified mSEED**：支持 `wc`/`wt`/`ws` 修改版固定头，以及本项目真实样本中使用的“标准 v2 固定头（序号可为零）+ 8 字节 Modified 扩展”的记录；波形编码仅支持 Steim-2（编码 11）。通道方向由已验证通道代码 `EIN`→NS、`EIE`→EW、`EIZ`→UD 确定；文件物理量维度为加速度时按 `count/(m/s²) = 扩展灵敏度原始值 / 100` 换算。
- **DAT**：支持 `!DAM Zip File`（本项目真实样本验证）和 REST 已有的 `!SIT-4S Zip File` 容器头，512 字节文件头之后为若干块，每块 8 字节前缀 + 长度 + 若干“4 字节标记 1 + 内嵌 Modified mSEED 记录”。容器头中的其他字段不参与数据语义解释。
- **TDMS**：支持版本 4712/4713、小端、非交错、非 DAQmx、一维数值/时间戳原始通道。已知设备文件中 `/'Parmt'/'SRate'` 为采样率，`/'Parmt'/'Sen'` 为“灵敏度 × 100”（即 `count/(m/s²) = Sen / 100`），`/'Data'/'N'`、`/'Data'/'E'`、`/'Data'/'Z'` 为计数通道，`/'Data'/'Time'` 为起始时间和时间连续性来源；`Time` 不参与数据通道列表。TDMS 数值通道按加速度计数处理。
- 文件有效灵敏度优先于格式备用值；仍缺失时允许显示计数并使用样本索引/相对时间，但阻止物理量导出并提示补充。
- 多列导出要求所选通道采样率一致、样本数一致、起始时间一致且不存在时间间断；不自动重采样、截断、拼接或补零。单通道存在时间间断时仅允许不启用时间列的数值导出。非有限数值直接报错，不静默变为零。
- 每个写入先写同目录临时文件，成功后再提交目标；失败时清理临时文件。

## 默认值

| 内容 | 默认值 |
| --- | --- |
| 输入格式 | 自动识别（可指定 DAT / TDMS / Modified mSEED） |
| 通道顺序 | EW / NS / UD |
| 输出格式 | CSV |
| CSV 表头 | 固定一行，必选 |
| TXT 表头 / 分隔符 | 关闭 / 制表符 |
| 时间列 | 关闭；启用时为最后一列，相对时间（秒） |
| 加速度单位 | `m/s²`（可选 `cm/s²`、`g`，`g` 使用 9.80665 m/s²） |
| 数值精度 | 17 位有效数字（`max_digits10`） |
| 文件命名 | 保留原文件名主干，替换扩展名 |
| 已有输出 | 批量默认跳过；单文件可确认覆盖 |
| 目录扫描 | 不递归 |
| 界面 | 中文优先、浅色主题 |

配置文件位置：

- Windows：`%LOCALAPPDATA%/EETB/MonitoringDataConverter/settings.json`
- Linux：`$XDG_CONFIG_HOME/eetb/MonitoringDataConverter/settings.json`，未设置时使用 `~/.config/eetb/MonitoringDataConverter/settings.json`

ImGui 布局文件 `imgui.ini` 保存在同一目录。配置文件缺失时使用默认值；损坏或字段无效时安全回退并提示。

## 测试与验证状态

- `mdc_tests` 当前通过 **2294** 项检查，覆盖真实样本读取（DAT、TDMS、两个 Modified mSEED 文件、两个 TDMS 文件）、数值/统计对照、换算、单位、通道映射、导出格式、异常约束、Min-Max 绘图点、720000 × 3 通道 CSV 导出以及批量成功/失败/跳过/任务内冲突/取消/覆盖场景。
- 详细记录见 [docs/dev/20261220_monitoring_data_converter_implementation_report.md](docs/dev/20261220_monitoring_data_converter_implementation_report.md)。
- 当前构建、核心测试和无窗口界面绘制冒烟测试在 Linux x86_64 上完成；已通过主机 Xwayland 实际启动 GUI 窗口并抓取初始界面截图，确认工具栏、信息区、三个方向占位区和状态栏正常绘制（见 [docs/validation/gui_launch_20261220.md](docs/validation/gui_launch_20261220.md)）。
- 当前工具环境默认没有 `DISPLAY`，直接执行会报 X11 缺显示；需在带主机显示环境变量的终端运行（本机验证命令见上述验证记录）。**加载数据后的实际界面交互、原生文件对话框和人工视觉检查尚未完成**，最终交互效果仍需要用户实际使用确认。
- Windows 构建与运行尚未验证，不宣称已通过。

## 已知限制

- 不提供标准 miniSEED 2/3 的完整支持；仅支持上述已知修改版结构。
- TDMS 不支持交错、大端、DAQmx、多维数组、可变长度/字符串原始通道；这些情况会给出明确错误或跳过说明。
- 不提供滤波、去趋势、积分、频谱、重采样、自动时间同步、补齐、伪插值或数据诊断。
- 批量转换不支持自定义命名表达式；输入格式和参数在批量任务中统一配置，不支持逐文件单独设置。
- 批量转换暂不提供逐文件的通道映射/选择界面；方向无法自动确定、方向冲突或解析到超过 3 个通道且需要人工选择的文件会在批量结果中标为失败并保留原因，可先在单文件界面处理。
- 读取默认设置目前只持久化各格式的备用灵敏度；当前文件的方向映射、灵敏度等手动修改不会自动保存为后续文件的默认值。
- 单通道时间间断数据可以只导出数值，但不能生成可靠的时间列；多列导出禁止任何时间间断/元数据不一致。
- 时间列使用相对时间，不输出绝对时间戳。

## 第三方代码与许可

- 读取器实现参考 REST 数据模块（MIT，Copyright (c) 2026 Sisyphus），许可文本见 [licenses/REST-data-MIT.txt](licenses/REST-data-MIT.txt)；Modified mSEED/Steim-2 解码也参考了本仓库 GMTools 的对应实现。
- ImPlot v0.16 许可见 [third_party/implot/LICENSE.txt](third_party/implot/LICENSE.txt)。
- ImGui (MIT)、GLFW (zlib)、Native File Dialog Extended (zlib)、nlohmann/json (MIT) 的版本和来源见 [licenses/THIRD_PARTY.md](licenses/THIRD_PARTY.md)。

## 发布打包

确认已构建 Release 可执行文件后运行：

```bash
python3 scripts/package.py
```

脚本生成 `dist/MonitoringDataConverter-v0.1.0-<平台>-<架构>.zip`，包含可执行文件、README、格式说明和许可文件；Linux 上会附加 `RUNTIME_DEPENDENCIES.txt`（`ldd` 结果），便于核对系统图形库/GTK 依赖。脚本不负责在没有图形环境的机器上替用户安装系统依赖。
