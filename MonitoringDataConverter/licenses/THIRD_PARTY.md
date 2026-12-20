# 第三方组件与许可声明

本项目只直接使用下列组件；xmake 负责下载/构建固定版本（ImPlot 随仓库保存）。各组件保留其原始许可与版权声明。

| 组件 | 版本 | 用途 | 许可 | 来源 |
| --- | --- | --- | --- | --- |
| REST 数据模块读取器 | REST 开发分支（数据模块 `rest_data`） | DAT / Modified mSEED / TDMS 读取逻辑参考与适配 | MIT，Copyright (c) 2026 Sisyphus | <https://github.com/FeiyueDong/rest>；项目内许可全文见 `licenses/REST-data-MIT.txt` |
| GMTools Modified mSEED 读取器 | 本仓库 `GMTools/src/formats/modified_mseed.cpp` | Steim-2 解码与时间连续性处理参考 | 与本仓库既有许可一致 | 本仓库 `GMTools/` |
| Dear ImGui | v1.91.9 | 即时模式界面与 GLFW/OpenGL3 后端 | MIT | <https://github.com/ocornut/imgui> |
| ImPlot | v0.16 | 时程绘图 | MIT，Copyright (c) 2020 Evan Pezent | <https://github.com/epezent/implot>；许可全文见 `third_party/implot/LICENSE.txt` |
| GLFW | 3.4 | 窗口、OpenGL 上下文和输入 | zlib/libpng | <https://github.com/glfw/glfw> |
| Native File Dialog Extended | v1.4.1 | 原生文件/目录对话框 | zlib | <https://github.com/btzy/nativefiledialog-extended> |
| nlohmann/json | 3.12.0 | 配置 JSON 读写 | MIT | <https://github.com/nlohmann/json> |

REST 数据模块的保留声明：

```text
MIT License

Copyright (c) 2026 Sisyphus

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

测试夹具 `tests/fixtures/sit_1s.dat` 来自 REST 数据模块测试夹具，许可同上。构建产物中的 ImGui、GLFW、Native File Dialog Extended 和 nlohmann/json 版权声明随对应上游包分发；发布包需与上述声明一并分发。
