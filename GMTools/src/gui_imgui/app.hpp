#pragma once

#include "common/settings.hpp"
#include "dialogs/channel_dialog.hpp"
#include "dialogs/export_dialog.hpp"
#include "dialogs/misc_dialogs.hpp"
#include "dialogs/parse_dialog.hpp"
#include "dialogs/settings_dialog.hpp"
#include "workspace/workspace.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

struct GLFWwindow;

namespace gmtools::imgui {

enum class TaskKind { None, OpenFile, Preview, Export };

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
    bool start_task(TaskKind kind, std::string label, std::function<void()> work,
                    std::function<void()> complete);
    void poll_tasks();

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

    // --- 后台任务状态 ---
    TaskKind task_kind{TaskKind::None};
    std::jthread worker;
    std::atomic<bool> worker_done{true};
    std::string task_label;
    std::string task_error;
    std::function<void()> pending_complete;
    std::uint64_t task_generation{0};

    bool shutdown_done{false};
};

} // namespace gmtools::imgui
