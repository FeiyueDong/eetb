# GMTools

GMTools 是免费、开源、轻量的**地震动处理与分析工具**（Ground Motion Processing and Analysis Tool）。它读取地震动记录为独立通道，检查样本、采样间隔、单位和诊断，并支持信号处理、综合分析、格式转换及批量转换。当前仓库包含共享内部库 `gmtools_core`、命令行 `gmtools`、过渡期保留的 Qt 6 GUI `gmtools_gui`，以及正在重构的 Dear ImGui / ImPlot GUI `gmtools_imgui`；各界面与命令行共用同一套解析、校验、换算和导出代码。

> **重构状态（2026-12-21）**：新 ImGui GUI 已完成前三个阶段（G01–G05）：在文件导入/统一工作空间/通道编辑、信号处理配方与自动/手动后台计算、原始/处理后/对比时程、波形与分析结果导出、频谱/弹性反应谱/地震动参数的基础上，第三阶段加入独立批量转换窗口、转换预设管理（批量完整应用、当前记录完整应用、全局导出仅应用输出配置）、当前时程/频谱/反应谱图 PNG 导出、中英文/跟随系统语言与浅/深色/跟随系统主题、最大化恢复尺寸及目录/导出偏好；同时修复了分析队列 Pending、取消后结果发布、时程布局选择、公共 XY 性能与大型分析结果后台导出等遗留问题。旧 Qt GUI 与 CLI 继续保留供 G06 实测等价验收，本轮未删除旧界面。阶段范围见[重构总体计划](docs/dev/stage_2/0.20261220_gmtools_reconstruction_overall_plan.md)、[第一阶段开发文档](docs/dev/stage_2/1.20261220_gmtools_reconstruction_stage_1.md)、[第二阶段开发文档](docs/dev/stage_2/2.20261220_gmtools_reconstruction_stage_2.md)与[第三阶段开发文档](docs/dev/stage_2/4.20261221_gmtools_reconstruction_stage_3.md)；实施与验证记录见[第一阶段实施报告](docs/dev/stage_2/1.20261220_gmtools_reconstruction_stage_1_report.md)、[第二阶段实施报告](docs/dev/stage_2/3.20261220_gmtools_reconstruction_stage_2_report.md)与[第三阶段实施报告](docs/dev/stage_2/5.20261221_gmtools_reconstruction_stage_3_report.md)。

## 构建

需要支持 C++20 的编译器和 xmake 3.0 或更新版本。nlohmann/json 3.10 或更新的 3.x 版本由 xmake 查找或安装。频谱与反应谱使用 Eigen 3.3 或更新的 3.x 版本（xmake 以系统包查找，需可被 pkg-config 或 include 路径发现）。构建旧 Qt GUI 还需要已安装的 Qt 6.2 或更新的 6.x SDK，包含 Widgets 和 Concurrent 模块；构建新版 ImGui GUI **不需要 Qt**，但需要可用的 OpenGL 图形环境（Linux 下 NFD 的静态包使用 GTK3 后端，需能链接 GTK3 开发库）。

默认配置（`--build_gui=y --build_imgui=n`）仍包含 CLI、旧 Qt GUI 和标准 miniSEED，不破坏既有使用方式。安装匹配的 Qt SDK 后，在 `GMTools/` 目录执行：

```sh
xmake f -m release
xmake build -j 4
```

构建新版 ImGui GUI（不查找 Qt/Qt Linguist，只构建 CLI 与 `gmtools_imgui`）：

```sh
xmake f -m release --build_gui=n --build_imgui=y
xmake build -j 4
xmake run gmtools_imgui
```

新版目标使用固定版本的 Dear ImGui 1.91.9（GLFW + OpenGL3 后端）、GLFW 3.4 和 Native File Dialog Extended 1.4.1，由 xmake 获取或本地包定义提供；ImPlot 0.16 以源码形式保存在 [`third_party/implot/`](third_party/implot/)。构建会联网获取缺失的 xmake 包，可像 miniSEED 一样预先准备本地包缓存。依赖与许可记录见 [`licenses/THIRD_PARTY.md`](licenses/THIRD_PARTY.md)。

图表 PNG 导出使用仓库内实现的最小 PNG 编码器（RGBA8、stored DEFLATE、无 zlib/stb 等新增依赖），不增加平台库或许可证；输出为合法但未压缩的 PNG，文件体积可能大于常见压缩工具生成的图片。

未检测到系统 libmseed 时，xmake 会按固定版本 `v3.5.3` 从 EarthScope 官方仓库下载源码，在项目的包缓存中静态构建，不需要 sudo 安装系统库，也不要求手工准备 SDK。首次构建会联网并校验下载文件的 SHA-256；之后复用包缓存。

目标组织为：`gmtools_core`（共享内部静态库，不作为公共 SDK 安装）、`gmtools`（CLI）、`gmtools_gui`（旧 Qt GUI，`--build_gui` 控制）、`gmtools_imgui`（新版 ImGui GUI，`--build_imgui` 控制）和可选的 `gmtools_imgui_tests`（非视觉逻辑测试，`--build_tests` 控制）。产物位于 `build/<平台>/<架构>/<模式>/`，例如 Linux Release 的 `build/linux/x86_64/release/`。使用 `xmake run gmtools ...`、`xmake run gmtools_gui` 或 `xmake run gmtools_imgui` 可以免去手动拼接路径；这些目标的运行目录为 `GMTools/`，以下样例中的相对输入与输出路径均以此为基准。

常用配置：

```sh
# 精简构建：只构建 CLI，不查找 Qt，也不包含标准 miniSEED
xmake f -m release --build_gui=n --build_imgui=n --enable_mseed=n
xmake build -j 4

# 使用指定的 Qt SDK，并保留精简的 miniSEED 配置
xmake f -m release --build_gui=y --enable_mseed=n --qt=/path/to/Qt/6.x/gcc_64
xmake build -j 4

# 新版 ImGui GUI（禁用 Qt）并同时构建非视觉逻辑测试
xmake f -m release --build_gui=n --build_imgui=y --build_tests=y
xmake build -j 4
xmake run gmtools_imgui_tests

# 使用与当前编译器、架构及运行库匹配的 libmseed 安装目录（优先于系统包与源码构建）
xmake f -m release --mseed_sdk=/path/to/libmseed
xmake build -j 4

# 安装应用到指定目录；gmtools_core 不作为公共 SDK 安装
xmake install -o /path/to/install
```

`--build_gui` 和 `--enable_mseed` 默认都是 `y`，`--build_imgui` 和 `--build_tests` 默认都是 `n`；xmake 会记住上次配置，切换时应显式设置开关（旧的 `build/` 配置缓存可能仍写着 `--enable_mseed=n`，此时用 `xmake f -c` 重新配置）。构建 `gmtools_imgui` 时不会解析 Qt SDK 或触发 Qt Linguist/部署规则。Debug 使用 `-m debug`。Windows/MSVC 的 Qt 路径应指向对应的 MSVC SDK；MinGW 使用 `xmake f -p mingw --mingw=/path/to/mingw --qt=/path/to/Qt/mingw_64`，不要混用两套编译器的依赖。MSVC 各目标统一使用 MD/MDd 运行库，CLI 保留 Unicode 入口。

miniSEED 适配器需要 libmseed 3.5.3 或更新的 3.x 版本（`< 4.0.0`）。依赖解析顺序为：显式 `--mseed_sdk`（最高优先级，路径下必须有 `include/libmseed.h` 和 `lib/` 或 `lib64/` 中的库；无效时直接报错，不会悄悄改用其他副本）→ 系统 `mseed.pc`（可用 `PKG_CONFIG_PATH` 指定）→ xmake 包缓存中的 v3.5.3 → 下载并静态构建固定版本源码。锁定版本 `v3.5.3`（commit `2d34a80a2edd8ea8c1adc3169726fb6f8e0c2578`，源码包 SHA-256 `1173bf3bcdb16a94b3d360d46ab4b3b7f2e22733a894babd625e9671d7cd9278`），不跟踪 `main`，也不自动升级。离线环境可预先准备源码包缓存或通过 `--mseed_sdk` 指定本地 SDK。关闭 miniSEED（`--enable_mseed=n`）时不查找该依赖，但标准 miniSEED 的 Reader/Writer 会显示为不可用并给出说明。分发包含 libmseed 的程序时需附带依赖的 Apache 2.0 许可及适用声明。[EarthScope libmseed](https://github.com/EarthScope/libmseed/tree/v3.5.3)

GUI 的翻译源文件为 [`translations/gmtools_zh_CN.ts`](translations/gmtools_zh_CN.ts)。构建 GUI 时需要 Qt Linguist 的 `lrelease`；xmake 会把它生成到产物的 `translations/` 目录，找不到工具时 GUI 构建报错，CLI 构建不受影响。修改界面文字后用 `lupdate src -ts translations/gmtools_zh_CN.ts` 更新源文件，再由构建完成编译。

以上 Qt 翻译与 `lrelease` 规则只属于旧 `gmtools_gui` 目标。新版 `gmtools_imgui` 不依赖 Qt 翻译工具，使用内置的中文源字符串与英文资源表实现界面语言切换（中文/English/跟随系统），并支持浅色/深色/跟随系统主题；这些偏好由设置窗口即时应用。旧 Qt 的 QSettings/翻译文件保持原状，不自动迁移或改写。新版会优先查找系统中文字体（Linux 的 Noto Sans CJK / 文泉驿、Windows 的微软雅黑/黑体等）；找不到字体时会在设置窗口与启动状态中提示。切换语言不会改变用户文件名、通道名、核心诊断原文、格式标识或数据语义。

当前构建入口为 [`xmake.lua`](xmake.lua)，不再维护 CMake 配置；`docs/validation/` 和架构整理记录中的旧命令属于对应版本的历史证据。旧 `build/` 下的 CMake 产物不会自动删除。

## 格式与限制

| 格式 | 读取 | 写出 | 说明 |
|---|---|---|---|
| TXT / DAT | 是 | 是 | UTF-8/ASCII 数值文本。通用表头可通过指定首数据行跳过，多个数值一行且布局不清楚时需明确布局。 |
| CSV / TSV | 是 | 是 | 默认按列分通道，可带简单列名。默认写一列幅值和一个列名。可选经过时间列、元信息表头和有效数字。 |
| PEER NGA AT2 | 是 | 是 | 识别常见加速度头段及 `NPTS`、`DT`。Helena 样本已通过 AT2↔CSV 回读。写出以 g 保存。样式参见 [PEER 报告附录](https://peer.berkeley.edu/sites/default/files/publications/2017_09_stewart_9.10.18.pdf)。 |
| PEER VT2 / DT2 | 是 | 是 | 按头段识别速度、位移，分别导出为 cm/s、cm。已用 Tabas 速度实录和 Northridge 位移实录逐点核对。 |
| Modified miniSEED | 实验性 | — | 专用 wc/wt/ws 包头和 Steim-2 读取，可选择原始 counts 或文件灵敏度标定。武汉 wc 实录已核验，wt/ws 设备实录待验收。两种构建配置均包含此 Reader。 |
| NIED K-NET / KiK-net ASCII | 实验性 | — | 单文件单分量，通过头段辨认格式，按 Scale Factor 把有符号整数 counts 标定为 cm/s²。正式样本验收待完成。[NIED ASCII 格式](https://www.kyoshin.bosai.go.jp/en/knetascii/) |
| SAC Binary | 实验性 | 实验性 | 读取两种字节序的 v6/v7 等间隔 ITIME 记录。输出为小端 v6/v7，默认 v7 含双精度 footer，两者的波形均为 float32。[SAC Binary 规范](https://ds.iris.edu/files/sac-manual/manual/file_format.html) |
| miniSEED 2 / 3 | 实验性（默认构建包含） | 实验性（默认构建包含） | v2/v3 共用读取入口，当前允许 INT16、INT32、FLOAT32、FLOAT64、Steim-1、Steim-2 波形编码。可写 FLOAT64（默认）、FLOAT32、INT32 或 Steim-2，`mseed` 写 v3，`mseed2` 写受标识和时间表示约束的 v2。[EarthScope libmseed](https://github.com/EarthScope/libmseed/tree/v3.5.3) |

第三阶段核验了台湾台站小端 SAC v6 原件、小端 v6/v7 写出和独立生成的大端 v6 输入。标准 miniSEED 核验了花莲 v2 FLOAT32 实录、libmseed 的六种 v2 编码参考文件，以及 v2/v3 各四种输出编码。[分项验收记录](docs/validation/GMTOOLS_PHASE3_RESULTS.md)

时间列以秒为单位，需要指定列号。解析会核查单调性和整条时间轴的等间隔性。只有一个样本时，时间列只能给出相对起点。通用文本支持 Fortran `D/d` 指数。复杂引号 CSV、GBK 与固定宽度字段超出当前解析范围。

PEER 头段缺少 NPTS 或与实际数量冲突时给出警告并保留实际样本。缺少或非法的 DT 会阻止 AT2 解析，可切换到通用文本并指定数据起始行来解释该文件。SAC 读取默认只从 IDEP 取得物理量。确认数据遵循 SAC 纳米制时，可用 `--sac-input-units standard` 解释单位。能同时表示时，SAC 导出保留相对起点 B 和绝对首样本时间。`SCALE` 作为元数据保存，样本读入时保持原值。

miniSEED 以文件中的记录顺序处理。同一源标识在时间间隔、重叠、乱序或采样参数变化时拆成独立 Trace。仅在编码时间精度和采样间隔都允许时合并相邻片段，接受非零时间残差时会报告。样本值维持输入的数值，单位缺失时保留未知。输出需要已知绝对起始时刻、采样间隔和符合对应版本要求的 FDSN 源标识。对于带台网、台站和三字符分量的 SAC，也可以从这些字段组成标识。miniSEED 2 写出还会核查编码后的采样间隔和时间戳。花莲样本的两字符通道标签超出当前 v2 Writer 的源标识约束，可导出 v3。

K-NET ASCII 读取从 `Memo.` 后按行展开 count，以头段 `Sampling Freq(Hz)` 确定 dt。首样本为 JST 触发时刻 `Record Time` 减 15 秒并转换为 UTC。通道编号、原始方向与仪器系数记入元数据。CSV 默认保持标定后的 cm/s²，AT2 再换算为 g。显式 `--numeric-factor` 在仪器标定后单独应用。冲突的输入单位或采样设置在标准模式下报错。

## CLI

```sh
# 查看当前构建提供的格式及读写能力
xmake run gmtools formats

# 查看 AT2 的采样信息、单位、通道和诊断
xmake run gmtools info record.at2

# 从时间 + 两个通道的 CSV 分别导出两个文件
xmake run gmtools convert record.csv --time-column 1 --data-columns 2,3 \
  --to csv -o out/

# 将第 5 行起的多列连续样本解释为一条加速度记录
xmake run gmtools convert record.txt --format text --first-line 5 --layout sequential \
  --dt 0.01 --input-unit cm/s2 --to at2 -o out/

# Trinidad 样本的头段注明时间列使用秒、加速度列使用 g
xmake run gmtools convert example/Trinidad.dat --first-line 6 --layout columnar \
  --time-column 1 --input-unit g --to csv -o out/

# 复用 Trinidad 的文本解释参数
xmake run gmtools info example/Trinidad.dat --profile example/trinidad.profile.json

# 将单路 NIED ASCII 波形按头段标定后写为 AT2
xmake run gmtools convert /path/to/station.NS --format knet-ascii --to at2 -o out/

# 显式指定输出单位，选择第二条通道
xmake run gmtools convert channels.csv --channel 2 --input-unit g --output-unit m/s2 \
  --to txt -o selected.txt

# 时域统计以 JSON 输出到标准输出
xmake run gmtools analyze record.at2 --type stats

# 工程强度指标，使用“梯形积分并线性去趋势”
xmake run gmtools analyze record.at2 --type intensity --integration trapezoid-detrend

# 单边幅值谱与 Welch 功率谱密度写入 CSV
xmake run gmtools analyze record.at2 --type amplitude -o out/amplitude.csv
xmake run gmtools analyze record.at2 --type psd --segment-length 2048 --overlap 0.5 \
  -o out/psd.csv

# 5% 阻尼反应谱，周期 0–5 s，步长 0.02 s
xmake run gmtools analyze record.at2 --channel 1 --type response --damping 0.05 \
  --period-min 0 --period-max 5 --period-step 0.02 -o out/response.csv

# 截取 0.5–10 s，去均值，0.1–20 Hz 带通零相位滤波，再重采样到 50 Hz
xmake run gmtools process record.at2 --crop-time 0.5:10.5 --detrend 0 \
  --filter-mode bandpass --filter-low 0.1 --filter-high 20 --resample 50 \
  --to csv -o out/processed.csv

# 加速度积分到速度，再线性去趋势并再次积分到位移（REST 式的位移估计）
xmake run gmtools process record.at2 --integrate --detrend 1 --integrate --detrend 1 \
  --to txt -o out/displacement.txt

# 保存步骤为配方，之后用配方重现同一处理（输出逐字节一致）
xmake run gmtools process record.at2 --detrend 0 --filter-mode lowpass --filter-cutoff 15 \
  --save-recipe out/lowpass.json --to csv -o out/filtered.csv
xmake run gmtools process record.at2 --recipe out/lowpass.json --to csv -o out/again.csv

# 不写文件，只输出处理结果的 JSON 摘要
xmake run gmtools process record.at2 --crop-samples 1:5000

# 同时写出执行报告与每个输出波形旁边的处理历史侧车文件
xmake run gmtools process record.at2 --crop-time 0:20 --to csv -o out/trimmed.csv \
  --processing-report out/report.json --history-sidecar
```

行号、列号和通道编号都从 1 开始。首末行均包含在数据范围内。`--dt` 和 `--fs` 互斥。`--input-unit` 解释或覆盖输入单位，保留现有样本值。`--output-unit` 在同一物理量内换算，重力加速度采用 `1 g = 9.80665 m/s² = 980.665 cm/s²`。已知单位、采样间隔或物理量被覆盖时可以在诊断及来源字段中查看相应记录。`--numeric-factor` 明确指定样本缩放，与解释输入单位及导出单位换算分别处理。

默认导出全部通道，文件名使用输入文件名和安全的通道名称或序号。`-o` 指定目录，单通道时也可指定与目标格式匹配的完整文件名。使用 `--overwrite` 才会允许替换已有输出。程序先核对目标路径，再暂存所有编码结果。若发布阶段发生文件系统错误，命令返回非零并列出已写出的文件，可据此处理部分发布。

## 单位、标定与通道标识

| 物理量 | 可用物理单位 |
|---|---|
| 加速度 | g、m/s²、cm/s²（Gal）、nm/s² |
| 速度 | m/s、cm/s、mm/s、nm/s |
| 位移 | m、cm、mm、nm |

命令可用 `cm/s2`、`nm/s/s` 等 ASCII 拼法。单位换算要求已知且同量纲。输入 `counts` 表示数字计数，`unknown` 表示解释待补。标准 miniSEED 的整数编码本身不确定物理单位。对已知计数，指定物理单位或调幅系数都不能代替仪器标定。

Modified miniSEED 默认输出原始计数。`--calibration source` 使用扩展低 30 位的灵敏度，按 `counts × 100 / sensitivity` 得到对应 SI 单位；无量纲辅助通道保留 counts 并提示。零灵敏度阻止文件标定。已知 counts 可用 `--calibration manual --calibration-factor 0.025 --calibration-unit cm/s2` 手动标定。普通数值文本需要先用 `--input-unit counts` 确认输入。对所有格式，`--numeric-factor` 都在本次解析的标定之后执行一次，再按需换算输出单位。K-NET 固定应用文件 Scale Factor。

Modified Reader 以片段首样本和累计点数预测下一包起点。头段条件一致、起点偏差在 `min(100 µs, dt/16)` 内时合并，所有样本保持原顺序。每个片段的绝对偏差按最近整数纳秒记录，半纳秒向上取整。首次达到 1 ns 时提示通道及包序号，随后只更新 `modified.max_start_residual_ns`。完全连续或舍入为零时省略该字段。超容差或时间未知时另起片段。

`--start-time` 接受带 `Z` 的 UTC 时间，可精确到纳秒。`--relative-start` 为独立的秒数。完整 `--source-id` 和分项 `--network --station --location --channel-code` 二选一；已知空位置可写为 `--location ''`，恢复未知位置可用 `--clear-location`。多通道文件修改标识时要指定 `--channel N`。指定通道后，仅对该通道应用输入覆盖、标定和缩放。显示名称用于列表与默认文件名。跨格式写出使用通道标识，显式编辑优先于原始 SAC、miniSEED 字段。

## 按目标格式导出

```sh
# 将第一路标定加速度转换成 cm/s²，输出带时间列和元信息的 CSV
xmake run gmtools convert station.mseed --format modified-mseed --channel 1 \
  --calibration source --output-unit cm/s2 --to csv --text-layout time-values \
  --text-header metadata -o station.csv

# 补齐时刻和标识，将数值时程写入标准 miniSEED 3
xmake run gmtools convert channel.txt --dt 0.005 --start-time 2025-02-07T16:44:58Z \
  --source-id FDSN:AB_TEST__H_N_Z --to mseed --mseed-encoding float32 -o channel.mseed

# 以 SAC 纳米制写入 v6，工程数值会相应换算
xmake run gmtools convert example/RSN1_HELENA.A_A-HMC180.AT2 \
  --to sac --sac-version 6 --sac-unit-mode standard -o helena.sac
```

- **文本**默认保持 TXT/DAT 无头单列、CSV/TSV 单列带列名。`--text-layout values|time-values` 选择幅值或经过时间与幅值。时间列从零开始，以 `i × dt` 计算。`--text-header none|columns|metadata` 选择表头。`--precision 1..17` 仅调整幅值有效数字。CSV/TSV 使用固定分隔符；TXT/DAT 可选 `--text-delimiter whitespace|comma|tab`。
- **自描述文本**第一行为 `# GMTools waveform 1`，第二行为以 `# ` 开头的一行 JSON，第三行为列名，第四行起为数据。头段保存实际输出单位、量、名称、点数、可用的 dt、UTC、相对起点和标识。回读校验点数与时间网格；经过时间的零点和源相对起点独立。普通文本继续使用原有 Profile。
- **SAC** 默认 v7，可用 `--sac-version 6` 写出 v6。v6 时间舍入超过 1/16 个采样间隔会报错。默认 `--sac-unit-mode keep` 保留工程尺度，仅对已知纳米制写匹配的 IDEP；旧版会对其他工程尺度也写入物理量 IDEP。依赖传统 SAC IDEP 解释的软件应使用 `standard`，由 GMTools 换算并设置 IDEP。台站、事件坐标、方向和可表达的标识随记录传递。
- **标准 miniSEED** 使用 `--mseed-encoding float64|float32|int32|steim2`。浮点缩窄会提示舍入，整数编码要求每点精确可表示为 int32，Steim-2 还要求差分可编码。缺 UTC、缺标识或目标版本无法保持时间网格时拒绝导出。该输出不携带工程单位。

### 自描述文本的数值来源

v1 的可选 `provenance` 对象用 `original_quantity` 和 `original_unit` 保存已知的处理前标签，`steps` 按执行顺序保存标定、调幅和导出换算。例如，武汉 EIN 从 counts 经文件标定、两倍调幅并以 cm/s² 写出后，头段中的主字段为 `quantity="acceleration"`、`unit="cm/s²"`，对应的来源对象如下。

```json
{
  "original_quantity": "counts",
  "original_unit": "counts",
  "steps": [
    {"type": "calibration", "source": "Modified miniSEED", "factor": 0.00002, "unit": "m/s²"},
    {"type": "scale", "factor": 2},
    {"type": "unit_conversion", "from": "m/s²", "to": "cm/s²"}
  ]
}
```

标定步的 `factor` 以所列物理单位每 count 表示，调幅步的 `factor` 为实际乘数。回读时从文件直接取样本和当前单位，`gmtools info` 和 GUI 的 **Metadata** 可查看 `history.*`。再次显式调幅或换算会追加步骤。缺少来源对象的旧 v1 文件照常读入。读取时保留未知步骤并给出诊断。已知步骤的单位、乘数或结构无效时会报错。格式专有头段和未应用的候选灵敏度不随该对象导出。

## 文本解析配置

`--profile FILE` 可供 `info` 和 `convert` 使用。GUI 的普通文本导入窗口也可以载入或保存同一份 JSON。[Trinidad Profile 示例](example/trinidad.profile.json)

| JSON 字段 | 允许值 |
|---|---|
| `schema_version` | 必填，整数 `1`。 |
| `format` | `auto`、`text`、`dat`、`csv` 或 `tsv`。省略时自动检测。 |
| `text` | 可包含 `first_line`、`last_line`、`layout`、`delimiter`、`data_columns`、`time_column`、`numeric_factor`。布局为 `sequential` 或 `columnar`。分隔符为 `auto`、`whitespace`、`comma` 或 `tab`。列号从 1 开始，数据列用整数数组保存。 |
| `overrides` | 可包含 `dt`、`fs`、`quantity`、`unit`。`dt` 和 `fs` 互斥，量和单位沿用 CLI 的选项。 |

CLI 显式填写的值优先于 Profile。例如显式 `--fs` 替换 Profile 的 `dt`，与 Profile 不同的值会产生提示。GUI 的 **Load profile** 完整替换当前表单，包括清空配置中未设置的字段；加载后可以继续手动调整。读取标准文件时仍执行该格式的头段和标定校验。未知字段、重复键、非法值和未知版本会报错。Profile 只保存输入解释参数。

诸如 `Time[s]`、`Time (s)` 和 `Accel[g]` 的明确标签可用来提出导入建议。程序先核对完整数据区和时间网格。CLI 将建议写到标准错误，GUI 可通过 **Apply text suggestions** 应用。建议需要显式采用，多个候选时间列或不同数据列的量或单位冲突时由用户选择。

## 语言、主题与设置

GUI 的语言与主题由 **Settings/设置**（新 ImGui GUI 支持 `Ctrl+,`）设置，未打开文件时也可调整。新 ImGui GUI 可选跟随系统/中文/English 及跟随系统/浅色/深色；应用后立即生效，无需重启。语言设置只影响界面文字，不改变格式名、单位符号、JSON 字段、CLI 输出、Core 诊断原文、用户文件名/通道名和已有元信息键值。旧 Qt GUI 继续使用其原有 `QSettings` 与启动时加载语言/主题的行为，不被新设置文件改写。

新 ImGui GUI 的设置与预设位于用户配置目录：设置文件名为 `gui-settings.json`（可用环境变量 `GMTOOLS_GUI_CONFIG` 指定其他路径），其同级的 `presets/` 目录为新 GUI 管理的转换预设。设置 JSON 保持 `schema_version = 1`，旧 `language`/`theme` 字段可安全映射到新的选择；无效语言/主题值回退为跟随系统，损坏文件给出可恢复提示并使用默认值，未知字段忽略。覆盖授权、文件身份和通道参数修改从不保存。

跟随系统语言在 Windows 读取用户界面语言，在 POSIX 环境读取 `LC_ALL`/`LC_MESSAGES`/`LANG`，无法判断时确定性回退中文；跟随系统主题在 Windows 读取应用浅色主题注册表值，在 Linux 读取 `GTK_THEME` 或 GNOME `color-scheme`，无法判断时回退浅色（macOS 当前同样回退浅色）。窗口默认最大化但保留普通窗口尺寸；最大化/最小化状态不会覆盖恢复尺寸。

设置项还包括“记住最近使用的目录”和“记住上次转换设置”。关闭记忆后程序不再读写对应值，并清除已有记录。最近转换设置只恢复目标格式与输出单位这类通用参数，不恢复 UTC、台站标识、通道选择、覆盖开关或临时路径。最近输出目录记录实际写出文件的父目录。覆盖开关每批默认关闭，下载/预设中的路径或覆盖字段不会成为永久许可。

## 转换预设

转换预设把输入解释、标定和写出参数保存为一份独立 JSON，供 CLI 与 GUI 共用。预设不包含路径、覆盖许可、波形数据和通道标识；这些仍由每次运行的显式参数决定。

```json
{
  "kind": "gmtools-conversion-preset",
  "schema_version": 1,
  "name": "Time series CSV with metadata header",
  "read": {"format": "auto", "text": {"layout": "columnar", "time_column": 1}},
  "write": {"format": "csv", "text_layout": "elapsed-time", "text_header": "metadata", "precision": 6},
  "selection": {"mode": "all"}
}
```

| 字段 | 允许值 |
|---|---|
| `kind` | 必填，固定为 `gmtools-conversion-preset`。 |
| `schema_version` | 必填，整数 `1`。 |
| `name` | 可选，最长 120 字符。 |
| `read.format` | `auto` 或任一格式名，如 `text`、`csv`、`at2`、`sac`、`modified-mseed`。 |
| `read.text` | 与 Profile 相同的文本字段：`first_line`、`last_line`、`layout`、`delimiter`、`data_columns`、`time_column`、`numeric_factor`。只适用于文本类输入。 |
| `read.overrides` | `dt`、`fs`、`quantity`、`unit`；`dt` 与 `fs` 互斥。 |
| `read.calibration` | `default`、`raw`、`source`、`manual`；`manual` 必须同时给出 `calibration_factor` 与 `calibration_unit`。 |
| `read.sac_standard_units` | 可选布尔值，仅适用于 SAC。 |
| `write.format` | 必填，不能为 `auto`。 |
| `write.output_unit` | 省略表示保持输入单位；CLI 的 `--output-unit keep` 可清除预设单位。 |
| `write.text_layout`、`text_header`、`text_delimiter`、`precision` | 文本写出选项。 |
| `write.sac_version`、`sac_unit_mode`、`mseed_encoding` | 对应格式的写出选项，只在该格式适用。 |
| `selection.mode` | `all` 或 `quantity`；后者必须给出 `quantity`。 |

优先级为默认值 < 预设 < 本次显式参数。CLI 以参数是否出现判断覆盖，因此 `--format auto`、`--calibration default` 也能显式清除预设值。`--to` 覆盖预设目标格式时只清除不再适用的写出参数并提示；显式传入但不适用于目标格式的专有参数会报错。`--profile` 与 `--preset` 不能同时使用。预设与 Profile 是两份独立格式：Profile v1 仍只保存文本解释参数，不会被迁移或改写。

内置示例位于 [`example/presets/`](example/presets)：纯幅值 TXT、带时间列与元信息表头的 CSV、cm/s² 文本加速度、PEER AT2、Modified miniSEED 工程单位 CSV。示例不猜测单位、采样率或标定系数；缺少时由命令行或界面补充。GUI 管理的预设保存在本机配置目录的 `presets/` 下，CLI 只读取显式给出的文件。载入预设会完整替换表单（包括清空未设置的字段）并显示预设名称，之后仍可手动修改。

新 ImGui GUI 的预设存储在设置文件同级的 `presets/` 目录（如 Linux 的 `~/.config/gmtools/presets`；可用 `GMTOOLS_GUI_CONFIG` 改变设置文件位置，预设目录随之变化）。主工具栏“转换预设”与批量窗口的“管理预设…”打开同一管理弹窗，支持加载预设到批量草稿、保存当前配置、重命名、删除、导入/导出 JSON，以及确认覆盖/删除；编辑草稿不会自动写回预设文件。旧 Qt 预设位于其原有 `AppConfigLocation/presets/`，新 GUI 不自动读取或改写，可通过“导入 JSON…”显式导入。

应用语义：

- **批量转换**：选择预设即把完整 `read`/`write`/`selection` 配置载入当前批量草稿；每个输入文件独立解析与转换，不影响主工作空间。
- **完整应用到当前记录**：需要再次确认（存在未导出通道修改时会额外警告）。确认后后台只使用预设 `read` 设置对当前记录的原始输入字节重新 `read()`，不会在已标定/已处理时程上再次标定；成功后按既有重新解析规则替换记录并失效旧处理/分析结果，失败或取消时保留当前记录。`selection` 只用于转换语义，不会从主工作空间删除已读取通道。
- **仅应用输出（全局导出弹窗）**：只把预设的 `WriteOptions`（目标格式、单位及 Writer 专用选项）应用到导出草稿；不应用 `ReadOptions` 与 `ChannelSelection`，不改变导出数据来源、通道选择、输出目录、覆盖授权、处理历史侧车/执行报告或工作空间状态，也不触发分析缓存失效。

预设文件不保存路径、覆盖权限、波形或通道标识；导入/导出和每次写出仍遵循本次覆盖确认与源文件保护规则。

## 批量转换

`batch` 把同一份有效配置依次应用到多个输入文件。每个文件仍按单文件规则读取、标定、筛选和写出；单个文件失败不会中断其余文件。

```sh
# 目录中的全部文件，预设提供读取与写出参数；时间列需要采样间隔
xmake run gmtools batch --input-dir records -o out/batch \
  --preset example/presets/02-time-series-csv.json --dt 0.01

# 只处理 *.at2，显式指定目标格式与输出单位
xmake run gmtools batch --input-dir records --filter '*.at2' -o out/batch --to at2 --output-unit g

# 显式文件列表，保持给定顺序
xmake run gmtools batch one.at2 two.dat three.csv -o out/batch --to csv
```

显式列表与 `--input-dir` 二选一，`-o` 必须是目录。目录默认不递归，`--filter` 只按文件名的 `*`、`?` 通配符匹配；目录结果按文件名稳定排序。重复输入（同一文件、别名或大小写等价）会被提示并跳过。空列表或无匹配文件返回非零。

命名规则与单文件导出一致：输出目录中平铺 `<输入文件名主干>_<安全通道名>.<扩展名>`。读取失败、没有选中通道或编码失败的文件不产生输出。已有目标只有在本次给出 `--overwrite` 时才替换；目标指向批次内任一源文件时永远拒绝，覆盖也不解除该限制。同一批次内两个文件生成同一目标时，先处理者保留，后者失败并注明来源。输出目录不存在时按目录语义创建。

`--select-all` 导出全部通道（默认）；`--select-quantity acceleration|velocity|displacement|counts|unknown` 在完整读取与标定后按物理量筛选，未匹配时该文件失败，不会把空列表传给导出层。批量不接受 `--channel`、UTC、相对起点或 NSLC/SID 等单文件覆盖，这些仍用 `convert`。

`Ctrl+C`（`SIGINT`）在完成当前文件并发布结果后停止，尚未开始的文件标记为已取消，退出码为 `130`。全部成功为 `0`；任一失败、部分成功或取消为非零；参数或公共配置错误为 `2`。进度按文件输出终态，每个文件保留失败阶段、选中通道数、实际写出路径与诊断原文。

新 ImGui GUI 的“批量转换”打开独立非模态窗口（非多视口），不复用主工作空间的记录列表或处理勾选。左侧添加文件（多选）/添加目录（按 `*`、`?` 文件名通配符筛选、非递归、跳过隐藏文件）/移除选中/清空与文件状态表，右侧是可独立滚动的完整转换配置（输入格式与文本解析、采样/物理量/单位覆盖、标定、通道筛选、输出格式与单位、Writer 专用选项、输出目录与本次覆盖授权）。批量窗口可见时，主窗口的文件拖放会加入批量列表；拖入目录同样按当前通配符非递归筛选。窗口关闭或隐藏不会取消正在运行的任务，工具栏按钮可重新打开并显示“运行中”；批量任务使用单后台任务槽并冻结输入列表与配置，进度/诊断通过线程安全快照显示，按文件顺序执行，单文件失败继续其余文件，停止在文件边界协作生效并保留成功文件、把未执行项标记为取消。批量期间主工作空间被锁定且自动处理/分析等待，不会抢占正在运行的批量任务。默认不覆盖已有目标，覆盖授权只对本次任务有效并自动复位；核心始终拒绝把任何输入源覆盖为输出，也拒绝批次内目标冲突。

## 地震动分析

`analyze` 与 GUI 的数据分析窗口只读当前记录的一条通道，不修改样本、单位、处理历史或导出勾选。统计与峰值在原始数值上计算；强度、积分与反应谱在临时 SI 副本上计算，通道本身保持不变。

- **时域统计**：样本数、采样间隔与频率、时程长度、极小值、极大值、绝对峰值、带符号峰值、峰值点与峰值时刻、均值、总体标准差、RMS。峰值并列时取首次出现；缺少有效采样间隔时不给出峰值时刻与时程长度。
- **强度指标**：PGA、PGV、PGD 按通道物理量直接给出；CAV、Arias 强度 `IA = π/(2g₀)·∫a²dt`（`g₀ = 9.80665 m/s²`）以及 5–75% 与 5–95% 显著持时（沿累积能量线性插值）在时间轴有效时计算。积分方案 `none` 不推测其他物理量；`trapezoid` 以零初值做梯形积分；`trapezoid-detrend` 在每级积分后做线性去趋势再进入下一级。只有真正执行积分得到的 PGV/PGD 才标记为“积分估计”；无单位或计数通道只给通用统计并说明原因，缺少采样间隔时直接峰值仍可用而积分与持时不可用。
- **频谱**：FFT 模值、单边幅值谱、FAS 与 Welch 功率谱密度。前三类固定使用整段记录的 FFT，默认矩形窗、不去均值、长度等于样本数；只有 PSD 做 Welch 分段平均（默认对称 Hann 窗、逐段去均值、分段 4096、重叠 50%）。幅值谱对 DC 与偶数长度的 Nyquist 点不折叠，其余单边频点乘 2；`FAS = dt·|X|`；PSD 按窗能量与分段数归一化。补零只细化频率采样，不缩短记录；`--welch` 只对 PSD 有效，与其他谱型组合会明确报错。
- **反应谱**：用零阶保持（FOH）递推解单位质量单自由度振子，输出 `Sd`、`Sv`、真实绝对加速度 `Sa`、`PSV = ωSd` 与 `PSA = ω²Sd`。默认 5% 阻尼、周期 0–5 s、步长 0.02 s；峰值取在输入采样边界（含初始状态）。

频谱与反应谱要求已知且为正的采样间隔；强度与积分还要求物理量为加速度且单位可换算到 SI；计数（counts）不会被隐式标定或当作加速度。参数、窗、分段与归一化方式都写入导出结果的 JSON 头，便于复核。

计算限制：FFT 长度上限 `2^24`，Welch 分段数上限 `100000`，反应谱周期点上限 `100000`；超出限制或窗能量为零时报错，不会静默降采样或修改参数。补零只改变频率采样密度，不提高真实频率分辨率。

`--type` 取 `stats`、`intensity`、`fft`、`amplitude`、`fas`、`psd`、`response`。`stats` 与 `intensity` 默认把 JSON 写到标准输出；不可用的指标写成 `null`，配套的 `*_estimated` 标志说明是否为积分估计；频谱与反应谱必须用 `-o` 指定 CSV，已有目标需 `--overwrite`。CSV 首行为 `# GMTools analysis 1`，次行为记录通道、物理量、单位、窗、分段、FFT 长度与方法的注释行；按 `#` 跳过注释即可用任意表格程序读取。计算始终使用完整样本，界面上的抽稀只影响显示。

## 信号处理

`process` 与 GUI 的信号处理窗口在**内存快照**上执行有序步骤，从不修改磁盘原文件，也不隐式改变主窗口中用于转换的波形。所有选中通道要么全部成功、要么不输出任何结果；取消同样不保留部分通道。

支持的操作（按命令行出现顺序执行，可用配方文件固定顺序）：

| 步骤 | 参数 | 说明 |
| --- | --- | --- |
| `crop` | `--crop-time START:END`、`--crop-samples FIRST:LAST` | 两种模式互斥。时间自首样本起算、允许 0；样本号从 1 开始；两端均包含 |
| `detrend` | `--detrend 0\|1` | 常数去均值（0）或线性最小二乘去趋势（1，使用中心化时间）；`--remove-mean` 是 0 阶的迁移别名 |
| `filter` | `--filter-mode lowpass\|highpass\|bandpass\|bandstop`、`--filter-order 1..4`、`--filter-cutoff`、`--filter-low`、`--filter-high`、`--filter-causal` | Butterworth，默认零相位（正反向各一次）；低通/高通使用 `--filter-cutoff`，带通/带阻使用 `--filter-low` 与 `--filter-high`；截止频率须低于 Nyquist |

截取参数按闭环定义：时间模式要求合法采样间隔，`first = ceil(t0/dt)`、`last = floor(t1/dt)` 并带机器精度容差；两种模式都会先校验范围再转换，越界、空区间或混合模式会明确报错，不会把负时间悄悄截成 0。
| `integrate` | `--integrate`、`--initial-value` | 累积梯形积分；先换算到 SI，输出速度（m/s）或位移（m） |
| `differentiate` | `--differentiate` | 同长度中心差分，首末点用单侧差商；输出加速度或速度（SI） |
| `resample` | `--resample HZ` | 基础线性插值；降采样前做 4 阶零相位低通，截止为新 Nyquist 的 80% |

积分与微分要求已知且匹配的工程单位、合法采样间隔与至少两个有限样本；counts 和未知物理量会被明确拒绝。位移不再继续积分，加速度不再微分。积分后可以在后续步骤中继续积分得到更高一级物理量（例如“积分 → 线性去趋势 → 积分 → 线性去趋势”用于位移估计）。积分得到的峰值属于估计值，不能与直接测量的峰值混为一谈。

重采样以原首样本为零时刻建立新网格：`N_new = floor(D·fs_new + tol) + 1`，其中 `D = (N−1)·dt`；不为凑末端而改动 `dt`，也不补造样本。首末样本时间、物理量与幅值单位保持不变，`dt`、样本数和实际末端随时间变化，界面摘要会给出末端时间变化。采样率比限制在 `[1/8, 8]`，单通道输出上限 1000 万点。第一版线性插值不增加真实带宽，降采样只是基础抗混叠，不宣称科研级精度。

- **配方文件**：`--save-recipe FILE` 与 `--recipe FILE` 使用 `kind = "gmtools-processing-recipe"`、`schema_version = 1` 的严格 JSON；未知字段、重复键、越界参数会被拒绝。配方只保存处理步骤，不保存路径、覆盖许可或通道身份。配方与内联步骤不能同时给出。
- **输出**：`--to` 与 `-o` 必须成对出现，复用现有 Writer、单位换算、暂存与发布规则；目标已存在时需 `--overwrite`，源文件本身永不覆盖。省略写出参数时打印 JSON 摘要。
- **截取后的时间**：处理比较使用实际秒偏移或源样本偏移。截取生成的相对起点随自描述文本保留。若缺少采样间隔且截取移除了首样本，新的首样本 UTC 与相对起点保持未知。
- **步骤历史**：每个处理结果在 `history.processing.steps` 中记录每一步的 `type = "processing"` 事件，包括操作名、实现名、实际参数及输入/输出摘要；`history.processing.runs` 记录每次运行的配方与步数。处理前若存在活动标定或数值缩放，会先归档为 `type = "archive"` 事件并清除活动字段，因此回读已标定的 counts 派生结果不会再次乘标定系数。自描述文本的 `provenance.steps` 按顺序保留这些事件，读入时只恢复、不重放。
- **执行报告与侧车**：`--processing-report PATH` 保存源文件、实际配方及各源通道的有序执行历史。`--history-sidecar` 在每个波形旁写出 `<name>.processing.json`，其中 `encoded_waveform` 记录写入数值所用的单位及实际采样间隔。GUI 的处理结果导出也提供两项选项。波形、报告、侧车及 `--save-recipe` 统一校验目标并暂存。目标之间发生路径冲突时，即使允许覆盖也会拒绝。发布阶段若中途失败，会报告已写出的文件。
- **多通道**：`--channel` 选择单个通道；省略时处理全部通道。GUI 的“要处理的通道”复选框与“查看通道”分离，可以一次处理多个通道而只绘制当前查看的一个，导出默认写出全部已处理通道并允许筛选。

## 新版 ImGui GUI（重构第一至第三阶段：G01–G05）

新版 GUI 以单个记录工作空间为中心，使用 Dear ImGui + ImPlot 实现，不依赖 Qt。启动方式：

```sh
xmake f -m release --build_gui=n --build_imgui=y
xmake build gmtools_imgui
xmake run gmtools_imgui
```

窗口默认最大化（非全屏），普通窗口尺寸、主题和最近目录保存在用户配置目录的 `gui-settings.json` 中（可用环境变量 `GMTOOLS_GUI_CONFIG` 指定其他设置文件路径）。当前阶段范围如下：

- **打开与导入**：点击“打开文件”（`Ctrl+O`）或把单个文件拖入窗口。程序在后台读取原始字节；只有解析无错误/警告、布局无歧义且采样间隔、物理量和单位完整可靠时才直接快速导入（通用文本还要求是 GMTools 自描述文本）。其余情况进入“导入设置”弹窗，可查看原文有限行预览或二进制头段信息，编辑格式、文本布局、采样覆盖、物理量/单位解释、标定、SAC 单位选项，加载/保存既有 Profile，应用文本建议，再“预览解析”或“确认导入”。失败、取消或过期预览不会替换当前记录；有未导出通道修改时，打开新文件或重新解析前会确认。文本预览与大文本解析均在后台执行。
- **统一工作空间**：左侧显示当前文件摘要、通道列表、处理通道勾选、当前查看通道和分析对象。勾选“处理通道”与点击通道名称“切换查看”相互独立；取消勾选仍可查看该通道，切换查看不改变勾选或重新执行流程。原始数据、处理后的有效结果和对比模式供四个页面共享；当前通道缺少有效处理结果时明确提示原因，不会静默退回原始数据。文件完整元数据、通道来源字段和诊断在“文件与通道详情”弹窗中查看；通道参数弹窗以草稿编辑显示名称、采样间隔/频率、物理量、单位解释、首样本 UTC、相对起点及 NSLC/SID，校验后整体应用，取消不生效。等价采样率/间隔或未产生实际解释变化的确认不递增版本；描述性名称/标识修改只更新展示与导出元数据，不重算或失效数值结果；采样/物理量/单位/时间起点等语义修改只失效对应通道的处理与原始/处理后分析缓存，其他通道保留。
- **单通道时程**：时程页以 ImPlot 绘制当前查看通道。已知采样间隔时横轴为首样本起算的经过时间，否则为 1-based 样本编号；缩放和平移限制在有效数据域。大范围绘图按像素区间保留真实首末与极值样本，非有限值处断线，不填零；悬浮显示通道、物理量数值、经过时间（有首样本 UTC 时同时显示绝对时间）与样本编号。导出、处理和分析始终使用完整原始样本，不使用显示缓存数据。
- **信号处理与配方（G03）**：时程分析页顶部提供可折叠/固定高度的配方编辑区，支持时程截取、去均值、线性去趋势、Butterworth 滤波、积分、微分、重采样；可添加、删除、上移、下移、清空及加载/保存现有 Recipe JSON（严格格式兼容）。选中步骤可直接在页面内编辑参数，步骤增多不会持续压缩波形区。默认勾选全部处理通道并与查看通道独立；默认启用自动更新，配方或处理参数提交后经约 0.28 s 防抖自动执行，连续编辑只保留最新请求；也可关闭自动更新后使用“立即处理”。后台单任务支持取消与请求版本/源数据版本/配方版本复核，核心不响应取消的极短调用也会在完成后丢弃过期结果，不发布部分结果。一次任务从原始时程出发，对所有选中通道使用同一配方；空配方不执行处理且不伪造处理后结果，当前查看/导出保持原始数据语义。最近一次处理状态与诊断显示在配方区。
- **时程对比与数据来源**：时程页支持原始、有效处理后和对比三种模式。对比模式优先使用共同原始记录时间基准，正确吸收核心的 `elapsed_offset_seconds`/`sample_offset` 而不重复叠加相对起点（截取 60–180 s 显示在原始记录对应位置，重采样使用实际采样间隔）；时间基准不可靠时上下分图且不联动横轴。物理量与单位相同可在同一图叠加并分别显隐，不同时上下分图、共用时间轴但纵轴/单位独立；每侧有独立显示缓存、悬浮取值与纵轴范围。处理前后时程图均按像素/屏幕分区保留极值并限制密集无效值的分段与点数，放大后恢复有效区间；悬浮读取完整结果，导出始终使用完整样本。第三阶段新增“自动/叠加/分图”主动布局选择：叠加只允许在共同时间基准可靠且物理量、单位相同时使用，不兼容时控件禁用并明确回退分图；布局选择、曲线显隐和重置只影响显示，不改变处理/分析结果。单条时程、叠加对比或完整上下分图可通过“导出 PNG 图…”保存当前坐标范围、可见曲线、轴标题/单位、图例与分图标题。
- **波形导出（原始/处理后）**：顶部“导出波形”（`Ctrl+Shift+E`）打开全局导出窗口。数据来源可选原始或有效处理后数据（同一窗口每次只导出一种来源，不混写同一波形文件）；没有有效处理结果时禁用处理后选项，所选通道缺少有效处理后结果时明确列出并拒绝导出。导出通道独立多选，提供当前通道、主界面已勾选、全部通道快捷选择（处理后可快速选择仅有有效结果的通道），不反向改变主界面处理勾选。处理后导出按真实结果物理量与单位选择目标格式/共同输出单位，并可同时写出处理历史侧车 `.processing.json`（默认开启）与可选执行报告；目标预览从核心 `plan_processing_export` 获取，写出复用 `export_processing_result` 的实际配方/历史/侧车/报告与源通道映射，同一任务的所有目标计划与写出保持一致。输出文件预览由核心 `plan_export`/`plan_processing_export` 生成，实际写出复用核心命名与安全校验（源文件不可覆盖、默认不授权覆盖、多通道各自独立文件）；最近输出目录记录实际写出文件所在目录。后台导出结束后列出实际写出的文件、数量、错误与诊断。
- **频谱分析（G04-A）**：支持既有 FFT 模值谱、单边幅值谱、Fourier 幅值谱（FAS）与 Welch 功率谱密度（PSD），保留核心窗函数、去均值、NFFT/段长/FFT 长度、重叠率与归一化定义及默认值（沿用旧 GUI 可见默认：单边幅值谱、矩形窗、不去均值；PSD 切换自动应用 Hann、去均值与 Welch，段长 0 表示核心自动 `min(4096, N)`）。页面按需自动计算当前模式涉及来源，可手动重新计算；有效缓存直接展示。原始/处理后单位或谱语义兼容时叠加显示，不兼容时上下分图、各用真实频率网格，不插值、不强制统一网格。支持线性/对数频率轴与对数谱值轴、重置视图、原始/处理后显隐、悬浮完整结果取值与核心 CSV 分来源导出；对数轴只绘制有限正值点，非正/非有限值保留在完整结果中并断开连线。修改频谱参数只使频谱缓存失效，原始/处理后对应缓存均保守失效且旧后台结果不会覆盖新参数。
- **弹性反应谱分析（G04-B）**：支持既有 Sd、Sv、Sa、PSV、PSA 五类一般弹性反应谱，保留核心阻尼比、周期范围、等步长周期网格、零周期规则（T=0 由核心安全处理，不除零）、单位与输入限制；一次核心计算同时缓存五条谱，切换显示谱类型只改变曲线/单位而不重算。反应谱以显式手动计算为主，修改参数、通道或来源后若缓存失效会明确提示，用户可按来源分别计算（对比模式可分别计算原始/处理后），不自动发起大规模计算。非加速度或单位不满足时显示核心诊断，不自动微分、不假设未知单位。支持分来源缓存、叠加/分图、对数轴、显隐、重置、悬浮与核心 CSV 完整五谱导出。
- **地震动参数（G04-C）**：按基本信息、时域统计、峰值指标（PGA/PGV/PGD）、强度指标（CAV/Arias 强度）、持时指标（D5–75/D5–95）与来源/适用性分组表格展示核心已有统计与工程指标；积分方案仅控制 PGV/PGD 是否由积分估计（与直接峰值区分标注），不改变核心算法与定义。支持原始/处理后/对比并列展示，明确单位、不适用状态与核心诊断；缺失侧不伪造数值、不把不同物理量的统计量直接比较，不显示变化率以避免不适用或零分母误导。按需自动计算并可手动重新计算，复用缓存键与参数失效；支持分来源导出统计与工程参数 JSON。
- **批量转换与转换预设（G05）**：主工具栏“批量转换”（`Ctrl+B`）打开独立非模态批量窗口，包含输入文件列表、文件/目录通配符添加、去重、独立可滚动配置区（完整读取/标定/通道筛选/Writer/输出目录/本次覆盖授权）、状态与诊断详情、进度和停止；后台任务冻结配置和输入列表，进度通过线程安全快照更新，单文件失败不影响其他文件，停止在当前文件完成后生效并把未执行项标记为取消。运行中隐藏窗口不会取消任务；批量期间主工作空间被锁定，自动处理/分析等待。主工具栏“转换预设”及批量窗口“管理预设…”提供预设加载、保存、重命名、删除、导入/导出和确认覆盖；支持批量完整应用、当前记录完整应用（重新读取原始输入并经确认/失败保留规则）以及导出弹窗“仅应用输出”（只替换 Writer 选项，不改变通道、来源、目录或覆盖权限）。预设沿用核心 `ConversionPreset` v1 契约；新预设目录在设置文件同级 `presets/`，旧 Qt 预设通过显式 JSON 导入访问且不被改写。
- **图表 PNG 导出（G05）**：时程、频谱与反应谱页的“导出 PNG 图…”在路径与覆盖确认后，在对应页面正常绘制的下一帧记录完整图表逻辑矩形（时程单图/叠加/上下分图，频谱/反应谱当前实际显示的对比曲线或分图），临时抑制悬浮标记/提示并避免弹窗遮挡；在 OpenGL 渲染后、交换缓冲前读取实际 framebuffer，像素副本在后台裁剪翻转、编码并通过核心安全写出接口落盘。输出包含当前坐标范围、可见曲线、轴标题与单位、图例及分图标签，排除参数区/按钮/状态栏；支持高 DPI framebuffer 比例、边界裁剪、覆盖确认、源文件保护、失败不留下完整伪文件，成功才更新最近输出目录。捕获期间若数据身份、页面、可见性或目标结果变化则取消并提示，不保存错误图表。地震动参数页仍以表格为主，不强制提供 PNG。PNG 为未压缩 RGBA8，像素尺寸取决于实际图表 framebuffer。
- **设置、主题、语言与窗口（G05）**：设置窗口提供中文/English/跟随系统语言、浅色/深色/跟随系统主题、目录记忆与导出偏好（`Ctrl+,` 打开）。语言切换即时更新界面而不清空记录/处理/分析缓存，控件稳定 ID 与业务字段语义不受语言影响；主题切换即时重绘界面。Windows 跟随系统语言/主题读取系统 UI 语言与注册表主题值，Linux 读取 locale 与 `GTK_THEME`/GNOME `color-scheme`，无法可靠判断时分别回退中文和浅色。窗口默认最大化（非全屏）并只记录普通窗口恢复尺寸；设置与预设位置、旧字段兼容、坏配置恢复和无覆盖授权持久化见前文“语言、主题与设置”。旧 Qt 设置不被读取或改写。
- **第二阶段遗留修复（G05）**：分析队列增加统一的请求清理/一致性核对（按通道、来源、类型及槽位令牌）；被处理任务移除的排队分析不留下孤立 Pending，不受影响的缓存/排队请求保留。处理任务发布前显式检查任务身份、取消标记、记录 generation、通道版本、配方版本及核心状态；区分用户取消、关闭自动更新、参数过期与计算失败，取消/过期任务不发布结果且保留仍有效的旧结果，用户取消清理同一操作等待请求，参数修改保留最新请求；分析异常进入 Failed 而不每帧重试。公共 XY 对单调序列二分查找、按数据身份缓存范围/正值统计、限制可见区间降采样并显式设置曲线颜色；大型分析 CSV/JSON 在确认路径/覆盖后捕获稳定快照，在后台序列化并安全写出。分析结果暂不新增侧车格式（F06 保留）。

非视觉逻辑检查（无需图形显示）：

```sh
xmake f -m release --build_gui=n --build_imgui=y --build_tests=y
xmake build gmtools_imgui_tests
xmake run gmtools_imgui_tests
```

该测试覆盖快速导入判定、密集 NaN/Inf 显示分段与点数上限、24 万点显示极值缓存、通用 XY 线性/对数轴与断线、数据身份缓存与单调/非单调最近点、工作空间按通道/配方/结果版本失效、处理偏移（截取/重采样）单一映射、非连续源通道处理后导出与核心计划一致性、侧车/报告、覆盖与源保护、原始与处理后分析缓存失效，以及频谱/反应谱/地震动参数核心结果与结果导出保护。G05 新增检查包括分析队列 Pending 一致性/令牌保护、处理发布前版本守卫、PNG 裁剪翻转/编码/安全写出/源保护、设置文件读写与旧字段兼容、批量成功/失败/协作取消/跨输入源保护、预设存储覆盖/删除边界和 PNG 图表身份键；当前共 247 项，不替代用户对界面的手动验收。三个阶段实测记录与未验证项见[第一阶段实施报告](docs/dev/stage_2/1.20261220_gmtools_reconstruction_stage_1_report.md)、[第二阶段实施报告](docs/dev/stage_2/3.20261220_gmtools_reconstruction_stage_2_report.md)与[第三阶段实施报告](docs/dev/stage_2/5.20261221_gmtools_reconstruction_stage_3_report.md)。

## 旧 Qt GUI（过渡期行为参照）

> 过渡期说明：在 G06 完成实测复核前旧 Qt GUI 继续保留，用于既有行为对照、回归和未迁移细节的比较；批量转换、转换预设、当前图表 PNG、语言/主题和窗口偏好在新版 ImGui GUI 中均已提供主要入口（见上一节 G05 范围），尚未做实测等价验收。以下内容描述旧 Qt GUI 及其与 CLI 共用的既有能力，不作为新 GUI 是否可用的唯一依据。完整迁移规划见[重构总体计划](docs/dev/stage_2/0.20261220_gmtools_reconstruction_overall_plan.md)。

1. 点击 **Open file**、按 `Ctrl+O` 或拖入单个文件。解析窗口支持自动识别或手动选格式。
2. 对照编号原文检查数据起始行、布局、列号、时间列和采样间隔。通用文本可以选择 **Apply text suggestions**、**Load profile** 或 **Save profile**。用 **Preview parse** 查看通道数、样本数、单位和诊断，再点击 **Import channels**。修改表单后，旧预览会失效；参数未变化时直接复用成功的预览结果。
3. 左侧列出全部通道，点击通道可定位并高亮对应波形，勾选决定导出范围。右侧 **Summary / Metadata / Diagnostics** 分别展示参数、来源字段及导入诊断。波形横轴在已知 dt 时显示首样本起的经过时间，其他情况显示样本序号。大记录使用保留极值的概览包络绘图，导出仍使用完整样本。
4. 使用 **Edit channel parameters** 编辑显示名称、采样信息、量与单位、UTC、相对起点及 SID/NSLC。输入单位用于解释现有数值，导出区的输出单位才执行数值换算。K-NET 的额外 **Numeric factor** 在仪器标定后应用；标准格式的单位和采样约束仍由核心检查。
5. 在 **Export** 中选择目标格式、勾选通道共同适用的输出单位和目录。**Load preset / Save preset / Manage** 载入或保存转换预设；载入后从原始字节重新解析，不会在已标定的样本上再次标定。**Format options** 可调整文本布局及表头、SAC 版本和单位策略、miniSEED 编码。点击导出按钮或按 `Ctrl+Shift+E`。按钮显示勾选数量，未选通道时禁用。格式说明提前展示采样和元数据限制，结果窗口列出实际文件与诊断，并可打开输出目录。

6. **Settings** 调整语言、主题和记忆选项，**Batch conversion**（`Ctrl+B`）打开批量窗口。批量窗口显示文件表、预设、输入参数、通道筛选、输出目录与覆盖开关；**Add files / Add directory** 去重后加入列表，目录按文件名模式筛选且默认不递归；也可以把多个文件或目录拖入批量窗口。开始前会确认文件数、输出目录与命名规则。运行期间只能停止或关闭详情，关闭请求走安全停止；结束后列出每个文件的状态、写出数量与诊断，并可打开输出目录。

7. 选中通道后点击 **Data analysis**（`Ctrl+Shift+D`）打开分析窗口。窗口内可在同一记录的通道之间切换，**Time history / Spectrum / Response spectrum / Engineering parameters** 四页分别显示时程与峰值、频谱参数与结果、反应谱参数与五类谱、统计与强度指标。频谱和反应谱按需计算并在后台执行，运行期间不能关闭窗口；曲线支持滚轮缩放、左键拖动平移、双击恢复全范围，光标显示最近点的坐标。**Export data** 写出与屏幕抽稀无关的完整 CSV/JSON，**Save image** 保存当前图的 PNG。分析不会改变通道样本、单位或导出勾选。

8. 选中通道后点击 **Signal processing**（`Ctrl+Shift+P`）打开信号处理窗口。顶部“要处理的通道”支持多选（默认当前通道），与右侧“查看通道”分离：一次处理多个通道、逐通道查看对比，切换查看不会重新计算。左侧按顺序编辑步骤（截取、去均值、去趋势、Butterworth 滤波、积分、微分、重采样），可以载入或保存配方；**Comparison** 在量纲与单位可换算时叠加原始与处理后时程，量纲改变（如积分成速度）时改为上下两图各自纵轴；**Spectrum** 按需在后台计算两侧频谱，单位不同时同样分图，未打开本页不会计算；**Summary** 列出采样信息、实际参数与诊断。参数或步骤改动后旧结果失效并提示重新计算。**Analyze processed** 把结果交给数据分析窗口，**Export processed** 复用转换导出流程（可筛选导出通道），**Save image** 保存当前图。计算在后台执行，可取消；关闭窗口会先请求取消。窗口使用导入记录的快照，主窗口换文件或编辑不会影响它。

分析窗口与处理窗口的曲线支持点击图例显示/隐藏单条曲线：纵轴只按可见曲线重新取域，隐藏状态只影响显示，不改变数据、配方或导出。绘图采用两级缓存（静态层 + 可见点/极值缓存），鼠标悬停只重绘光标层；24 万点双曲线实测悬停 50 帧约 2 ms，缩放 10 帧约 0.1 s（离屏软件渲染）。

读取、解析、波形概览计算、批量、分析与导出在后台执行；执行期间显示忙碌指示，禁止替换记录、编辑及关闭正在工作的窗口。打开新文件或重新解释文件时会重置覆盖开关，有未全部导出的通道编辑时会提示。窗口尺寸、面板比例及最近使用目录保存在本机 Qt 设置中。界面按启动时的系统配色选择浅色或深色主题。

模块职责、此次整理的问题及人工检查项目见[架构与界面整理记录](docs/log/ARCHITECTURE_AND_UI_REVIEW.md)。

## 验收状态

### 重构第一阶段（G01–G02）

2026-12-20 在 Linux x86_64（GCC，xmake 3.1.3，无 Qt 配置）完成了 `--build_gui=n --build_imgui=y` 下的 `gmtools`、`gmtools_imgui` 与 `gmtools_imgui_tests` 构建；CLI 既有格式核验脚本中 Helena/Trinidad、台湾 SAC 和 legacy v1/provenance 项通过，Hualien miniSEED 因缺少可选 ObsPy 跳过，武汉原始样本未在本次环境中提供。新增非视觉逻辑测试全部通过；实际窗口渲染、鼠标交互与人工界面验收按规划由用户执行，Windows 构建和旧 Qt GUI 回归未在本次环境验证。基线、接口调整、完成项、未验证项与 G03 接入点见[第一阶段实施报告](docs/dev/stage_2/1.20261220_gmtools_reconstruction_stage_1_report.md)。

### 重构第二阶段（G03–G04）

2026-12-20～21 在同一 Linux x86_64、GCC、xmake、无 Qt 配置下完成 `gmtools`、`gmtools_imgui`（`--build_gui=n --build_imgui=y`）与 `gmtools_imgui_tests` 的 Release 构建；`gmtools_imgui` 不链接 Qt 库。非视觉逻辑测试 131 项全部通过；CLI 格式核验脚本保持通过（Helena/Trinidad、台湾 SAC、legacy v1/provenance；Hualien miniSEED 仍因缺少可选 ObsPy 跳过，武汉原始样本未提供），并额外以 CLI 核对 `process`（含执行报告/侧车）与 `analyze`（幅值谱、反应谱、时域统计）输出。实际窗口渲染、鼠标/键盘交互、原生文件对话框与人工界面验收按规划由用户执行，Windows 构建、旧 Qt GUI 重建和约 72 万点交互实测未在本次环境验证。实现方案、核心最小接口调整、验证与剩余风险见[第二阶段实施报告](docs/dev/stage_2/3.20261220_gmtools_reconstruction_stage_2_report.md)。

### 重构第三阶段（G05）

2026-12-21 在同一 Linux x86_64（GCC 16.2.1、xmake 3.1.3、无 Qt 配置、`--build_gui=n --build_imgui=y --build_tests=y`）完成 `gmtools`、`gmtools_imgui` 与 `gmtools_imgui_tests` 的 Release 构建；`gmtools_imgui` 不链接 Qt 库。非视觉逻辑检查 **247 项全部通过**，包括原有 131 项与新增的队列/取消发布保护、数据身份缓存 XY 查找（约 72 万点频谱 20000 次缓存悬浮查找约 2.2 ms）、PNG 裁剪/翻转/编码与安全写出、设置读写/兼容映射、批量成功/失败/取消与跨输入源保护、预设存储和 PNG 图表身份键检查；CLI 格式核验脚本保持通过（Helena/Trinidad、台湾 SAC、legacy v1/provenance；Hualien miniSEED 因缺少可选 ObsPy 跳过，武汉两项无本地 `--modified` 记录跳过）。另在 Xvfb 虚拟 X11 显示上实际启动 GUI（不依赖真实桌面窗口管理器），检查了空状态、时程与处理步骤、对比自动/叠加/分图布局、频谱页、分析结果后台导出、当前图表 PNG 导出（确认无悬浮提示遮挡）以及批量转换窗口的添加目录、开始转换和 2 个文件成功写出；中英文切换、设置弹窗和后续修复也在该环境进行了交互核验。用户手动验收清单、真实桌面窗口管理器/多显示器/高 DPI、Windows/MSVC、macOS 与旧 Qt GUI 重建仍需在 G06 前完成。实现与未验证项见[第三阶段实施报告](docs/dev/stage_2/5.20261221_gmtools_reconstruction_stage_3_report.md)。

第一阶段在 Linux 完成了四份真实样本验收、文本与 AT2 回读、输出冲突和单位验证，并在隔离的 X11 虚拟显示上核验了当时的 GUI 工作流。SAC 和 miniSEED 的验收范围按版本、字节序及编码单独记录，两者仍为实验性。Windows 验收待完成。[样本清单与 T0–T7 验收记录](docs/validation/GMTOOLS_PHASE1_RESULTS.md)

第二阶段加入文本建议、Profile 与实验性 NIED ASCII 读取。正式波形样本、运行回归和界面操作待验收。PEER VT2/DT2、COSMOS 和 USGS SMC 的调查范围见[第二阶段样本与开发记录](docs/validation/GMTOOLS_PHASE2_RESULTS.md)。

第三阶段的运行证据、样本来源与待验收范围见[第三阶段验收记录](docs/validation/GMTOOLS_PHASE3_RESULTS.md)。实施范围见[第三阶段开发文档](docs/5.GMTOOLS_PHASE3_DEVELOPMENT.md)。

第四阶段加入界面国际化、程序设置、转换预设与顺序批量转换。实施范围见[第四阶段开发文档](docs/6.GMTOOLS_PHASE4_DEVELOPMENT.md)，当前构建、运行与未完成项见[第四阶段验收记录](docs/validation/GMTOOLS_PHASE4_RESULTS.md)。

第五阶段加入时域统计、强度指标、频谱与反应谱，以及 GUI 数据分析窗口和 `analyze` 命令；同时修复多通道发布、通道筛选、预设事务化等遗留问题。实施范围见[第五阶段开发文档](docs/7.GMTOOLS_PHASE5_DEVELOPMENT.md)，当前构建、运行与未完成项见[第五阶段验收记录](docs/validation/GMTOOLS_PHASE5_RESULTS.md)，算法来源与许可见[分析算法来源](docs/analysis_sources.md)。

第八阶段对已有能力做收尾优化：统一绘图坐标范围与交互、重写可见区间抽稀、增加图例显隐与双图比较、按需异步计算频谱、显式截取模式与单截止频率参数、多通道处理、处理历史归档与执行报告/侧车文件。实施范围见[第八阶段开发文档](docs/10.GMTOOLS_PHASE8_DEVELOPMENT.md)，运行与未完成项见[第八阶段验收记录](docs/validation/GMTOOLS_PHASE8_RESULTS.md)。

第七阶段加入基础信号处理：时程截取、去均值、线性去趋势、Butterworth 滤波、积分、微分、基础重采样、处理配方、独立处理窗口与 `process` 命令，并修复对数轴范围、对数平移、Welch 段长、非有限结果、显式通道优先等遗留问题。实施范围见[第七阶段开发文档](docs/9.GMTOOLS_PHASE7_DEVELOPMENT.md)，当前构建、运行与未完成项见[第七阶段验收记录](docs/validation/GMTOOLS_PHASE7_RESULTS.md)，算法来源与许可见[处理算法来源](docs/processing_sources.md)。

第六阶段恢复标准 miniSEED 的默认构建（源码回退、缓存与显式 SDK），补齐分析导出保护、强度指标分段可用性、PSD-only Welch、反应谱网格校验与取消检查点，并重写分析与绘图的范围约束、交互、抽稀与刻度。实施范围见[第六阶段开发文档](docs/8.GMTOOLS_PHASE6_DEVELOPMENT.md)，当前构建、运行与未完成项见[第六阶段验收记录](docs/validation/GMTOOLS_PHASE6_RESULTS.md)。

### 本地复核

使用 Python 3.9+ 和已构建的 CLI。输出目录须为新目录，每次运行请更换名称。

```sh
python3 scripts/verify_core_formats.py --gmtools build/linux/x86_64/release/gmtools \
  --examples example --output build/phase3-closeout/check-01
```

脚本用标准库独立读取 Helena、Trinidad 和 SAC，并核对 v1 兼容性与数值历史。安装可选的 ObsPy 后可比对花莲记录。追加 `--modified "/path/to/WH.XY001-2024-01-01-15-15-00.mseed"` 可核查武汉样本的哈希与分段时间，安装 ObsPy 后还可独立解压比对标定值。每项分别报告 `PASS`、`FAIL` 或 `SKIPPED`。断言失败返回非零，CLI 输出保存在新目录的 `commands.log`。本次收尾的执行状态单独记录。[核验脚本](scripts/verify_core_formats.py) · [验收状态](docs/validation/GMTOOLS_PHASE3_RESULTS.md#收尾修复)

### 示例数据来源

`example/` 中的四份波形由用户提供，首次入库于 `ce14599`。Helena 头段署名 PEER NGA，Trinidad 头段署名 PEER Strong Motion Database。台湾 SAC 的头段标识为 TW.5AFCD.00.HNZ，花莲 miniSEED 为 CB.TAPBA 的 28 个通道，这两份文件的提供机构待确认。仓库中未找到四份原件的下载日期、原始下载链接或再分发授权。对外分发前应由数据提供者确认授权范围。武汉与 PEER VT2/DT2 外部样本按本地提供的文件复核。Modified 解码器移植自 REST data，其 MIT 许可适用于相应代码。第五阶段的分析算法参考 REST 与 MSL 的公开实现后重新编写，未复制其代码；来源提交、参考文件与许可结论见[分析算法来源](docs/analysis_sources.md)。[示例摘要与哈希](docs/validation/GMTOOLS_PHASE1_RESULTS.md#样本清单) · [外部样本和代码版本](docs/validation/GMTOOLS_PHASE3_RESULTS.md#可复核的样本与数值) · [REST data 许可](licenses/REST-data-MIT.txt)
