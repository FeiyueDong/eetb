# EETB — 地震工程工具集

**EETB**（Earthquake Engineering Toolbox，暂定释义）是一个面向地震工程与地震学数据处理的工具集。它把地震动记录、监测数据等常见处理任务集中到同一仓库，以独立工具的形式提供命令行和图形界面。

EETB 不追求把功能都塞进一个大型综合应用：每个工具独立构建、运行、验证和发布，项目整体共享领域原则、格式与单位约定以及统一的文档入口。当前仓库包含两个工具。各工具的功能细节、依赖版本和验收状态以各项目自己的 README 与文档为准，本页只保留总体介绍和稳定入口。

## 当前工具

| 工具 | 定位 | 主要能力 | 使用方式 |
| --- | --- | --- | --- |
| [GMTools](GMTools/README.md) | 地震动记录工具（Ground Motion Tools） | 读取、检查并逐通道转换地震动记录；支持文本、PEER、SAC、miniSEED 等格式的读取或写出；提供转换预设、批量转换、数据分析（统计、强度指标、频谱、反应谱）和信号处理；各格式支持程度与实验性状态不同 | 命令行 + Qt 6 GUI |
| [MonitoringDataConverter](MonitoringDataConverter/README.md) | 轻量级监测数据转换工具 | 读取 DAT、TDMS 和 Modified mSEED；按 EW / NS / UD 查看时程并检查采样信息与通道；完成灵敏度、物理量和输出单位处理；导出 CSV / TXT；支持批量和默认配置 | Dear ImGui GUI |

两个工具都面向“读取—核查—转换—写出”的实际工作流，但覆盖的数据来源和侧重点不同。GMTools 关注多来源地震动记录的互操作、分析与处理，MonitoringDataConverter 关注 REST 相关监测数据的快速查看和导出。后者不依赖 REST 完整工程环境，也不依赖 Qt。

当前仅列出仓库中已有的工具。新增工具会继续登记在本节，并链接到各自的使用说明。

## 共同约定

以下约定概括自 [EETB 项目介绍与基本原则](GMTools/docs/0.PROJECT_PRINCIPLES.md)。它们来自项目初期的设计和 GMTools 的实践，作为现有工具与后续扩展的共同基线：

- **工具独立，约定共享。** 每个子项目拥有自己的构建配置、界面、测试和文档；EETB 不要求所有工具链接成一个可执行文件。跨工具复用应通过明确、可维护的接口或文档约定完成，避免隐式依赖另一个工具的构建产物。
- **以文件为读取边界，以通道为数据单元。** 一个输入文件可包含多条独立通道，不在读取阶段擅自进行跨文件分量组装、合并或补齐。输出组织方式由工具和目标格式决定：GMTools 默认逐通道导出，MonitoringDataConverter 可将所选通道写为一张表格。
- **不猜测物理含义。** 未知单位、采样间隔、方向或标定系数应明确提示并允许用户确认；不把 counts 当作已知加速度，不静默滤波、去趋势、积分、拼接、补零或换算。
- **可核查、可复现。** 转换结果、处理步骤和分析参数应留下必要的诊断、元数据或记录；默认不覆盖已有输出，更不覆盖源文件。重要行为通过测试和真实样本验证。
- **先完成可靠闭环，再逐步扩展。** 先保证“读取 → 校验 → 转换/处理 → 写出 → 回读验证”的正确性，再增加格式、分析方法和界面能力。

## 快速开始

两个工具均使用 C++20 和 xmake 3.0 或更新版本独立构建，当前没有统一的根构建入口。依赖并不相同：GMTools 的完整构建还需要 Qt 6.2+ 等依赖；MonitoringDataConverter 基于 Dear ImGui、ImPlot 和 GLFW，Linux 下还需要 X11、OpenGL 和 GTK3 开发库。完整的依赖安装、平台差异和测试命令见各项目 README。

### GMTools

在 `GMTools/` 目录中执行：

```sh
cd GMTools
xmake f -m release
xmake build -j 4

# 查看当前构建支持的格式
xmake run gmtools formats

# 启动图形界面
xmake run gmtools_gui
```

只构建命令行、指定 Qt SDK 或调整 miniSEED 支持的方式见 [GMTools README](GMTools/README.md)。

### MonitoringDataConverter

在 `MonitoringDataConverter/` 目录中执行：

```sh
cd MonitoringDataConverter
xmake f -m release
xmake
xmake run monitoring_data_converter
```

核心测试、无窗口界面冒烟测试、打包方式及平台要求见 [MonitoringDataConverter README](MonitoringDataConverter/README.md)。

## 仓库结构

```text
eetb/
├── README.md                    # 项目总览与工具索引
├── GMTools/                     # 地震动记录工具（CLI + Qt GUI）
│   ├── src/                     # core / formats / analysis / processing / cli / gui
│   ├── docs/                    # 项目原则、开发与验收记录、算法来源
│   ├── example/                 # 示例波形、文本配置与转换预设
│   ├── scripts/                 # 格式核验脚本
│   └── xmake.lua
└── MonitoringDataConverter/     # 监测数据转换工具（ImGui GUI）
    ├── src/                     # core / readers / writers / ui
    ├── tests/                   # 核心测试与界面冒烟测试
    ├── docs/                    # 格式说明、开发与验证记录
    ├── licenses/                # 第三方许可与声明
    └── xmake.lua
```

各工具目录自包含，根目录只作为项目容器。新增工具会增加新的顶层目录，而不会改变现有工具的独立构建方式。

## 扩展约定

项目会持续增加新工具和新功能。为减少文档与实现脱节，扩展时遵循下面的分工。

### 新增工具

1. 在仓库根目录建立独立的工具目录，自带 `README.md`、构建配置、源码、测试和必要的文档、许可文件。
2. 工具能够单独构建和运行；如复用其他工具的核心代码，应抽出明确的库或接口并记录依赖关系，不直接引用另一个工具的私有实现或运行目录。
3. 工具 README 至少说明定位与边界、主要功能、支持格式及限制、构建和测试方法、使用方式、验证状态以及第三方代码与数据来源。
4. 在根 README 的[当前工具](#当前工具)中登记该工具，链接其 README；详细功能、依赖版本和测试结果继续由子项目维护。
5. 测试样本、示例数据和发布包应记录来源与再分发条件，不把未经确认授权的数据当作可自由分发的资源。

可采用如下目录骨架：

```text
<ToolName>/
├── README.md
├── xmake.lua
├── src/
├── tests/
├── docs/
└── licenses/        # 使用第三方代码时
```

### 为已有工具新增功能

- 在对应工具的 README 中补充用户可见的行为、限制和必要命令；设计取舍、验证过程与样本记录放入该工具的 `docs/`。
- 保持核心逻辑与界面/命令行的分离，让 CLI 和 GUI 复用同一套解析、校验、转换或处理代码。
- 为新功能增加正常路径、边界情况和异常输入的验证；涉及新格式时，优先使用真实样本和可回读的闭环验证。
- 只有工具清单、项目定位、共同约定或总体构建入口发生变化时，才需要修改根 README。版本号、依赖版本、支持格式矩阵和各阶段验收结果留在子项目中，避免总览随开发频繁失真。

## 文档导航

| 文档 | 内容 |
| --- | --- |
| [EETB 项目介绍与基本原则](GMTools/docs/0.PROJECT_PRINCIPLES.md) | 项目定位、范围边界、数据模型与长期设计原则 |
| [GMTools README](GMTools/README.md) | 构建、格式支持、CLI、GUI、批量转换、数据分析与信号处理 |
| [GMTools 分析与处理算法来源](GMTools/docs/analysis_sources.md) · [处理算法来源](GMTools/docs/processing_sources.md) | 算法参考、实现来源与许可说明 |
| [GMTools 开发与验收记录](GMTools/docs/) | 各阶段开发范围、验证结果、样本来源和已知限制 |
| [MonitoringDataConverter README](MonitoringDataConverter/README.md) | 功能、构建、使用、默认值、测试状态与已知限制 |
| [MonitoringDataConverter 格式与换算规则](MonitoringDataConverter/docs/formats.md) | DAT、TDMS、Modified mSEED 的读取细节及单位换算规则 |
| [MonitoringDataConverter 开发与验证记录](MonitoringDataConverter/docs/) | 开发计划、实施报告和界面验证记录 |
| [第三方组件与许可（MonitoringDataConverter）](MonitoringDataConverter/licenses/THIRD_PARTY.md) · [REST 数据模块许可](GMTools/licenses/REST-data-MIT.txt) | 第三方组件版本、用途和许可声明 |

## 当前状态与许可

两个工具都仍在持续开发和验证中，功能范围和默认行为可能随实际样本与反馈调整。目前的验证以 Linux 为主，Windows 构建和桌面交互仍有未完成验收的部分；GMTools 中 SAC、标准 miniSEED、K-NET ASCII 等格式被标为实验性，使用前请查阅各自 README 的支持范围和限制。

GMTools 的部分示例数据来源和再分发授权尚待提供方确认；MonitoringDataConverter 的本地测试样本不随发布包分发。对外分发示例或发布包前，应核对各项目 README 中的数据来源说明与 `licenses/` 目录中的第三方许可。

本仓库根目录目前没有统一的 `LICENSE` 文件；已有的许可说明主要针对所引用的第三方代码和数据模块，不等同于项目整体的授权声明。需要使用或再分发本项目代码时，请先与项目维护者确认适用范围。
