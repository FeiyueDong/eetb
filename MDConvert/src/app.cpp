#include "app.hpp"

#include "ui/ui.hpp"
#include "writers/text.hpp"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <implot.h>

#if defined(_WIN32)
// Windows SDK 的 <GL/gl.h> 依赖 WINGDIAPI/APIENTRY；GLFW 3.4 会在头文件末尾撤销它
// 为此临时定义的 WINGDIAPI。在包含 GLFW 之前先包含 <windows.h>，让 <GL/gl.h>
// 所需的宏由 Windows SDK 提供，同时也避免 APIENTRY 被 GLFW 重复定义。
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <GLFW/glfw3.h>
#include <nfd.h>

#if defined(__APPLE__)
#include <OpenGL/gl3.h>
#else
#include <GL/gl.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
#include <map>
#include <system_error>

namespace mdc {
namespace {

void glfw_error_callback(int code, const char *description) {
    std::cerr << "GLFW 错误 " << code << ": " << (description ? description : "") << '\n';
}

std::string find_cjk_font() {
    const std::vector<std::string> candidates = {
#ifdef _WIN32
        "C:/Windows/Fonts/msyh.ttc",
        "C:/Windows/Fonts/msyh.ttf",
        "C:/Windows/Fonts/simhei.ttf",
        "C:/Windows/Fonts/simsun.ttc",
        "C:/Windows/Fonts/Deng.ttf",
        "C:/Windows/Fonts/NotoSansCJK-Regular.ttc",
#else
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/wenquanyi/wqy-zenhei/wqy-zenhei.ttc",
        "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Light.ttc",
#endif
    };
    for (const auto &candidate : candidates) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(candidate, ec)) return candidate;
    }
    return {};
}

std::string join_errors(const std::vector<std::string> &errors) {
    std::string text;
    for (std::size_t i = 0; i < errors.size(); ++i) {
        if (i) text += "；";
        text += errors[i];
    }
    return text;
}

std::string filename_utf8(const std::filesystem::path &path) {
    return path_to_utf8(path.filename());
}

void recompute_batch_counts(BatchState &state) {
    std::size_t processed = 0;
    std::size_t succeeded = 0;
    std::size_t failed = 0;
    std::size_t skipped = 0;
    std::size_t invalid_files = 0;
    std::size_t invalid_values = 0;
    for (const auto &item : state.items) {
        switch (item.status) {
            case BatchStatus::Succeeded:
                ++processed;
                ++succeeded;
                if (item.invalid_replaced > 0) {
                    ++invalid_files;
                    invalid_values += item.invalid_replaced;
                }
                break;
            case BatchStatus::Failed: ++processed; ++failed; break;
            case BatchStatus::Skipped: ++processed; ++skipped; break;
            default: break;
        }
    }
    state.processed.store(processed);
    state.succeeded.store(succeeded);
    state.failed.store(failed);
    state.skipped.store(skipped);
    state.invalid_files.store(invalid_files);
    state.invalid_values.store(invalid_values);
}

void glfw_drop_callback(GLFWwindow *window, int count, const char **paths) {
    auto *app = static_cast<App *>(glfwGetWindowUserPointer(window));
    if (!app) return;
    for (int i = 0; i < count; ++i) {
        if (paths && paths[i]) app->dropped_paths.emplace_back(paths[i]);
    }
}

void glfw_window_size_callback(GLFWwindow *window, int width, int height) {
    auto *app = static_cast<App *>(glfwGetWindowUserPointer(window));
    if (!app || !window) return;
    if (glfwGetWindowAttrib(window, GLFW_MAXIMIZED) == GLFW_TRUE) return;
    if (glfwGetWindowAttrib(window, GLFW_ICONIFIED) == GLFW_TRUE) return;
    if (width < 900 || height < 600) return;
    app->settings.window_width = width;
    app->settings.window_height = height;
}

} // namespace

bool App::init() {
    settings = load_settings_with_legacy(settings_file_path(), legacy_settings_file_path(),
                                         settings_warnings);
    std::error_code directory_ec;
    std::filesystem::create_directories(config_directory(), directory_ec);
    export_settings = settings.export_defaults;
    batch_config.export_settings = settings.export_defaults;
    batch_config.overwrite = settings.batch_overwrite;
    batch_config.output_directory = settings.last_output_dir;

    glfwSetErrorCallback(glfw_error_callback);
    if (!glfwInit()) {
        std::cerr << "无法初始化 GLFW\n";
        return false;
    }
#if defined(__APPLE__)
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    glsl_version = "#version 150";
#else
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    glsl_version = "#version 130";
#endif
    int initial_width = settings.window_width;
    int initial_height = settings.window_height;
    if (GLFWmonitor *monitor = glfwGetPrimaryMonitor()) {
        int work_x = 0;
        int work_y = 0;
        int work_width = 0;
        int work_height = 0;
        glfwGetMonitorWorkarea(monitor, &work_x, &work_y, &work_width, &work_height);
        if (work_width > 0 && work_height > 0) {
            // 普通窗口恢复尺寸沿用上次保存值；仅当旧配置过大时按可用工作区收缩，
            // 留出边距，避免恢复后几乎占满屏幕。
            constexpr int kMargin = 80;
            const int max_width = std::max(900, work_width - kMargin);
            const int max_height = std::max(600, work_height - kMargin);
            initial_width = std::clamp(initial_width, 900, max_width);
            initial_height = std::clamp(initial_height, 600, max_height);
        }
    }
    settings.window_width = initial_width;
    settings.window_height = initial_height;
    glfwWindowHint(GLFW_MAXIMIZED, GLFW_TRUE);
    window = glfwCreateWindow(initial_width, initial_height,
                              "MDConvert", nullptr, nullptr);
    if (!window) {
        std::cerr << "无法创建窗口（请确认图形环境/OpenGL 可用）\n";
        glfwTerminate();
        return false;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    glfwSetWindowSizeLimits(window, 900, 600, GLFW_DONT_CARE, GLFW_DONT_CARE);
    glfwSetWindowUserPointer(window, this);
    glfwSetDropCallback(window, glfw_drop_callback);
    glfwSetWindowSizeCallback(window, glfw_window_size_callback);

    const nfdresult_t nfd_result = NFD_Init();
    nfd_ready = nfd_result == NFD_OKAY;
    if (!nfd_ready) {
        settings_warnings.push_back(std::string("原生文件对话框初始化失败: ") +
                                    (NFD_GetError() ? NFD_GetError() : "未知错误"));
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    static std::string ini_path = path_to_utf8(imgui_ini_path());
    io.IniFilename = ini_path.c_str();

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl_version.c_str());
    ui::apply_theme(*this);
    style_dirty = false;
    rebuild_fonts();

    status_message = "请打开文件，或将文件拖放到窗口";
    if (!settings_warnings.empty())
        status_message = "配置加载提示：" + settings_warnings.front();
    return true;
}

bool App::rebuild_fonts() {
    ImGuiIO &io = ImGui::GetIO();
    // 首次创建字体图集时不能销毁尚不存在的纹理；后续修改字体比例时，
    // 下一次 NewFrame 会按 ImGui 后端约定重新创建字体纹理。
    if (io.Fonts->IsBuilt()) {
        ImGui_ImplOpenGL3_DestroyFontsTexture();
        io.Fonts->Clear();
    }
    font_path = find_cjk_font();
    ImFont *font = nullptr;
    if (!font_path.empty()) {
        font = io.Fonts->AddFontFromFileTTF(font_path.c_str(), 18.0f * settings.font_scale,
                                            nullptr, io.Fonts->GetGlyphRangesChineseFull());
    }
    if (!font) {
        font = io.Fonts->AddFontDefault();
        if (font_path.empty()) {
            const std::string warning = "未找到中文字体，界面中文可能显示为方框；可安装 Noto Sans CJK 或文泉驿字体";
            if (std::find(settings_warnings.begin(), settings_warnings.end(), warning) ==
                settings_warnings.end())
                settings_warnings.push_back(warning);
        } else {
            settings_warnings.push_back("中文字体加载失败: " + font_path);
        }
    }
    io.FontDefault = font;
    return true;
}

void App::join_worker() {
    if (worker.joinable()) worker.join();
    worker_done.store(true);
}

bool App::batch_running() const {
    return task_kind == TaskKind::Batch && !worker_done.load();
}

void App::open_error(const std::string &title, const std::string &message) {
    error_title = title;
    error_message = message;
    error_modal_requested = true;
}

void App::start_read(const std::filesystem::path &path) {
    if (busy()) {
        status_message = "当前有任务正在执行，请稍后再打开文件";
        return;
    }
    if (worker.joinable() && worker_done.load()) join_worker();
    auto result = std::make_shared<ReadJobResult>();
    result->path = path;
    const auto options = make_read_options(settings, read_format);
    task_kind = TaskKind::Reading;
    worker_done.store(false);
    read_result = result;
    status_message = "正在读取 " + filename_utf8(path) + " ...";
    worker = std::jthread([this, path, options, result](std::stop_token) {
        try {
            result->data = read_monitor_file(path, options);
            result->ok = true;
        } catch (const std::exception &e) {
            result->error = e.what();
        } catch (...) {
            result->error = "未知读取错误";
        }
        worker_done.store(true);
    });
}

void App::start_export(const std::filesystem::path &target) {
    if (busy()) {
        status_message = "当前有任务正在执行，请稍后再导出";
        return;
    }
    if (!data) {
        open_error("导出失败", "当前没有已打开的文件");
        return;
    }
    auto settings_copy = export_settings;
    const auto plan = plan_export(*data, settings_copy);
    if (!plan.ok) {
        open_error("导出失败", join_errors(plan.errors));
        return;
    }
    std::error_code ec;
    if (std::filesystem::exists(target, ec) && !settings_copy.overwrite) {
        open_error("导出失败", "目标文件已存在，默认不覆盖: " + path_to_utf8(target));
        return;
    }
    if (same_file_path(data->source, target)) {
        open_error("导出失败", "拒绝覆盖源文件: " + path_to_utf8(data->source));
        return;
    }
    if (worker.joinable() && worker_done.load()) join_worker();
    auto snapshot = std::make_shared<MonitorData>(*data);
    auto result = std::make_shared<ExportJobResult>();
    result->target = target;
    task_kind = TaskKind::Exporting;
    worker_done.store(false);
    export_result = result;
    status_message = "正在导出 " + path_to_utf8(target) + " ...";
    worker = std::jthread([this, snapshot, settings_copy, target, result](std::stop_token) {
        try {
            std::string error;
            std::size_t replaced = 0;
            result->ok = write_text_export(*snapshot, settings_copy, target, error, &replaced);
            result->error = error;
            result->invalid_replaced = result->ok ? replaced : 0;
        } catch (const std::exception &e) {
            result->error = e.what();
        } catch (...) {
            result->error = "未知导出错误";
        }
        worker_done.store(true);
    });
}

void App::start_batch() {
    if (busy()) {
        status_message = "当前有任务正在执行，请稍后再开始批量转换";
        return;
    }
    if (batch_files.empty()) {
        open_error("批量转换", "文件列表为空，请先添加文件或目录");
        return;
    }
    if (const auto naming_error = validate_batch_naming(batch_config.naming)) {
        open_error("批量转换", *naming_error);
        return;
    }
    if (batch_config.output_directory.empty()) {
        open_error("批量转换", "请先选择输出目录");
        return;
    }
    const auto output_dir = path_from_utf8(batch_config.output_directory);
    std::error_code ec;
    if (std::filesystem::exists(output_dir, ec) && !std::filesystem::is_directory(output_dir, ec)) {
        open_error("批量转换", "输出路径不是目录: " + batch_config.output_directory);
        return;
    }
    std::filesystem::create_directories(output_dir, ec);
    if (ec) {
        open_error("批量转换", "无法创建输出目录: " + batch_config.output_directory + "（" + ec.message() + "）");
        return;
    }
    if (worker.joinable() && worker_done.load()) join_worker();

    BatchJobOptions options;
    options.inputs = batch_files;
    options.output_directory = output_dir;
    options.input_format = batch_config.input_format;
    options.export_settings = batch_config.export_settings;
    options.naming = batch_config.naming;
    options.overwrite = batch_config.overwrite;
    options.read_options = make_read_options(settings, batch_config.input_format);

    auto state = std::make_shared<BatchState>();
    state->items = plan_batch_items(options);
    state->running.store(true);
    state->stop_requested.store(false);
    batch_state = state;
    task_kind = TaskKind::Batch;
    worker_done.store(false);
    status_message = "正在批量转换...";
    const BatchJobOptions worker_options = options;
    worker = std::jthread([this, state, worker_options](std::stop_token stop) {
        std::vector<BatchItem> local_items;
        {
            std::lock_guard lock(state->mutex);
            local_items = state->items;
        }
        const auto on_update = [this, state](std::size_t index, const BatchItem &item) {
            std::lock_guard lock(state->mutex);
            if (index < state->items.size()) state->items[index] = item;
            if (item.status == BatchStatus::Running)
                state->current_file = filename_utf8(item.input);
            recompute_batch_counts(*state);
        };
        try {
            run_batch_job(worker_options, local_items, stop, on_update);
        } catch (const std::exception &e) {
            for (auto &entry : local_items) {
                if (entry.status == BatchStatus::Pending || entry.status == BatchStatus::Running) {
                    entry.status = BatchStatus::Failed;
                    entry.message = std::string("批量任务异常终止: ") + e.what();
                }
            }
        } catch (...) {
            for (auto &entry : local_items) {
                if (entry.status == BatchStatus::Pending || entry.status == BatchStatus::Running) {
                    entry.status = BatchStatus::Failed;
                    entry.message = "批量任务异常终止";
                }
            }
        }
        {
            std::lock_guard lock(state->mutex);
            state->items = local_items;
            state->current_file.clear();
            recompute_batch_counts(*state);
        }
        state->running.store(false);
        worker_done.store(true);
    });
}

void App::request_stop() {
    if (task_kind == TaskKind::Batch) {
        if (worker.joinable()) worker.request_stop();
        if (batch_state) batch_state->stop_requested.store(true);
        status_message = "正在停止批量转换：等待当前文件安全结束...";
    }
}

void App::recompute_current() {
    if (!data) return;
    recompute_conversion(*data, export_settings.unit);
    // 版本号变化会使绘图缓存失效；纵轴需要按新的数量级重新适配，
    // 横轴范围在数据范围未变化时保持不变。
    plot.reset_y = true;
}

bool App::compute_plot_data_range(double &x_min, double &x_max, bool &time_mode) const {
    x_min = 0.0;
    x_max = 1.0;
    time_mode = true;
    if (!data) return false;
    bool any_selected = false;
    for (const auto &channel : data->channels) {
        if (!channel.selected) continue;
        any_selected = true;
        if (!channel.sample_rate || !std::isfinite(*channel.sample_rate) ||
            *channel.sample_rate <= 0.0)
            time_mode = false;
    }
    if (!any_selected) return false;

    double minimum = std::numeric_limits<double>::infinity();
    double maximum = -std::numeric_limits<double>::infinity();
    double padding = 0.5;
    if (time_mode) {
        double rate = 0.0;
        for (const auto &channel : data->channels) {
            if (!channel.selected) continue;
            const double fs = *channel.sample_rate;
            if (rate <= 0.0) rate = fs;
            for (const auto &segment : channel.segments) {
                if (segment.count == 0) continue;
                double base = static_cast<double>(segment.offset) / fs;
                if (segment.start) {
                    if (data->origin)
                        base = std::chrono::duration<double>(*segment.start - *data->origin).count();
                    else
                        base = std::chrono::duration<double>(segment.start->time_since_epoch()).count();
                }
                const double end = base + static_cast<double>(segment.count - 1) / fs;
                minimum = std::min(minimum, base);
                maximum = std::max(maximum, end);
            }
        }
        if (rate > 0.0) padding = 0.5 / rate;
    } else {
        bool any_samples = false;
        for (const auto &channel : data->channels) {
            if (!channel.selected || channel.display_samples.empty()) continue;
            any_samples = true;
            const double last = static_cast<double>(channel.display_samples.size() - 1);
            minimum = std::min(minimum, 0.0);
            maximum = std::max(maximum, last);
        }
        if (!any_samples) return false;
    }
    if (!std::isfinite(minimum) || !std::isfinite(maximum)) return false;
    if (maximum <= minimum) {
        const double center = minimum;
        minimum = center - padding;
        maximum = center + padding;
        if (maximum <= minimum) maximum = minimum + 1.0;
    }
    x_min = minimum;
    x_max = maximum;
    return true;
}

void App::reset_plot_view() {
    plot.need_reset = true;
    plot.reset_y = true;
    for (auto &cache : plot.cache) cache = PlotCache{};
    double x_min = 0.0;
    double x_max = 1.0;
    bool time_mode = true;
    compute_plot_data_range(x_min, x_max, time_mode);
    plot.time_mode = time_mode;
    plot.data_x_min = x_min;
    plot.data_x_max = x_max;
    plot.x_min = x_min;
    plot.x_max = x_max;
}

void App::refresh_plot_data_range() {
    if (!data) {
        reset_plot_view();
        return;
    }
    double minimum = 0.0;
    double maximum = 1.0;
    bool time_mode = true;
    compute_plot_data_range(minimum, maximum, time_mode);
    const bool mode_changed = time_mode != plot.time_mode;
    const double old_min = plot.x_min;
    const double old_max = plot.x_max;
    const double old_tolerance = std::max(
        1e-12, (plot.data_x_max - plot.data_x_min) * 1e-9);
    const bool was_showing_full_range = old_min <= plot.data_x_min + old_tolerance &&
                                        old_max >= plot.data_x_max - old_tolerance;
    plot.data_x_min = minimum;
    plot.data_x_max = maximum;
    plot.time_mode = time_mode;
    if (mode_changed || was_showing_full_range) {
        plot.x_min = minimum;
        plot.x_max = maximum;
        plot.need_reset = true;
    } else {
        double new_min = std::clamp(old_min, minimum, maximum);
        double new_max = std::clamp(old_max, minimum, maximum);
        if (!(new_max > new_min)) {
            new_min = minimum;
            new_max = maximum;
        }
        if (new_min != old_min || new_max != old_max) {
            plot.x_min = new_min;
            plot.x_max = new_max;
            plot.need_reset = true;
        }
    }
    plot.reset_y = true;
}

void App::poll_tasks() {
    if (task_kind == TaskKind::None) return;
    if (worker.joinable() && !worker_done.load()) return;
    join_worker();
    if (task_kind == TaskKind::Reading) {
        auto result = std::move(read_result);
        if (result && result->ok) {
            data = std::move(result->data);
            file_details_open = false;
            current_params_open = false;
            current_params = CurrentParamsDraft{};
            export_settings = settings.export_defaults;
            export_settings.overwrite = false;
            recompute_conversion(*data, export_settings.unit);
            refresh_origin(*data);
            reset_plot_view();
            const auto parent = result->path.parent_path();
            settings.last_input_dir = path_to_utf8(parent.empty() ? std::filesystem::path(".") : parent);
            status_message = "已读取: " + filename_utf8(result->path) + "（" +
                             std::string(format_name(data->format)) + "，" +
                             std::to_string(data->channels.size()) + " 通道）";
            if (!data->warnings.empty())
                status_message += "；原始读取提示 " + std::to_string(data->warnings.size()) +
                                  " 条（详见详细信息）";
        } else {
            const std::string error = result ? result->error : "未知错误";
            open_error("读取失败", error);
            status_message = "读取失败: " + filename_utf8(result ? result->path : std::filesystem::path());
        }
        read_result.reset();
    } else if (task_kind == TaskKind::Exporting) {
        auto result = std::move(export_result);
        if (result && result->ok) {
            status_message = "已导出: " + path_to_utf8(result->target);
            if (result->invalid_replaced > 0) {
                status_message += "（替换 " + std::to_string(result->invalid_replaced) +
                                  " 个异常单元格）";
            }
            const auto parent = result->target.parent_path();
            settings.last_output_dir = path_to_utf8(parent.empty() ? std::filesystem::path(".") : parent);
            export_dialog_open = false;
            export_settings.overwrite = false;
        } else {
            const std::string error = result ? result->error : "未知错误";
            open_error("导出失败", error);
            status_message = "导出失败";
        }
        export_result.reset();
    } else if (task_kind == TaskKind::Batch) {
        if (batch_state) {
            const auto succeeded = batch_state->succeeded.load();
            const auto failed = batch_state->failed.load();
            const auto skipped = batch_state->skipped.load();
            const auto invalid_files = batch_state->invalid_files.load();
            const auto invalid_values = batch_state->invalid_values.load();
            const auto processed = batch_state->processed.load();
            const auto total = batch_state->items.size();
            const auto not_run = total > processed ? total - processed : 0;
            const bool stopped = batch_state->stop_requested.load();
            status_message = std::string(stopped ? "批量转换已停止" : "批量转换完成") + "：成功 " +
                             std::to_string(succeeded) + "，失败 " + std::to_string(failed) +
                             "，跳过 " + std::to_string(skipped) + "，未执行 " +
                             std::to_string(not_run);
            if (invalid_files > 0) {
                status_message += "；含异常值并已转换 " + std::to_string(invalid_files) +
                                  " 个文件，替换 " + std::to_string(invalid_values) +
                                  " 个数值单元格";
            }
            // 替换许可属于单次任务：下一次批量任务不会自动沿用本次的 NaN/0 选择。
            batch_config.export_settings.invalid_policy = InvalidSamplePolicy::Reject;
        }
        task_kind = TaskKind::None;
        worker_done.store(true);
        return;
    }
    task_kind = TaskKind::None;
    worker_done.store(true);
}

int App::run() {
    while (!glfwWindowShouldClose(window)) {
        const double wait_seconds = busy() ? 0.016 : 0.05;
        glfwWaitEventsTimeout(wait_seconds);
        poll_tasks();

        if (!dropped_paths.empty()) {
            const auto first = path_from_utf8(dropped_paths.front());
            dropped_paths.clear();
            if (!busy()) {
                start_read(first);
            } else {
                status_message = "当前有任务正在执行，已忽略拖放的文件";
            }
        }
        if (fonts_dirty) {
            rebuild_fonts();
            fonts_dirty = false;
        }
        if (style_dirty) {
            ui::apply_theme(*this);
            style_dirty = false;
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ui::draw_ui(*this);
        ImGui::Render();

        int width = 0;
        int height = 0;
        glfwGetFramebufferSize(window, &width, &height);
        glViewport(0, 0, width, height);
        if (settings.dark_theme)
            glClearColor(0.10f, 0.11f, 0.13f, 1.0f);
        else
            glClearColor(0.94f, 0.95f, 0.97f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }
    shutdown();
    return 0;
}

void App::shutdown() {
    if (shutdown_done) return;
    shutdown_done = true;
    if (worker.joinable()) {
        worker.request_stop();
        if (batch_state) batch_state->stop_requested.store(true);
        worker.join();
    }
    worker_done.store(true);
    task_kind = TaskKind::None;
    // 窗口尺寸由普通状态下的尺寸回调持续记录；退出时不再读取当前尺寸，
    // 避免最大化/最小化状态覆盖最近一次有效的普通窗口尺寸。
    std::string error;
    save_settings(settings_file_path(), settings, error);
    if (!error.empty()) std::cerr << error << '\n';
    if (nfd_ready) {
        NFD_Quit();
        nfd_ready = false;
    }
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    if (window) {
        glfwDestroyWindow(window);
        window = nullptr;
        glfwTerminate();
    }
}

} // namespace mdc
