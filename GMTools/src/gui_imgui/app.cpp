#include "app.hpp"

#include "common/file_dialog.hpp"
#include "common/format.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"
#include "pages/pages.hpp"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <implot.h>

#if defined(_WIN32)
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
#include <utility>

namespace gmtools::imgui {
namespace {

void glfw_error_callback(int code, const char* description) {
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
        "/usr/share/fonts/truetype/noto/NotoSansCJKp.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttf",
        "/usr/share/fonts/wenquanyi/wqy-zenhei/wqy-zenhei.ttc",
        "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
        "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
        "/usr/share/fonts/opentype/noto/NotoSansCJKsc-Regular.otf",
#endif
    };
    for (const auto& candidate : candidates) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(path_from_utf8(candidate), ec))
            return candidate;
    }
    return {};
}

void glfw_drop_callback(GLFWwindow* window, int count, const char** paths) {
    auto* app = static_cast<App*>(glfwGetWindowUserPointer(window));
    if (!app)
        return;
    for (int i = 0; i < count; ++i)
        if (paths && paths[i])
            app->dropped_paths.emplace_back(paths[i]);
}

void glfw_window_size_callback(GLFWwindow* window, int width, int height) {
    auto* app = static_cast<App*>(glfwGetWindowUserPointer(window));
    if (!app || !window)
        return;
    if (glfwGetWindowAttrib(window, GLFW_MAXIMIZED) == GLFW_TRUE)
        return;
    if (glfwGetWindowAttrib(window, GLFW_ICONIFIED) == GLFW_TRUE)
        return;
    if (width < 900 || height < 600)
        return;
    // 只记录普通窗口尺寸；最大化尺寸不写回普通窗口恢复值。
    app->settings.window_width = width;
    app->settings.window_height = height;
}

std::string file_name_utf8(const std::filesystem::path& path) {
    return path_to_utf8(path.filename());
}

bool has_open_dialog(const App& app) {
    return app.message_modal.open || app.confirm_modal.open || app.parse_dialog.open ||
           app.channel_dialog.open || app.export_dialog.open || app.details_dialog.open ||
           app.settings_dialog.open;
}

double steady_now_seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

} // namespace

App::~App() { shutdown(); }

bool App::init() {
    std::string warning;
    settings = load_settings(warning);
    if (!warning.empty())
        notices.push_back(warning);

    glfwSetErrorCallback(glfw_error_callback);
    if (!glfwInit()) {
        std::cerr << "无法初始化 GLFW，请确认图形环境可用\n";
        return false;
    }
    glfw_ready = true;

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

    int initial_width = std::clamp(settings.window_width, 900, 3840);
    int initial_height = std::clamp(settings.window_height, 600, 2160);
    if (GLFWmonitor* monitor = glfwGetPrimaryMonitor()) {
        int work_x = 0, work_y = 0, work_width = 0, work_height = 0;
        glfwGetMonitorWorkarea(monitor, &work_x, &work_y, &work_width, &work_height);
        if (work_width > 0 && work_height > 0) {
            constexpr int margin = 80;
            initial_width = std::clamp(initial_width, 900, std::max(900, work_width - margin));
            initial_height = std::clamp(initial_height, 600, std::max(600, work_height - margin));
        }
    }
    settings.window_width = initial_width;
    settings.window_height = initial_height;
    glfwWindowHint(GLFW_MAXIMIZED, GLFW_TRUE);
    window = glfwCreateWindow(initial_width, initial_height, "GMTools · 地震动处理与分析工具", nullptr, nullptr);
    if (!window) {
        std::cerr << "无法创建窗口（请确认图形环境/OpenGL 可用）\n";
        glfwTerminate();
        glfw_ready = false;
        return false;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    glfwSetWindowSizeLimits(window, 900, 600, GLFW_DONT_CARE, GLFW_DONT_CARE);
    glfwSetWindowUserPointer(window, this);
    glfwSetDropCallback(window, glfw_drop_callback);
    glfwSetWindowSizeCallback(window, glfw_window_size_callback);

    nfd_ready = NFD_Init() == NFD_OKAY;
    set_file_dialog_available(nfd_ready);
    if (!nfd_ready)
        notices.push_back(std::string{"原生文件对话框初始化失败: "} +
                          (NFD_GetError() ? NFD_GetError() : "未知错误"));

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    imgui_ready = true;
    ImPlot::CreateContext();
    plot_ready = true;
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    io.IniFilename = nullptr;

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    backend_glfw_ready = true;
    ImGui_ImplOpenGL3_Init(glsl_version.c_str());
    backend_opengl_ready = true;
    apply_theme(settings.dark_theme);
    style_dirty = false;

    font_path = find_cjk_font();
    ImFont* font = nullptr;
    if (!font_path.empty()) {
        font = io.Fonts->AddFontFromFileTTF(font_path.c_str(), 18.0f, nullptr,
                                            io.Fonts->GetGlyphRangesChineseFull());
    }
    if (!font) {
        font = io.Fonts->AddFontDefault();
        if (font_path.empty())
            notices.push_back("未找到中文字体，界面中文可能显示为方框；可安装 Noto Sans CJK 或文泉驿字体");
        else
            notices.push_back("中文字体加载失败: " + font_path);
    }
    io.FontDefault = font;

    if (!notices.empty())
        status_message = notices.front();
    else
        status_message = "准备就绪 · 打开或拖入单个地震动记录开始";
    return true;
}

void App::shutdown() {
    if (shutdown_done)
        return;
    shutdown_done = true;
    if (worker.joinable()) {
        worker.request_stop();
        worker.join();
    }
    worker_done.store(true);
    task_kind = TaskKind::None;
    pending_complete = nullptr;
    pending_analysis.clear();
    active_analysis.reset();
    auto_processing_pending = false;
    manual_processing_pending = false;

    if (glfw_ready || window) {
        std::string error;
        AppSettings persisted = settings;
        if (!persisted.remember_directories) {
            persisted.last_input_dir.clear();
            persisted.last_output_dir.clear();
        }
        if (!persisted.remember_export_settings) {
            persisted.export_format = FormatId::Csv;
            persisted.export_unit.reset();
        }
        if (!save_settings(persisted, error))
            std::cerr << error << '\n';
    }
    if (nfd_ready) {
        NFD_Quit();
        nfd_ready = false;
    }
    set_file_dialog_available(false);
    if (backend_opengl_ready) {
        ImGui_ImplOpenGL3_Shutdown();
        backend_opengl_ready = false;
    }
    if (backend_glfw_ready) {
        ImGui_ImplGlfw_Shutdown();
        backend_glfw_ready = false;
    }
    if (plot_ready) {
        ImPlot::DestroyContext();
        plot_ready = false;
    }
    if (imgui_ready) {
        ImGui::DestroyContext();
        imgui_ready = false;
    }
    if (window) {
        glfwDestroyWindow(window);
        window = nullptr;
    }
    if (glfw_ready) {
        glfwTerminate();
        glfw_ready = false;
    }
}

void App::save_settings_now() {
    std::string error;
    AppSettings persisted = settings;
    if (!persisted.remember_directories) {
        persisted.last_input_dir.clear();
        persisted.last_output_dir.clear();
    }
    if (!persisted.remember_export_settings) {
        persisted.export_format = FormatId::Csv;
        persisted.export_unit.reset();
    }
    if (!save_settings(persisted, error))
        notices.push_back(error);
}

void App::apply_theme_setting() {
    apply_theme(settings.dark_theme);
    style_dirty = false;
}

void App::set_status(std::string message) { status_message = std::move(message); }

void App::show_message(std::string title, std::string message, std::string details) {
    message_modal.open = true;
    message_modal.title = std::move(title);
    message_modal.message = std::move(message);
    message_modal.details = std::move(details);
}

void App::ask_confirm(std::string title, std::string message, std::string confirm_label,
                      std::function<void()> on_confirm) {
    confirm_modal.open = true;
    confirm_modal.title = std::move(title);
    confirm_modal.message = std::move(message);
    confirm_modal.confirm_label = std::move(confirm_label);
    confirm_modal.on_confirm = std::move(on_confirm);
}

bool App::confirm_if_unexported(std::function<void()> proceed) {
    if (workspace.record.has_unexported_edits()) {
        ask_confirm("替换当前记录？",
                    "当前记录有尚未随导出写出的通道参数修改。继续将丢弃这些修改；源文件不受影响。",
                    "继续", std::move(proceed));
        return false;
    }
    proceed();
    return true;
}

bool App::start_task(TaskKind kind, std::string label,
                     std::function<void(std::stop_token)> work,
                     std::function<void()> complete,
                     std::optional<AnalysisRequest> analysis,
                     bool automatic_processing) {
    poll_tasks();
    if (busy()) {
        set_status("当前有任务正在执行，请稍后再试");
        return false;
    }
    if (worker.joinable())
        worker.join();
    task_kind = kind;
    task_label = std::move(label);
    task_error.clear();
    pending_complete = std::move(complete);
    active_analysis = analysis;
    processing_task_automatic = automatic_processing;
    task_stop_requested.store(false, std::memory_order_release);
    worker_done.store(false, std::memory_order_release);
    ++task_generation;
    worker = std::jthread([this, work = std::move(work)](std::stop_token stop) {
        try {
            if (work)
                work(stop);
        } catch (const std::exception& problem) {
            task_error = problem.what();
        } catch (...) {
            task_error = "后台任务发生未知异常";
        }
        worker_done.store(true, std::memory_order_release);
        if (window)
            glfwPostEmptyEvent();
    });
    return true;
}

void App::request_cancel_task() {
    if (!busy())
        return;
    task_stop_requested.store(true, std::memory_order_release);
    if (worker.joinable())
        worker.request_stop();
}

void App::poll_tasks() {
    if (task_kind == TaskKind::None)
        return;
    if (!worker_done.load(std::memory_order_acquire))
        return;
    if (worker.joinable())
        worker.join();
    auto complete = std::move(pending_complete);
    pending_complete = nullptr;
    task_kind = TaskKind::None;
    task_label.clear();
    if (complete)
        complete();
    active_analysis.reset();
    processing_task_automatic = false;
    task_stop_requested.store(false, std::memory_order_release);
}

std::vector<std::size_t> App::missing_checked_channels() const {
    const auto& ws = workspace;
    if (!ws.record.valid() || ws.processing.recipe.operations.empty())
        return {};
    std::vector<std::size_t> missing;
    for (const auto channel : ws.checked_channels())
        if (!ws.processing_result_valid(channel - 1))
            missing.push_back(channel);
    return missing;
}

void App::schedule_auto_processing(double delay_seconds) {
    auto& ws = workspace;
    if (!ws.record.valid() || !ws.processing.auto_update ||
        ws.processing.recipe.operations.empty() || missing_checked_channels().empty()) {
        auto_processing_pending = false;
        return;
    }
    auto_processing_pending = true;
    auto_processing_deadline = steady_now_seconds() + delay_seconds;
}

void App::request_manual_processing() {
    auto& ws = workspace;
    if (!ws.record.valid())
        return;
    if (ws.processing.recipe.operations.empty()) {
        set_status("处理配方为空：请先添加至少一个处理步骤。");
        return;
    }
    if (ws.checked_channels().empty()) {
        set_status("没有勾选处理通道；请先在侧栏勾选至少一个通道。");
        return;
    }
    manual_processing_pending = true;
    auto_processing_pending = false;
    service_tasks();
    if (manual_processing_pending)
        set_status("等待当前任务结束后执行处理…");
}

void App::on_recipe_changed() {
    auto& ws = workspace;
    if (!ws.record.valid())
        return;
    ws.mark_recipe_changed();
    manual_processing_pending = false;
    if (task_kind == TaskKind::Process)
        request_cancel_task();
    if (task_kind == TaskKind::Analysis && active_analysis &&
        active_analysis->source == AnalysisSource::Processed)
        request_cancel_task();
    std::erase_if(pending_analysis, [](const AnalysisRequest& request) {
        return request.source == AnalysisSource::Processed;
    });
    if (ws.processing.auto_update && !ws.processing.recipe.operations.empty())
        schedule_auto_processing();
    else
        auto_processing_pending = false;
}

void App::on_channel_edited(bool semantic) {
    if (!semantic)
        return;
    if (task_kind == TaskKind::Analysis && active_analysis &&
        active_analysis->channel == workspace.selection.view_channel)
        request_cancel_task();
    if (workspace.processing.auto_update && !workspace.processing.recipe.operations.empty())
        schedule_auto_processing();
}

void App::on_processing_selection_changed() {
    if (workspace.processing.auto_update && !workspace.processing.recipe.operations.empty())
        schedule_auto_processing(0.20);
}

void App::on_auto_update_toggled(bool enabled) {
    workspace.processing.auto_update = enabled;
    if (!enabled) {
        auto_processing_pending = false;
        if (task_kind == TaskKind::Process && processing_task_automatic)
            request_cancel_task();
        return;
    }
    schedule_auto_processing();
}

void App::clear_pending_background_work() {
    auto_processing_pending = false;
    manual_processing_pending = false;
    pending_analysis.clear();
}

bool App::analysis_request_pending(const AnalysisRequest& request) const {
    const auto& ws = workspace;
    if (request.channel >= ws.record.channel_count())
        return false;
    if (request.source == AnalysisSource::Processed && !ws.processing_result_valid(request.channel))
        return false;
    switch (request.type) {
    case AnalysisTaskType::Spectrum:
        return ws.spectrum_slot_status(request.channel, request.source) ==
               AnalysisSlotStatus::Pending;
    case AnalysisTaskType::ResponseSpectrum:
        return ws.response_slot_status(request.channel, request.source) ==
               AnalysisSlotStatus::Pending;
    case AnalysisTaskType::GroundMotion:
        return ws.ground_motion_slot_status(request.channel, request.source) ==
               AnalysisSlotStatus::Pending;
    }
    return false;
}

void App::ensure_analysis(AnalysisTaskType type, std::size_t channel, AnalysisSource source) {
    auto& ws = workspace;
    if (!ws.record.valid() || channel >= ws.record.channel_count())
        return;
    if (source == AnalysisSource::Processed && !ws.processing_result_valid(channel))
        return;
    AnalysisSlotStatus status = AnalysisSlotStatus::Empty;
    switch (type) {
    case AnalysisTaskType::Spectrum:
        status = ws.spectrum_slot_status(channel, source);
        break;
    case AnalysisTaskType::ResponseSpectrum:
        status = ws.response_slot_status(channel, source);
        break;
    case AnalysisTaskType::GroundMotion:
        status = ws.ground_motion_slot_status(channel, source);
        break;
    }
    if (status != AnalysisSlotStatus::Empty)
        return;
    queue_analysis({type, channel, source});
}

void App::force_analysis(AnalysisTaskType type, std::size_t channel, AnalysisSource source) {
    auto& ws = workspace;
    if (!ws.record.valid() || channel >= ws.record.channel_count())
        return;
    if (source == AnalysisSource::Processed && !ws.processing_result_valid(channel))
        return;
    const AnalysisRequest request{type, channel, source};
    if (active_analysis && active_analysis->type == type && active_analysis->channel == channel &&
        active_analysis->source == source)
        return;
    if (std::ranges::any_of(pending_analysis, [&](const AnalysisRequest& pending) {
            return pending.type == type && pending.channel == channel && pending.source == source;
        }))
        return;
    switch (type) {
    case AnalysisTaskType::Spectrum:
        ws.analysis.spectrum_slot(channel, source) =
            AnalysisSlot<Spectrum, SpectrumOptions>{};
        break;
    case AnalysisTaskType::ResponseSpectrum:
        ws.analysis.response_slot(channel, source) =
            AnalysisSlot<ResponseSpectrum, ResponseSpectrumOptions>{};
        break;
    case AnalysisTaskType::GroundMotion:
        ws.analysis.ground_motion_slot(channel, source) = GroundMotionSlot{};
        break;
    }
    queue_analysis(request);
}

void App::cancel_active_analysis(AnalysisTaskType type) {
    auto& ws = workspace;
    const auto reset_slot = [&ws](const AnalysisRequest& request) {
        if (!ws.record.record || request.channel >= ws.record.channel_count())
            return;
        switch (request.type) {
        case AnalysisTaskType::Spectrum:
            if (request.channel < ws.analysis.spectrum_slots.size())
                ws.analysis.spectrum_slot(request.channel, request.source) =
                    AnalysisSlot<Spectrum, SpectrumOptions>{};
            break;
        case AnalysisTaskType::ResponseSpectrum:
            if (request.channel < ws.analysis.response_slots.size())
                ws.analysis.response_slot(request.channel, request.source) =
                    AnalysisSlot<ResponseSpectrum, ResponseSpectrumOptions>{};
            break;
        case AnalysisTaskType::GroundMotion:
            if (request.channel < ws.analysis.ground_motion_slots.size())
                ws.analysis.ground_motion_slot(request.channel, request.source) =
                    GroundMotionSlot{};
            break;
        }
    };
    std::erase_if(pending_analysis, [&](const AnalysisRequest& request) {
        if (request.type != type)
            return false;
        reset_slot(request);
        return true;
    });
    if (active_analysis && active_analysis->type == type) {
        reset_slot(*active_analysis);
        request_cancel_task();
    }
}

void App::queue_analysis(const AnalysisRequest& request) {
    auto& ws = workspace;
    if (!ws.record.valid() || request.channel >= ws.record.channel_count())
        return;
    if (request.source == AnalysisSource::Processed &&
        !ws.processing_result_valid(request.channel))
        return;
    if (active_analysis && active_analysis->type == request.type &&
        active_analysis->channel == request.channel && active_analysis->source == request.source)
        return;
    if (std::ranges::any_of(pending_analysis, [&](const AnalysisRequest& pending) {
            return pending.type == request.type && pending.channel == request.channel &&
                   pending.source == request.source;
        }))
        return;

    const auto channel_version = ws.record.channel_versions.at(request.channel);
    const auto recipe_version = request.source == AnalysisSource::Processed
                                    ? ws.processing.recipe_version
                                    : 0;
    const auto result_version = request.source == AnalysisSource::Processed
                                    ? ws.processed_result_version(request.channel)
                                    : 0;
    switch (request.type) {
    case AnalysisTaskType::Spectrum: {
        if (ws.spectrum_slot_status(request.channel, request.source) != AnalysisSlotStatus::Empty)
            return;
        auto& slot = ws.analysis.spectrum_slot(request.channel, request.source);
        slot = AnalysisSlot<Spectrum, SpectrumOptions>{};
        slot.status = AnalysisSlotStatus::Pending;
        slot.token = ++analysis_token;
        slot.channel_version = channel_version;
        slot.recipe_version = recipe_version;
        slot.result_version = result_version;
        slot.options = ws.analysis.spectrum_options;
        slot.options.stop = {};
        break;
    }
    case AnalysisTaskType::ResponseSpectrum: {
        if (ws.response_slot_status(request.channel, request.source) != AnalysisSlotStatus::Empty)
            return;
        auto& slot = ws.analysis.response_slot(request.channel, request.source);
        slot = AnalysisSlot<ResponseSpectrum, ResponseSpectrumOptions>{};
        slot.status = AnalysisSlotStatus::Pending;
        slot.token = ++analysis_token;
        slot.channel_version = channel_version;
        slot.recipe_version = recipe_version;
        slot.result_version = result_version;
        slot.options = ws.analysis.response_options;
        slot.options.stop = {};
        break;
    }
    case AnalysisTaskType::GroundMotion: {
        if (ws.ground_motion_slot_status(request.channel, request.source) !=
            AnalysisSlotStatus::Empty)
            return;
        auto& slot = ws.analysis.ground_motion_slot(request.channel, request.source);
        slot = GroundMotionSlot{};
        slot.status = AnalysisSlotStatus::Pending;
        slot.token = ++analysis_token;
        slot.channel_version = channel_version;
        slot.recipe_version = recipe_version;
        slot.result_version = result_version;
        slot.integration = ws.analysis.integration_scheme;
        break;
    }
    }
    pending_analysis.push_back(request);
    service_tasks();
}

bool App::start_processing_task(std::vector<std::size_t> channels, bool automatic) {
    auto& ws = workspace;
    if (busy() || !ws.record.valid() || ws.processing.recipe.operations.empty())
        return false;
    std::sort(channels.begin(), channels.end());
    channels.erase(std::unique(channels.begin(), channels.end()), channels.end());
    channels.erase(std::remove_if(channels.begin(), channels.end(), [&](std::size_t channel) {
                       return channel == 0 || channel > ws.record.channel_count();
                   }),
                   channels.end());
    if (channels.empty())
        return false;

    const std::shared_ptr<const ReadResult> snapshot = ws.record.record;
    const ProcessingRecipe recipe = ws.processing.recipe;
    const auto recipe_version = ws.processing.recipe_version;
    const auto generation = ws.record.generation;
    const auto channel_versions = ws.record.channel_versions;
    auto outcome = std::make_shared<FileProcessingResult>();
    const std::size_t channel_count = channels.size();
    const bool started = start_task(
        TaskKind::Process, "正在处理 " + std::to_string(channel_count) + " 个通道…",
        [snapshot, recipe, channels, outcome](std::stop_token stop) {
            ProcessingRequest request;
            request.recipe = recipe;
            request.channels = channels;
            request.include_file_data = false;
            request.stop = [stop] { return stop.stop_requested(); };
            *outcome = process_file(snapshot->data, request);
        },
        [this, outcome, recipe, recipe_version, channel_versions, generation, channels] {
            auto& work = workspace;
            if (work.record.generation != generation ||
                work.processing.recipe_version != recipe_version) {
                set_status("处理任务已过期，旧结果未发布。");
                return;
            }
            if (!task_error.empty()) {
                Diagnostics diagnostics{{Severity::Error, "processing", task_error, 0, 0, 0}};
                work.record_processing_failure(gmtools::ProcessingState::Failed, diagnostics,
                                               channels, recipe_version);
                set_status("信号处理失败：" + task_error);
                return;
            }
            if (!outcome || outcome->state != gmtools::ProcessingState::Succeeded ||
                has_errors(outcome->diagnostics)) {
                const auto state =
                    outcome ? outcome->state : gmtools::ProcessingState::Failed;
                Diagnostics diagnostics = outcome ? outcome->diagnostics : Diagnostics{};
                if (diagnostics.empty() && state == gmtools::ProcessingState::Failed)
                    diagnostics.push_back(
                        {Severity::Error, "processing", "处理未返回结果", 0, 0, 0});
                work.record_processing_failure(state, diagnostics, channels, recipe_version);
                if (state == gmtools::ProcessingState::Cancelled)
                    set_status("信号处理已取消，未发布部分结果。");
                else
                    set_status("信号处理失败，未发布部分结果；详情见时程分析页诊断。");
                return;
            }
            if (!work.publish_processing_result(*outcome, recipe, recipe_version,
                                                channel_versions, generation)) {
                set_status("处理结果与当前源数据或配方不一致，已拒绝发布。");
                return;
            }
            set_status("已完成 " + std::to_string(channels.size()) +
                       " 个通道的信号处理；可切换原始/处理后/对比查看。");
            if (work.processing.auto_update &&
                !work.processing.recipe.operations.empty() && !missing_checked_channels().empty())
                schedule_auto_processing();
        },
        std::nullopt, automatic);
    if (!started)
        set_status("无法启动处理任务：当前有其他后台任务正在执行。");
    return started;
}

bool App::start_analysis_task(const AnalysisRequest& request) {
    auto& ws = workspace;
    if (busy() || !analysis_request_pending(request))
        return false;
    const auto& record = ws.record;
    const auto channel = request.channel;
    if (channel >= record.channel_count())
        return false;
    const auto generation = record.generation;
    const auto channel_version = record.channel_versions.at(channel);
    const auto recipe_version =
        request.source == AnalysisSource::Processed ? ws.processing.recipe_version : 0;
    const auto result_version =
        request.source == AnalysisSource::Processed ? ws.processed_result_version(channel) : 0;

    std::shared_ptr<const ReadResult> record_snapshot;
    std::shared_ptr<const Trace> processed_snapshot;
    if (request.source == AnalysisSource::Original) {
        record_snapshot = record.record;
    } else {
        const auto* result = ws.processing.result_for(channel);
        if (!result)
            return false;
        processed_snapshot = std::make_shared<Trace>(result->trace);
    }
    const auto channel_label = std::to_string(channel + 1);
    const std::string source_label =
        request.source == AnalysisSource::Original ? "原始" : "处理后";
    switch (request.type) {
    case AnalysisTaskType::Spectrum: {
        const auto options = ws.analysis.spectrum_options;
        const auto token = ws.analysis.spectrum_slot(channel, request.source).token;
        auto result = std::make_shared<Spectrum>();
        auto diagnostics = std::make_shared<Diagnostics>();
        auto complete = [this, request, generation, channel_version, recipe_version,
                         result_version, options, result, diagnostics, token, source_label,
                         channel_label] {
            auto& work = workspace;
            if (work.record.generation != generation ||
                request.channel >= work.record.channel_count() ||
                work.record.channel_versions[request.channel] != channel_version ||
                (request.source == AnalysisSource::Processed &&
                 (!work.processing_result_valid(request.channel) ||
                  work.processing.recipe_version != recipe_version ||
                  work.processed_result_version(request.channel) != result_version)))
                return;
            auto& slot = work.analysis.spectrum_slot(request.channel, request.source);
            if (slot.status != AnalysisSlotStatus::Pending ||
                slot.token != token ||
                slot.channel_version != channel_version ||
                slot.recipe_version != recipe_version ||
                slot.result_version != result_version)
                return;
            if (task_stop_requested.load(std::memory_order_acquire) || !task_error.empty()) {
                slot = AnalysisSlot<Spectrum, SpectrumOptions>{};
                if (!task_error.empty())
                    set_status("频谱计算失败：" + task_error);
                return;
            }
            slot.options = options;
            slot.options.stop = {};
            slot.result = *result;
            slot.diagnostics = *diagnostics;
            slot.status = result->available ? AnalysisSlotStatus::Valid
                                            : AnalysisSlotStatus::Failed;
            set_status(result->available
                           ? "频谱计算完成（" + source_label + "通道 " + channel_label + "）。"
                           : "频谱计算未产生可用结果；请查看诊断。");
        };
        const bool started = start_task(
            TaskKind::Analysis, "正在计算频谱（" + source_label + "通道 " + channel_label + "）…",
            [record_snapshot, processed_snapshot, channel, options, result, diagnostics](
                std::stop_token stop) {
                const Trace& trace = record_snapshot ? record_snapshot->data.traces[channel]
                                                     : *processed_snapshot;
                SpectrumOptions request_options = options;
                request_options.stop = [stop] { return stop.stop_requested(); };
                *result = calculate_spectrum(trace, request_options, *diagnostics);
            },
            std::move(complete), request);
        return started;
    }
    case AnalysisTaskType::ResponseSpectrum: {
        const auto options = ws.analysis.response_options;
        const auto token = ws.analysis.response_slot(channel, request.source).token;
        auto result = std::make_shared<ResponseSpectrum>();
        auto diagnostics = std::make_shared<Diagnostics>();
        auto complete = [this, request, generation, channel_version, recipe_version,
                         result_version, options, result, diagnostics, token, source_label,
                         channel_label] {
            auto& work = workspace;
            if (work.record.generation != generation ||
                request.channel >= work.record.channel_count() ||
                work.record.channel_versions[request.channel] != channel_version ||
                (request.source == AnalysisSource::Processed &&
                 (!work.processing_result_valid(request.channel) ||
                  work.processing.recipe_version != recipe_version ||
                  work.processed_result_version(request.channel) != result_version)))
                return;
            auto& slot = work.analysis.response_slot(request.channel, request.source);
            if (slot.status != AnalysisSlotStatus::Pending ||
                slot.token != token ||
                slot.channel_version != channel_version ||
                slot.recipe_version != recipe_version ||
                slot.result_version != result_version)
                return;
            if (task_stop_requested.load(std::memory_order_acquire) || !task_error.empty()) {
                slot = AnalysisSlot<ResponseSpectrum, ResponseSpectrumOptions>{};
                if (!task_error.empty())
                    set_status("反应谱计算失败：" + task_error);
                return;
            }
            slot.options = options;
            slot.options.stop = {};
            slot.result = *result;
            slot.diagnostics = *diagnostics;
            slot.status = result->available ? AnalysisSlotStatus::Valid
                                            : AnalysisSlotStatus::Failed;
            set_status(result->available
                           ? "弹性反应谱计算完成（" + source_label + "通道 " + channel_label + "）。"
                           : "弹性反应谱未产生可用结果；请查看诊断。");
        };
        const bool started = start_task(
            TaskKind::Analysis, "正在计算弹性反应谱（" + source_label + "通道 " + channel_label + "）…",
            [record_snapshot, processed_snapshot, channel, options, result, diagnostics](
                std::stop_token stop) {
                const Trace& trace = record_snapshot ? record_snapshot->data.traces[channel]
                                                     : *processed_snapshot;
                ResponseSpectrumOptions request_options = options;
                request_options.stop = [stop] { return stop.stop_requested(); };
                *result = calculate_response_spectrum(trace, request_options, *diagnostics);
            },
            std::move(complete), request);
        return started;
    }
    case AnalysisTaskType::GroundMotion: {
        const auto scheme = ws.analysis.integration_scheme;
        const auto token = ws.analysis.ground_motion_slot(channel, request.source).token;
        auto result = std::make_shared<GroundMotionResult>();
        auto diagnostics = std::make_shared<Diagnostics>();
        auto complete = [this, request, generation, channel_version, recipe_version,
                         result_version, scheme, result, diagnostics, token, source_label,
                         channel_label] {
            auto& work = workspace;
            if (work.record.generation != generation ||
                request.channel >= work.record.channel_count() ||
                work.record.channel_versions[request.channel] != channel_version ||
                (request.source == AnalysisSource::Processed &&
                 (!work.processing_result_valid(request.channel) ||
                  work.processing.recipe_version != recipe_version ||
                  work.processed_result_version(request.channel) != result_version)))
                return;
            auto& slot = work.analysis.ground_motion_slot(request.channel, request.source);
            if (slot.status != AnalysisSlotStatus::Pending ||
                slot.token != token ||
                slot.channel_version != channel_version ||
                slot.recipe_version != recipe_version ||
                slot.result_version != result_version ||
                slot.integration != scheme)
                return;
            if (task_stop_requested.load(std::memory_order_acquire) || !task_error.empty()) {
                slot = GroundMotionSlot{};
                if (!task_error.empty())
                    set_status("地震动参数计算失败：" + task_error);
                return;
            }
            slot.result = *result;
            slot.diagnostics = *diagnostics;
            slot.status = result->statistics_available || result->intensity.available
                              ? AnalysisSlotStatus::Valid
                              : AnalysisSlotStatus::Failed;
            set_status(slot.status == AnalysisSlotStatus::Valid
                           ? "地震动参数计算完成（" + source_label + "通道 " + channel_label + "）。"
                           : "地震动参数未产生可用结果；请查看诊断。");
        };
        const bool started = start_task(
            TaskKind::Analysis, "正在计算地震动参数（" + source_label + "通道 " + channel_label + "）…",
            [record_snapshot, processed_snapshot, channel, scheme, result, diagnostics](
                std::stop_token) {
                const Trace& trace = record_snapshot ? record_snapshot->data.traces[channel]
                                                     : *processed_snapshot;
                Diagnostics statistics_diagnostics;
                result->statistics = calculate_statistics(trace, statistics_diagnostics);
                const bool statistics_ok =
                    !has_errors(statistics_diagnostics) && result->statistics.samples > 0;
                Diagnostics intensity_diagnostics;
                IntensityOptions intensity_options;
                intensity_options.integration = scheme;
                result->intensity = calculate_intensity(trace, intensity_options, intensity_diagnostics);
                result->statistics_available = statistics_ok;
                *diagnostics = statistics_diagnostics;
                diagnostics->insert(diagnostics->end(), intensity_diagnostics.begin(),
                                    intensity_diagnostics.end());
            },
            std::move(complete), request);
        return started;
    }
    }
    return false;
}

void App::service_tasks() {
    if (shutdown_done)
        return;
    auto& ws = workspace;
    if (!ws.record.valid()) {
        auto_processing_pending = false;
        manual_processing_pending = false;
        pending_analysis.clear();
        return;
    }
    if (!ws.processing.auto_update || ws.processing.recipe.operations.empty())
        auto_processing_pending = false;
    const double now = steady_now_seconds();
    const bool auto_due = ws.processing.auto_update && auto_processing_pending &&
                          now >= auto_processing_deadline;
    const bool want_process = manual_processing_pending || auto_due;

    if (busy()) {
        // 简单的单任务优先级：新的处理请求优先于可取消的分析任务。
        if (want_process && task_kind == TaskKind::Analysis)
            request_cancel_task();
        return;
    }
    if (has_open_dialog(*this))
        return;

    if (want_process) {
        const bool manual = manual_processing_pending;
        std::vector<std::size_t> channels =
            manual ? ws.checked_channels() : missing_checked_channels();
        if (manual)
            manual_processing_pending = false;
        if (auto_due)
            auto_processing_pending = false;
        if (ws.processing.recipe.operations.empty() || channels.empty()) {
            if (manual)
                set_status("没有可处理的有效通道或处理配方。");
            return;
        }
        // 新处理结果会使已有处理后分析失效，排队中的处理后请求不再适用。
        std::erase_if(pending_analysis, [](const AnalysisRequest& request) {
            return request.source == AnalysisSource::Processed;
        });
        if (!start_processing_task(std::move(channels), !manual)) {
            if (manual)
                manual_processing_pending = true;
            else {
                auto_processing_pending = true;
                auto_processing_deadline = now + 0.05;
            }
        }
        return;
    }

    while (!pending_analysis.empty()) {
        const auto request = pending_analysis.front();
        pending_analysis.pop_front();
        if (!analysis_request_pending(request))
            continue;
        if (!start_analysis_task(request)) {
            pending_analysis.push_front(request);
            break;
        }
        break;
    }
}

void App::choose_file() {
    if (busy() || has_open_dialog(*this))
        return;
    const std::string start = settings.remember_directories ? settings.last_input_dir : std::string{};
    const auto result = open_file_dialog(start);
    if (!result.error.empty()) {
        show_message("无法打开文件对话框", result.error);
        return;
    }
    if (result.path)
        request_open_file(*result.path);
}

void App::request_open_file(std::filesystem::path path) {
    if (busy()) {
        set_status("当前有任务正在执行，请稍后再打开文件");
        return;
    }
    confirm_if_unexported([this, path = std::move(path)] { start_load_file(path); });
}

void App::start_load_file(std::filesystem::path path) {
    struct LoadOutcome {
        std::filesystem::path path;
        std::shared_ptr<InputFile> input;
        QuickImportDecision quick;
        bool loaded{false};
    };
    auto outcome = std::make_shared<LoadOutcome>();
    outcome->path = path;
    const std::string file = file_name_utf8(path);
    clear_pending_background_work();
    const bool started = start_task(
        TaskKind::OpenFile, "正在读取 " + file + "…",
        [path, outcome](std::stop_token) {
            outcome->input = std::make_shared<InputFile>(load_file(path));
            outcome->loaded = true;
            if (!has_errors(outcome->input->diagnostics))
                outcome->quick = assess_quick_import(*outcome->input, path);
        },
        [this, outcome] {
            if (!outcome->loaded || !outcome->input) {
                show_message("无法打开文件", task_error.empty() ? "读取失败，未返回输入数据" : task_error);
                set_status("读取失败: " + file_name_utf8(outcome->path));
                return;
            }
            if (has_errors(outcome->input->diagnostics) || outcome->input->bytes.empty()) {
                std::string details = diagnostic_text(outcome->input->diagnostics);
                if (outcome->input->bytes.empty())
                    details += (details.empty() ? "" : "\n") + std::string{"输入文件为空或无法读取"};
                show_message("无法打开文件", "文件没有被加载，当前记录保持不变。", details);
                set_status("无法打开文件: " + file_name_utf8(outcome->path));
                return;
            }
            if (outcome->quick.direct && outcome->quick.result) {
                commit_parsed(outcome->path, outcome->input, outcome->quick.options, outcome->quick.result,
                              "快速导入（自动解析可靠）");
                set_status(status_message + "；" + outcome->quick.reason);
            } else {
                ReadOptions initial;
                initial.extension_hint = path_to_utf8(outcome->path.extension());
                parse_dialog.open_dialog(*this, outcome->input, outcome->path, initial);
                set_status("自动判断需要配置确认：" + (outcome->quick.reason.empty()
                                                            ? std::string{"进入配置导入"}
                                                            : outcome->quick.reason));
            }
        });
    if (!started && !busy())
        show_message("无法开始读取", "当前已有任务正在执行，请稍后再试。");
}

void App::commit_parsed(std::filesystem::path path, std::shared_ptr<const InputFile> input,
                        ReadOptions options, std::shared_ptr<ReadResult> result,
                        std::string import_method) {
    if (!result || has_errors(result->diagnostics) || result->data.traces.empty()) {
        show_message("无法导入记录",
                     result ? "解析结果包含错误或没有通道，当前记录保持不变。"
                            : "解析结果为空，当前记录保持不变。",
                     result ? diagnostic_text(result->diagnostics) : std::string{});
        return;
    }
    const auto file = file_name_utf8(path);
    workspace.commit_import(path, std::move(input), std::move(options), std::move(result),
                            std::move(import_method));
    clear_pending_background_work();
    if (settings.remember_directories) {
        const auto parent = path.parent_path();
        settings.last_input_dir = path_to_utf8(parent.empty() ? std::filesystem::path{"."} : parent);
    }
    const auto& record = workspace.record;
    const auto channels = record.channel_count();
    const auto format = format_text(record.record->data.source_format);
    std::string message = "已导入 " + file + "（" + format + "，" + std::to_string(channels) + " 个通道）";
    const std::size_t diagnostics = record.record->diagnostics.size() +
                                    (record.input ? record.input->diagnostics.size() : 0);
    if (diagnostics)
        message += "，" + std::to_string(diagnostics) + " 条诊断";
    set_status(message);
    if (workspace.processing.auto_update && !workspace.processing.recipe.operations.empty())
        schedule_auto_processing();
    if (window) {
        const std::string title = file + " · GMTools";
        glfwSetWindowTitle(window, title.c_str());
    }
}

void App::open_parse_dialog_for_current() {
    if (busy() || !workspace.record.input || !workspace.record.valid())
        return;
    confirm_if_unexported([this] {
        parse_dialog.open_dialog(*this, workspace.record.input, workspace.record.source_path,
                                 workspace.record.read_options);
    });
}

void App::request_reparse() { open_parse_dialog_for_current(); }

void App::open_channel_dialog() {
    if (busy() || !workspace.record.valid())
        return;
    channel_dialog.open_dialog(*this);
}

void App::open_export_dialog() {
    if (busy() || !workspace.record.valid())
        return;
    export_dialog.open_dialog(*this);
}

void App::open_settings_dialog() {
    if (busy())
        return;
    settings_dialog.open_dialog(*this);
}

void App::show_file_details() {
    details_dialog.open_dialog(*this);
}

void App::draw_top_bar() {
    muted_text("GMTools");
    ImGui::SameLine();
    muted_text("地震动处理与分析工具");
    ImGui::SameLine();
    ImGui::TextDisabled("|");
    ImGui::SameLine();

    if (ImGui::Button("打开文件"))
        choose_file();
    tooltip_if_hovered("打开单个地震动记录（Ctrl+O）");
    ImGui::SameLine();

    ImGui::BeginDisabled(busy() || !workspace.record.input);
    const bool import_clicked = ImGui::Button("导入设置");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("查看原文预览并编辑解析参数，从当前原始输入重新解析");
    ImGui::EndDisabled();
    if (import_clicked)
        open_parse_dialog_for_current();
    ImGui::SameLine();

    ImGui::BeginDisabled(busy() || !workspace.record.valid());
    const bool export_clicked = ImGui::Button("导出波形");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip(workspace.record.valid() ? "选择通道、Writer 格式与输出目录（Ctrl+Shift+E）"
                                                   : "请先打开地震动记录");
    ImGui::EndDisabled();
    if (export_clicked)
        open_export_dialog();
    ImGui::SameLine();

    ImGui::BeginDisabled(true);
    ImGui::Button("批量转换");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("批量转换与转换预设管理将在 G05 阶段迁移");
    ImGui::EndDisabled();
    ImGui::SameLine();

    ImGui::BeginDisabled(busy());
    const bool settings_clicked = ImGui::Button("设置");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("主题、最近目录等基础偏好");
    ImGui::EndDisabled();
    if (settings_clicked)
        open_settings_dialog();
    ImGui::SameLine();

    if (ImGui::Button(sidebar_visible ? "隐藏侧栏" : "显示侧栏"))
        sidebar_visible = !sidebar_visible;

    if (workspace.record.valid()) {
        const std::string name = file_name_utf8(workspace.record.source_path);
        const std::string full = path_to_utf8(workspace.record.source_path);
        const float available_end = ImGui::GetWindowContentRegionMax().x;
        const float text_width = std::min(ImGui::CalcTextSize(name.c_str()).x, 240.0f);
        const float x = available_end - text_width;
        if (ImGui::GetCursorPosX() + 24.0f < x) {
            ImGui::SameLine(x);
            truncated_text("##top_file_name", name, full, std::max(60.0f, text_width));
        }
    }
}

void App::draw_sidebar() {
    auto& ws = workspace;
    section_heading("当前记录");
    if (!ws.record.valid()) {
        muted_text("尚未打开记录。");
        ImGui::PushTextWrapPos(0.0f);
        muted_text("打开或拖入单个文件后，可在此勾选处理通道、切换查看通道并编辑参数。");
        ImGui::PopTextWrapPos();
        return;
    }
    const auto& record = ws.record;
    const auto& data = record.record->data;
    const std::string file = file_name_utf8(record.source_path);
    const std::string full = path_to_utf8(record.source_path);
    truncated_text("##sidebar_file", file, full);
    muted_text(format_text(data.source_format) + "  ·  " + std::to_string(data.traces.size()) + " 个通道");

    if (ImGui::Button("文件与通道详情…"))
        show_file_details();
    const std::size_t diagnostic_count = record.record->diagnostics.size() +
                                         (record.input ? record.input->diagnostics.size() : 0);
    if (diagnostic_count > 0) {
        ImGui::SameLine();
        muted_text("诊断 " + std::to_string(diagnostic_count) + " 条");
    }
    ImGui::Spacing();
    ImGui::Separator();

    section_heading("通道");
    const std::size_t checked = ws.selection.checked_count();
    muted_text("已勾选处理 " + std::to_string(checked) + " / " + std::to_string(data.traces.size()));
    ImGui::SameLine();
    if (ImGui::SmallButton("全选")) {
        ws.selection.select_all(true);
        on_processing_selection_changed();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("清空")) {
        ws.selection.select_all(false);
        on_processing_selection_changed();
    }
    ImGui::PushTextWrapPos(0.0f);
    muted_text("勾选处理通道，点击名称切换查看；查看不受勾选限制。");
    ImGui::PopTextWrapPos();

    const float list_height = std::min(270.0f, std::max(110.0f, ImGui::GetContentRegionAvail().y * 0.36f));
    ImGui::BeginChild("##channel_list", ImVec2(0.0f, list_height), ImGuiChildFlags_Borders);
    for (std::size_t i = 0; i < data.traces.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        const auto& trace = data.traces[i];
        bool selected = i < ws.selection.processing_selected.size() && ws.selection.processing_selected[i];
        if (ImGui::Checkbox("##process_channel", &selected)) {
            if (i < ws.selection.processing_selected.size()) {
                ws.selection.processing_selected[i] = selected;
                on_processing_selection_changed();
            }
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("勾选/取消后续处理通道（不改变查看通道）");
        ImGui::SameLine();
        const bool viewing = ws.selection.view_channel == i;
        if (ImGui::Selectable(trace_title(trace, i + 1).c_str(), viewing, ImGuiSelectableFlags_None,
                              ImVec2(0.0f, 0.0f)))
            ws.set_view_channel(i);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("点击只切换查看通道");
        ImGui::Indent(22.0f);
        const std::string meta = channel_meta_line(trace);
        truncated_text("##channel_meta", meta, timing_text(trace));
        ImGui::Unindent(22.0f);
        ImGui::PopID();
    }
    ImGui::EndChild();

    ImGui::Spacing();
    ImGui::Separator();
    section_heading("分析对象");
    if (ImGui::RadioButton("原始数据", ws.selection.analysis_object == AnalysisObject::Original))
        ws.set_analysis_object(AnalysisObject::Original);
    ImGui::SameLine();
    const bool has_processed = ws.processing_result_valid(ws.selection.view_channel);
    if (ImGui::RadioButton("处理后", ws.selection.analysis_object == AnalysisObject::Processed))
        ws.set_analysis_object(AnalysisObject::Processed);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(has_processed ? "查看当前通道的有效处理后结果"
                                        : "当前通道缺少有效处理结果；选中后会明确提示，不会回退为原始数据");
    ImGui::SameLine();
    if (ImGui::RadioButton("对比", ws.selection.analysis_object == AnalysisObject::Compare))
        ws.set_analysis_object(AnalysisObject::Compare);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("原始与处理后对比；两侧分别检查有效性并明确标注缺失侧");
    ImGui::PushTextWrapPos(0.0f);
    if (has_processed)
        muted_text("当前通道处理结果有效；四个页面共享此数据来源选择。");
    else
        muted_text("当前通道尚无与当前配方/源数据一致的处理结果；处理后与对比不会伪造数据。");
    ImGui::PopTextWrapPos();

    ImGui::Spacing();
    ImGui::Separator();
    section_heading("当前查看通道");
    const Trace* trace = ws.viewed_trace();
    if (!trace) {
        muted_text("没有可显示的通道");
        return;
    }
    truncated_text("##sidebar_view_title", trace_title(*trace, ws.selection.view_channel + 1),
                   trace_title(*trace, ws.selection.view_channel + 1));
    const std::string timing = timing_text(*trace);
    ImGui::PushTextWrapPos(0.0f);
    muted_text(timing);
    ImGui::PopTextWrapPos();
    ImGui::Text("物理量：%s    单位：%s", quantity_text(trace->quantity).c_str(),
                std::string{name(trace->unit)}.c_str());
    if (trace->relative_start_seconds)
        ImGui::Text("相对起点：%s s", displayed_number(*trace->relative_start_seconds).c_str());
    if (trace->start_time)
        ImGui::Text("首样本 UTC：%s", timestamp(*trace->start_time).c_str());
    else
        ImGui::TextDisabled("首样本 UTC：未提供");
    if (ws.selection.view_channel < record.unexported_edits.size() &&
        record.unexported_edits[ws.selection.view_channel])
        ImGui::TextColored(warning_color(), "当前通道有未随导出写出的参数修改");
    if (ImGui::Button("编辑通道参数…"))
        open_channel_dialog();
    ImGui::SameLine();
    if (ImGui::Button("详情…"))
        show_file_details();
}

void App::draw_content() { draw_pages(*this); }

void App::draw_status_bar() {
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(4.0f, 2.0f));
    if (ImGui::BeginTable("##status_bar", 2,
                          ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("##message", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("##right", ImGuiTableColumnFlags_WidthFixed, 210.0f);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (busy()) {
            const char* spinner = "|/-\\";
            const int phase = static_cast<int>(ImGui::GetTime() * 8.0) % 4;
            ImGui::TextColored(accent_color(), "%c %s", spinner[phase], task_label.c_str());
            ImGui::SameLine();
            ImGui::ProgressBar(-1.0f * static_cast<float>(ImGui::GetTime()), ImVec2(110.0f, 0.0f), "");
        } else {
            const std::string message = status_message.empty() ? "准备就绪" : status_message;
            truncated_text("##status_message", message, message);
        }
        ImGui::TableNextColumn();
        if (workspace.record.valid()) {
            const std::size_t diagnostic_count = workspace.record.record->diagnostics.size() +
                                                 (workspace.record.input ? workspace.record.input->diagnostics.size() : 0);
            if (diagnostic_count > 0) {
                const std::string label = "诊断 " + std::to_string(diagnostic_count);
                if (ImGui::SmallButton(label.c_str()))
                    show_file_details();
                tooltip_if_hovered("查看导入/解析诊断与文件详情");
            }
            const auto edited = static_cast<std::size_t>(
                std::ranges::count(workspace.record.unexported_edits, true));
            if (edited > 0) {
                if (diagnostic_count > 0)
                    ImGui::SameLine();
                ImGui::TextColored(warning_color(), "未导出修改 %zu", edited);
            } else if (diagnostic_count == 0) {
                muted_text("无诊断");
            }
        } else {
            muted_text("无记录");
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();
}

void App::draw_ui() {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 10.0f));
    ImGui::Begin("##root", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoNav);

    if (!has_open_dialog(*this) && !ImGui::GetIO().WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_O, false) && ImGui::GetIO().KeyCtrl && !busy())
            choose_file();
        if (ImGui::IsKeyPressed(ImGuiKey_E, false) && ImGui::GetIO().KeyCtrl &&
            ImGui::GetIO().KeyShift && !busy())
            open_export_dialog();
    }

    draw_top_bar();
    ImGui::Separator();

    const float footer_height = ImGui::GetTextLineHeightWithSpacing() + 12.0f;
    ImGui::BeginChild("##main_area", ImVec2(0.0f, -footer_height), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const float full_height = ImGui::GetContentRegionAvail().y;
    if (sidebar_visible) {
        ImGui::BeginChild("##sidebar", ImVec2(sidebar_width, full_height), ImGuiChildFlags_Borders);
        draw_sidebar();
        ImGui::EndChild();
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::InvisibleButton("##sidebar_splitter", ImVec2(6.0f, full_height));
        const bool splitter_active = ImGui::IsItemActive();
        if (splitter_active && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            sidebar_width = std::clamp(sidebar_width + ImGui::GetIO().MouseDelta.x, 220.0f,
                                       std::max(260.0f, viewport->WorkSize.x * 0.45f));
        }
        if (splitter_active || ImGui::IsItemHovered())
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        const ImU32 color = ImGui::GetColorU32(splitter_active ? ImGuiCol_SeparatorActive
                                                               : ImGuiCol_Separator);
        ImGui::GetWindowDrawList()->AddLine(ImVec2((min.x + max.x) * 0.5f, min.y),
                                            ImVec2((min.x + max.x) * 0.5f, max.y), color, 1.0f);
        ImGui::SameLine(0.0f, 0.0f);
    }
    ImGui::BeginChild("##content_area", ImVec2(0.0f, full_height), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    draw_content();
    ImGui::EndChild();
    ImGui::EndChild();

    ImGui::Separator();
    draw_status_bar();
    ImGui::End();
    ImGui::PopStyleVar(3);

    draw_modals();
}

void App::draw_modals() {
    draw_message_modal(*this, message_modal);
    draw_confirm_modal(*this, confirm_modal);
    details_dialog.draw(*this);
    settings_dialog.draw(*this);
    parse_dialog.draw(*this);
    channel_dialog.draw(*this);
    export_dialog.draw(*this);
}

int App::run() {
    while (!glfwWindowShouldClose(window)) {
        const bool awaiting_work =
            auto_processing_pending || manual_processing_pending || !pending_analysis.empty();
        const double wait_seconds = busy() ? 0.02 : (awaiting_work ? 0.01 : 0.05);
        glfwWaitEventsTimeout(wait_seconds);
        poll_tasks();
        service_tasks();

        if (!dropped_paths.empty()) {
            const bool multiple = dropped_paths.size() > 1;
            const std::string first = dropped_paths.front();
            dropped_paths.clear();
            if (busy())
                set_status("当前有任务正在执行，已忽略拖放的文件");
            else if (has_open_dialog(*this))
                set_status("当前有弹窗打开，已忽略拖放的文件");
            else {
                request_open_file(path_from_utf8(first));
                if (multiple)
                    set_status("一次只能打开一个文件，已选择拖放列表中的第一个");
            }
        }

        if (style_dirty) {
            apply_theme(settings.dark_theme);
            style_dirty = false;
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        draw_ui();
        service_tasks();
        ImGui::Render();

        int width = 0;
        int height = 0;
        glfwGetFramebufferSize(window, &width, &height);
        glViewport(0, 0, width, height);
        if (settings.dark_theme)
            glClearColor(0.115f, 0.13f, 0.155f, 1.0f);
        else
            glClearColor(0.945f, 0.955f, 0.97f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }
    shutdown();
    return 0;
}

} // namespace gmtools::imgui
