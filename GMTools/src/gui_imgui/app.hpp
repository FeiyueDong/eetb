#pragma once

#include "common/settings.hpp"
#include "common/chart_capture_state.hpp"
#include "dialogs/batch_dialog.hpp"
#include "dialogs/channel_dialog.hpp"
#include "dialogs/export_dialog.hpp"
#include "dialogs/misc_dialogs.hpp"
#include "dialogs/parse_dialog.hpp"
#include "dialogs/preset_dialog.hpp"
#include "dialogs/settings_dialog.hpp"
#include "workspace/workspace.hpp"

#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

struct GLFWwindow;

namespace gmtools::imgui {

enum class TaskKind {
    None,
    OpenFile,
    Preview,
    Export,
    Process,
    Analysis,
    AnalysisExport,
    Batch,
    PngExport,
};

// Why the current background task was asked to stop. Completion handling uses
// this to distinguish an explicit user cancel from supersession by newer
// parameters or by turning automatic processing off.
enum class TaskCancelReason { None, User, Superseded, AutoDisabled, Priority, Shutdown };

struct App {
    App() = default;
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    bool init();
    int run();
    void shutdown();

    // --- 后台任务（主线程只在此轮询完成并交付结果）---
    bool busy() const { return task_kind != TaskKind::None; }
    bool start_task(TaskKind kind, std::string label,
                    std::function<void(std::stop_token)> work,
                    std::function<void()> complete,
                    std::optional<AnalysisRequest> analysis = std::nullopt,
                    bool automatic_processing = false);
    void request_cancel_task(TaskCancelReason reason = TaskCancelReason::User);
    void cancel_processing();
    void poll_tasks();
    void service_tasks();

    // --- 处理配方调度 ---
    void on_recipe_changed();
    void on_channel_edited(bool semantic, std::size_t channel);
    void on_processing_selection_changed();
    void on_auto_update_toggled(bool enabled);
    void schedule_auto_processing(double delay_seconds = 0.28);
    void request_manual_processing();
    void clear_pending_background_work();
    std::vector<std::size_t> missing_checked_channels() const;
    bool start_processing_task(std::vector<std::size_t> channels, bool automatic);

    // --- 分析按需/手动任务 ---
    void ensure_analysis(AnalysisTaskType type, std::size_t channel, AnalysisSource source);
    void force_analysis(AnalysisTaskType type, std::size_t channel, AnalysisSource source);
    void cancel_active_analysis(AnalysisTaskType type);
    void reconcile_analysis_state();
    void discard_analysis_requests(const std::function<bool(const AnalysisRequest&)>& predicate,
                                   bool cancel_active, TaskCancelReason reason);
    void queue_analysis(const AnalysisRequest& request);
    bool start_analysis_task(const AnalysisRequest& request);
    bool analysis_request_pending(const AnalysisRequest& request) const;

    // --- 界面操作 ---
    void set_status(std::string message);
    void show_message(std::string title, std::string message, std::string details = {});
    void ask_confirm(std::string title, std::string message, std::string confirm_label,
                     std::function<void()> on_confirm);
    bool confirm_if_unexported(std::function<void()> proceed);

    void choose_file();
    void request_open_file(std::filesystem::path path);
    void start_load_file(std::filesystem::path path);
    void request_reparse();
    void open_parse_dialog_for_current();
    void open_channel_dialog();
    void open_export_dialog();
    void open_settings_dialog();
    void show_file_details();
    void open_batch_window();
    void open_preset_dialog(PresetDialogMode mode);
    void request_chart_png(std::string key, std::string default_name);
    void arm_chart_png(std::string key, std::filesystem::path target, bool overwrite);
    bool dispatch_pending_png_export();
    void capture_ready_chart_png();
    // Manager already obtained the explicit full-apply confirmation; this
    // re-reads the original input bytes with the preset ReadOptions and commits
    // through commit_parsed only on success.
    void start_apply_preset_to_record(const ConversionPreset& preset);
    ConversionPreset current_main_preset() const;

    // 从解析弹窗或快速导入提交新记录；调用方已完成替换确认。
    void commit_parsed(std::filesystem::path path, std::shared_ptr<const InputFile> input,
                       ReadOptions options, std::shared_ptr<ReadResult> result,
                       std::string import_method);
    void save_settings_now();
    void apply_theme_setting();

    // --- 绘制 ---
    void draw_ui();
    void draw_top_bar();
    void draw_sidebar();
    void draw_content();
    void draw_status_bar();
    void draw_modals();

    // --- 窗口与运行环境 ---
    GLFWwindow* window{nullptr};
    bool nfd_ready{false};
    bool glfw_ready{false};
    bool imgui_ready{false};
    bool plot_ready{false};
    bool backend_glfw_ready{false};
    bool backend_opengl_ready{false};
    std::string glsl_version;
    std::string font_path;
    std::vector<std::string> notices;
    std::vector<std::string> dropped_paths;
    bool sidebar_visible{true};
    float sidebar_width{310.0f};
    bool style_dirty{false};
    std::string status_message;
    int selected_recipe_step{-1};
    int add_recipe_operation{0};

    // --- 应用状态 ---
    AppSettings settings;
    Workspace workspace;
    Page page{Page::TimeHistory};

    // --- 弹窗状态 ---
    MessageModal message_modal;
    ConfirmModal confirm_modal;
    DetailsDialogState details_dialog;
    ParseDialogState parse_dialog;
    ChannelDialogState channel_dialog;
    ExportDialogState export_dialog;
    SettingsDialogState settings_dialog;
    BatchDialogState batch;
    PresetDialogState preset_dialog;

    // --- 后台任务状态 ---
    TaskKind task_kind{TaskKind::None};
    std::jthread worker;
    std::atomic<bool> worker_done{true};
    std::string task_label;
    std::string task_error;
    std::function<void()> pending_complete;
    std::uint64_t task_generation{0};
    std::optional<AnalysisRequest> active_analysis;
    bool processing_task_automatic{false};
    std::atomic<bool> task_stop_requested{false};
    TaskCancelReason task_cancel_reason{TaskCancelReason::None};

    bool auto_processing_pending{false};
    double auto_processing_deadline{0.0};
    bool manual_processing_pending{false};
    std::deque<AnalysisRequest> pending_analysis;
    std::uint64_t analysis_token{0};

    // --- 图表 PNG 捕获（UI 线程登记/回读像素，后台编码与安全写出）---
    ChartCaptureState chart_capture;
    std::optional<PngExportJob> pending_png_job;

    bool shutdown_done{false};
};

} // namespace gmtools::imgui
