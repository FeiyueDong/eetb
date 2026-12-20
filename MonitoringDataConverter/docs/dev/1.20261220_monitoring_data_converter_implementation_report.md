# MonitoringDataConverter 实施记录

- 日期：2026-12-20
- 对应规划：`docs/dev/20261220_monitoring_data_converter_development_plan.md`
- 版本：v0.1.0
- 当前平台：Linux x86_64（Arch Linux），未验证 Windows

## 1. 实际完成内容

### 阶段一：项目建设与单文件转换

- 建立独立子项目 `MonitoringDataConverter`，拥有自己的 `xmake.lua`、README、忽略规则、许可证和测试。
- 集成 Dear ImGui v1.91.9（GLFW + OpenGL3 后端）、GLFW 3.4、ImPlot v0.16、Native File Dialog Extended v1.4.1 和 nlohmann/json 3.12.0。
- 建立统一通道数据模型：保留原始样本与通道顺序，记录方向、采样率、起始时间、文件/生效灵敏度及来源、物理量、时间段连续性和警告；换算结果始终由原始计数重新计算。
- 实现 DAT、TDMS、Modified mSEED 读取：
  - DAT：`!DAM Zip File` 和 `!SIT-4S Zip File` 容器，内嵌 Modified mSEED Steim-2 记录；
  - TDMS：4712/4713、小端、非交错数值/时间戳通道，`SRate`、`Sen`、`N/E/Z/Time` 已知设备规则；
  - Modified mSEED：`wc/wt/ws` 修改版记录，以及真实样本中的标准 v2 固定头（全零序号）+ Modified 扩展记录。
- 实现 CSV/TXT 导出：列顺序、CSV 固定表头、TXT 可选表头与分隔符、相对时间列、精度、单位、默认不覆盖、显式确认覆盖、源文件保护和临时文件提交。
- 实现主界面、信息区和三张垂直时程图：共享横轴、独立纵轴、缩放/平移、重置、Min-Max 显示降采样、基于实际采样的悬停取值、缺失方向占位、时间间断分段绘制。
- 实现通道方向映射、通道选择、灵敏度手动修正与恢复、输出单位切换、六种 EW/NS/UD 顺序。
- 读取、导出和批量转换在单独后台线程执行；主线程只处理 GLFW/ImGui/ImPlot 和原生文件对话框。

### 阶段二：批量转换与配置完善

- 批量转换弹窗：多文件/目录添加（不递归）、去重、多选移除、清空、ImGui 表格状态显示、输出目录、前缀/后缀/顺序编号、单位、顺序、时间列、精度、覆盖选项。
- 批量任务使用核心函数 `plan_batch_items` / `run_batch_job`：
  - 预先检查任务内目标路径冲突并跳过冲突项；
  - 已存在目标默认跳过，覆盖选项开启时才替换；
  - 单文件失败后继续并记录原因；
  - 使用 `std::stop_token` 在当前文件安全结束后停止，其余项标为“未执行”；
  - 批量导出与单文件导出使用同一核心流程。
- 配置持久化到平台配置目录的 `settings.json`，包含界面、路径、读取备用灵敏度和导出默认值；损坏或无效字段安全回退并给出提示。ImGui 布局保存到同一目录的 `imgui.ini`。
- 当前文件手动参数、批量任务参数仅在对应对象生效，只有设置窗口“保存默认值”或退出保存才更新全局配置。

### 阶段三：测试、文档与发布

- `tests/test_core.cpp` 以少量核心检查覆盖：
  - 真实 DAT/TDMS/Modified mSEED 样本读取和数值统计对照；
  - `!SIT-4S` 夹具兼容读取；
  - 单位、灵敏度、缺失灵敏度和备用灵敏度回退；
  - CSV/TXT 内容、顺序、表头、分隔符、时间列、精度、覆盖/源文件保护、非有限数值拒绝；
  - 方向冲突、方向缺失、长度/采样率/起始时间不一致、时间间断、采样率缺失；
  - Min-Max 绘图点数量、极值保留、原始区间恢复、间断不连线与悬停；
  - 720000 × 3 通道导出和绘图点规模检查；
  - 批量成功/失败/跳过、已有输出、任务内重名冲突、取消、覆盖及单批一致性；
  - 配置保存/加载、损坏与无效字段回退；批量命名与安全字符检查。
- 编写 `docs/formats.md`、README、第三方许可见 `licenses/THIRD_PARTY.md` 和 ZIP 打包脚本 `scripts/package.py`。

## 2. 读取器来源与差异

| 格式 | 参考来源 | 本项目差异 |
| --- | --- | --- |
| DAT | REST `rest_data` `formats/sit/sit_dat_reader.cpp`（MIT）；`!SIT-4S Zip File` 夹具 | 额外支持真实样本的 `!DAM Zip File` 头；其余块标记/长度/记录校验与 REST 相同，文件头其余字段不解释 |
| Modified mSEED | REST `formats/mseed/modified_mseed.*`、`steim2.cpp`；GMTools `src/formats/modified_mseed.cpp` | 支持真实样本的标准 v2 固定头全零序号 + Modified 扩展；起始时间按 BTime + 修正计算（与 GMTools 一致）；只支持 Steim-2 |
| TDMS | REST `formats/tdms/tdms_reader.cpp`（MIT） | 增加 `SRate`/`Time` 时间轴处理、N/E/Z 方向映射、参数通道与数据通道划分、时间连续性检查；连续判断按文件时间戳精度设置容差 |

真实样本核对结果详见 `docs/formats.md`。关键数据：

- DAT 样本：3 通道，360,000 点/通道，100 Hz，起始 2026-06-13 16:00:00 UTC，灵敏度 100,000 count/(m/s²)；
- TDMS 样本：3 通道，360,000 点/通道，100 Hz，起始 2026-08-20 03:00:00 UTC，灵敏度 100,000 count/(m/s²)；
- Modified mSEED 样本：3 通道，360,000 点/通道，100 Hz，起始 2026-01-26 06:00:00 UTC（第二份为 07:00），灵敏度 50,000 count/(m/s²)。

测试参考值来自独立 Python 解析脚本（按样本实际结构实现 Steim-2/TDMS 解码和字段定位，不调用本项目代码），并由 GMTools CLI 对 mSEED 样本确认通道数、点数和采样率。测试文件中的首/末样本、求和与极值作为固定参考值。

## 3. 构建与测试结果

- 配置与构建命令（由于沙箱中用户主目录只读，测试时使用项目内 xmake 配置/包目录）：

  ```bash
  XMAKE_CONFIGDIR="$PWD/.xmake" XMAKE_GLOBALDIR="$PWD/.xmake-global" \
    xmake f -m release -y --build_gui=y --build_tests=y
  XMAKE_CONFIGDIR="$PWD/.xmake" XMAKE_GLOBALDIR="$PWD/.xmake-global" \
    xmake build monitoring_data_converter mdc_tests
  XMAKE_CONFIGDIR="$PWD/.xmake" XMAKE_GLOBALDIR="$PWD/.xmake-global" \
    xmake run mdc_tests
  ```

- 工具链：xmake 3.1.3，GCC 16.2.1，C++20。
- `mdc_core` 与 `monitoring_data_converter` 编译、链接成功，无编译警告。
- `mdc_tests`：`PASS: 2294 checks`。
- 720000 × 3 通道 CSV（含时间列）导出耗时约 0.216 秒（核心测试环境，仅作基本性能记录，不是跨平台基准）。
- 打包：`python3 scripts/package.py` 生成 Linux ZIP；Linux 包内附 `ldd` 结果。
- 无窗口界面绘制冒烟测试 `mdc_ui_smoke`：`UI SMOKE PASS`。它只创建 ImGui/ImPlot 上下文并依次绘制空状态主界面、加载真实 DAT 后的主界面与三张时程图、导出弹窗、批量转换弹窗、设置弹窗和错误弹窗，不创建 GLFW 窗口、不渲染到屏幕、不截图，用于验证界面绘制代码的 API 使用和断言。
- GUI 真实窗口启动：后续通过主机 KDE Wayland 的 Xwayland（`DISPLAY=:1`、主机 XAUTHORITY、`__GLX_VENDOR_LIBRARY_NAME=mesa`）成功启动 `xmake run monitoring_data_converter`，窗口持续运行并通过截图确认实际窗口绘制了工具栏、文件信息区、EW/NS/UD 三个占位图区域和状态栏，中文字体显示正常。记录与截图见 `docs/validation/gui_launch_20261220.md` 和 `docs/validation/gui_launch_empty_20261220.png`。
- 尚未验证：鼠标点击、拖放和原生文件对话框，以及加载数据后的实际屏幕视觉/交互；这些需要用户在真实桌面环境人工检查。构建成功、无窗口绘制通过和空状态窗口启动成功不等同于完整界面验收通过。

## 4. 未完成事项与已知限制

- Windows 构建、运行和发布未验证；没有在 Windows 上运行 MSVC 或测试 NFD/中文字体。
- GUI 实际启动、渲染、字体、高 DPI、文件对话框和交互未在当前环境验证。
- 未实现规划中明确不要求的滤波、去趋势、积分、频谱、重采样、自动同步、数据补齐、诊断等功能。
- 未支持标准 miniSEED 2/3 全格式、TDMS 大端/交错/DAQmx/多维/字符串原始通道，以及未知 DAT 容器头。
- 单通道时间间断数据只能导出无时间列的数值；多列导出禁止间断和不一致元数据。
- 批量转换暂不提供逐文件通道映射/选择；需要人工映射或超过 3 个通道且未选择目标通道的文件会标记失败并保留原因。
- 读取默认设置目前只持久化各格式备用灵敏度，尚未持久化各格式的默认方向映射。
- 破解/构造的损坏样本覆盖有限；更多现场格式变体需要在获得样本后验证后再声明支持。

## 5. 下一阶段建议

1. 在带显示器的 Linux 和 Windows 环境进行人工界面检查，重点验证中文字体、路径字符、高 DPI、文件对话框、拖放、悬停和滚动缩放。
2. 收集更多设备文件变体（特别是 DAT 文件头字段、TDMS 属性通道和 Modified mSEED 标准记录）进行格式差异评估，再决定是否扩展支持。
3. 按目标机器实际运行结果补充 Windows 静态依赖配置和 Linux 运行库说明；确认许可与发布产物一并分发。
4. 如后续需要自动化图形检查，再单独引入可控的离屏/Xvfb 或真实桌面测试环境；当前不把核心测试通过等同于界面验收。
