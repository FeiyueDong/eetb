# 第三方组件与许可记录

GMTools 直接使用下列组件。各组件保留其原始版权与许可声明；通过 xmake 获取的组件在构建产物中随对应上游包分发，发布时需要与下列声明一并分发。

| 组件 | 版本/获取方式 | 用途 | 许可 | 来源 |
| --- | --- | --- | --- | --- |
| Dear ImGui | 1.91.9，xmake 包 `imgui`（GLFW + OpenGL3 后端） | 新版 ImGui GUI 界面 | MIT | <https://github.com/ocornut/imgui> |
| ImPlot | 0.16，源码保存在 `third_party/implot/` | 新版时程绘图 | MIT，Copyright (c) 2020 Evan Pezent | <https://github.com/epezent/implot>；许可全文见 `third_party/implot/LICENSE.txt` |
| GLFW | 3.4，xmake 包 `glfw` | 窗口、OpenGL 上下文、输入与拖放 | zlib/libpng | <https://github.com/glfw/glfw> |
| Native File Dialog Extended | 1.4.1，本地 xmake 包定义 `xmake/packages/n/nfd.lua` | 原生打开/保存/目录选择 | zlib | <https://github.com/btzy/nativefiledialog-extended> |
| nlohmann/json | 3.x，xmake 包 `nlohmann_json` | 配置、Profile、预设与验收 JSON | MIT | <https://github.com/nlohmann/json> |
| EarthScope libmseed | 3.5.3，系统包或 xmake 固定版本源码包 | 标准 miniSEED 2/3 适配 | Apache-2.0 | <https://github.com/EarthScope/libmseed> |
| Eigen | 3.3 或更新 3.x，系统包 | 频谱与反应谱数值计算 | MPL-2.0 | <https://eigen.tuxfamily.org/> |
| REST 数据读取模块 | 参考实现，非链接依赖 | Modified miniSEED Steim-2 读取逻辑参考 | MIT，Copyright (c) 2026 Sisyphus | <https://github.com/FeiyueDong/rest>；许可见 `licenses/REST-data-MIT.txt` |

ImPlot 源文件与 NFD 本地包定义参考了同仓库 `MDConvert`（更名前为 `MonitoringDataConverter`）中已验证的版本组合，未建立对 `MDConvert` 的编译依赖。GMTools 的核心模型、CLI 与旧 Qt GUI 不在本文件的第三方 GUI 依赖范围内；旧 Qt GUI 的 Qt 6 许可遵循其 SDK 分发条款。
