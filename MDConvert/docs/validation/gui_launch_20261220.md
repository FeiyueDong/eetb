# GUI 启动验证（2026-12-20）

## 环境

- Linux x86_64，主机桌面为 KDE Wayland，Xwayland 提供 X11 display `:1`；
- 当前工具执行环境默认未导出 `DISPLAY`，直接运行 `xmake run monitoring_data_converter` 会报：
  `GLFW 错误 65550: X11: The DISPLAY environment variable is missing`；
- 使用主机 Xwayland 环境并强制 Mesa GLX 驱动后启动（本机 NVIDIA GLX 在 Xwayland 下创建上下文失败）：

```bash
cd MonitoringDataConverter
DISPLAY=:1 XAUTHORITY=/run/user/1000/xauth_lQEOPU XDG_RUNTIME_DIR=/run/user/1000 \
  __GLX_VENDOR_LIBRARY_NAME=mesa \
  XMAKE_CONFIGDIR="$PWD/.xmake" XMAKE_GLOBALDIR="$PWD/.xmake-global" \
  xmake run monitoring_data_converter
```

## 结果

- 进程持续运行；X11 客户端列表出现窗口 `MonitoringDataConverter`（标题、WM_CLASS 一致），窗口大小 1280 × 860。
- 抓取窗口内容（`import -window <window-id>`）确认实际 OpenGL/ImGui/ImPlot 窗口已绘制：
  工具栏（打开文件、导出数据、批量转换、设置、重置视图、读取格式）、文件信息区提示、EW/NS/UD 三个占位图区域和底部状态栏，中文字体显示正常。
- 截图：[gui_launch_empty_20261220.png](gui_launch_empty_20261220.png)。

```text
![初始界面](gui_launch_empty_20261220.png)
```

## 尚未验证

- 本次只确认了真实窗口启动和空状态主界面绘制；鼠标点击、拖放、原生文件对话框和加载数据后的实际屏幕效果未完成自动化验证（主机桌面输入注入不可靠，未继续干扰桌面）。数据加载后的界面绘制代码已由 `mdc_ui_smoke` 在无窗口上下文中覆盖，核心读取/绘图数据已由 `mdc_tests` 覆盖，但不等同于人工视觉检查。
- 未在 Windows 上启动验证。
