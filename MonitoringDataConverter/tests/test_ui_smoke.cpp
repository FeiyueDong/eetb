// 无窗口界面冒烟测试：只创建 ImGui/ImPlot 上下文并走一遍界面绘制代码，
// 不创建 GLFW 窗口、不进行渲染或截图，用于捕捉 API 误用和断言。
#include "app.hpp"
#include "ui/ui.hpp"

#include <imgui.h>
#include <implot.h>

#include <filesystem>
#include <functional>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace mdc;
namespace fs = std::filesystem;

bool run_frames(App &app, int frames, const char *label) {
    (void)label;
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280.0f, 860.0f);
    io.DeltaTime = 1.0f / 60.0f;
    io.IniFilename = nullptr;
    io.Fonts->AddFontDefault();
    io.Fonts->Build();
    ui::apply_theme(app);
    for (int frame = 0; frame < frames; ++frame) {
        ImGui::NewFrame();
        ui::draw_ui(app);
        ImGui::Render();
    }
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    return true;
}
} // namespace

int main(int argc, char **argv) {
    const fs::path project_dir = argc > 1 ? fs::path(argv[1]) : fs::current_path();
    const auto dat_path = project_dir / "resource" / "data" / "dat" / "SNFEY052026061400.dat";
    App app;
    try {
        // 1) 未打开文件的主界面
        run_frames(app, 2, "empty");

        // 2) 已打开文件的主界面与三张时程图
        app.data = read_monitor_file(dat_path);
        app.export_settings = app.settings.export_defaults;
        app.recompute_current();
        app.reset_plot_view();
        if (!(app.plot.time_mode && std::abs(app.plot.data_x_min) < 1e-9 &&
              std::abs(app.plot.data_x_max - 3599.99) < 1e-6))
            throw std::runtime_error("plot data range not initialized");
        if (!(app.plot.x_min == app.plot.data_x_min && app.plot.x_max == app.plot.data_x_max))
            throw std::runtime_error("plot reset range mismatch");
        app.plot.x_min = 100.0;
        app.plot.x_max = 200.0;
        app.refresh_plot_data_range();
        if (!(app.plot.x_min == 100.0 && app.plot.x_max == 200.0))
            throw std::runtime_error("plot zoom range changed without data range change");
        app.recompute_current();
        if (!(app.plot.x_min == 100.0 && app.plot.x_max == 200.0 && app.plot.reset_y))
            throw std::runtime_error("unit/sensitivity change did not preserve x range");
        for (auto &channel : app.data->channels) channel.selected = false;
        app.refresh_plot_data_range();
        if (!(std::abs(app.plot.data_x_min) < 1e-12 &&
              std::abs(app.plot.data_x_max - 1.0) < 1e-12))
            throw std::runtime_error("empty selection did not use placeholder range");
        for (auto &channel : app.data->channels) channel.selected = true;
        app.reset_plot_view();
        app.status_message = "界面冒烟测试";
        run_frames(app, 3, "main");

        // 3) 导出弹窗
        ui::open_export_dialog(app);
        app.reset_plot_view();
        run_frames(app, 2, "export");
        app.export_dialog_open = false;

        // 4) 批量转换弹窗
        ui::ensure_batch_config(app);
        app.batch_files = {dat_path};
        app.batch_marked = {false};
        app.batch_config.output_directory = (fs::current_path() / "batch-smoke-out").string();
        app.batch_dialog_open = true;
        run_frames(app, 2, "batch");
        app.batch_dialog_open = false;

        // 5) 设置弹窗
        app.settings_draft = app.settings;
        app.settings_dialog_open = true;
        run_frames(app, 2, "settings");
        app.settings_dialog_open = false;

        // 6) 文件详细信息弹窗
        app.file_details_open = true;
        run_frames(app, 2, "details");
        app.file_details_open = false;

        // 7) 当前文件参数弹窗
        ui::open_current_params_dialog(app);
        run_frames(app, 2, "params");
        app.current_params_open = false;
        app.current_params.active = false;

        // 8) 错误提示弹窗
        app.open_error("界面冒烟测试错误", "用于验证错误弹窗绘制的示例消息。");
        run_frames(app, 2, "error");

        std::cout << "UI SMOKE PASS\n";
    } catch (const std::exception &e) {
        std::cerr << "UI SMOKE FAIL: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
