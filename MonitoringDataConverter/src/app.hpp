#pragma once

#include "core/batch.hpp"
#include "core/converter.hpp"
#include "core/data.hpp"
#include "core/plot_points.hpp"
#include "core/reader.hpp"
#include "core/settings.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

struct GLFWwindow;

namespace mdc {

enum class TaskKind { None, Reading, Exporting, Batch };

struct BatchState {
    std::mutex mutex;
    std::vector<BatchItem> items;
    std::atomic<std::size_t> processed{0};
    std::atomic<std::size_t> succeeded{0};
    std::atomic<std::size_t> failed{0};
    std::atomic<std::size_t> skipped{0};
    std::atomic<std::size_t> invalid_files{0};  // 成功导出且发生异常值替换的文件数
    std::atomic<std::size_t> invalid_values{0}; // 异常值替换的数值单元格总数
    std::atomic<bool> running{false};
    std::atomic<bool> stop_requested{false};
    std::string current_file;
};

struct BatchConfig {
    FileFormat input_format{FileFormat::Auto};
    ExportSettings export_settings;
    BatchNaming naming;
    std::string output_directory; // UTF-8
    bool overwrite{false};
};

struct ReadJobResult {
    std::filesystem::path path;
    bool ok{false};
    MonitorData data;
    std::string error;
};

struct ExportJobResult {
    bool ok{false};
    std::string error;
    std::filesystem::path target;
    std::size_t invalid_replaced{0};
};

struct PlotCache {
    const ChannelData *channel{nullptr};
    std::uint64_t version{0};
    double x_min{0.0};
    double x_max{0.0};
    int width{0};
    bool time_mode{true};
    std::vector<PlotSeries> series;
};

struct PlotState {
    std::array<PlotCache, 3> cache;
    double x_min{0.0};      // 三张图共享的当前交互范围
    double x_max{1.0};
    double data_x_min{0.0}; // 当前所选通道的完整数据范围
    double data_x_max{1.0};
    bool time_mode{true};
    bool need_reset{true};
    bool reset_y{true};
};

struct ChannelParamDraft {
    bool selected{true};
    Direction direction{Direction::Unknown};
    Quantity quantity{Quantity::Unknown};
    std::string sensitivity_text;
    std::string sensitivity_origin;
};

struct CurrentParamsDraft {
    bool active{false};
    std::filesystem::path source;
    OutputUnit unit{OutputUnit::Mps2};
    std::array<Direction, 3> order{Direction::EW, Direction::NS, Direction::UD};
    std::vector<ChannelParamDraft> channels;
    std::string unified_sensitivity_text;
    std::string error_message;
};

struct App {
    // --- 生命周期 ---
    bool init();
    int run();
    void shutdown();

    // --- 操作（由界面或主循环调用） ---
    void start_read(const std::filesystem::path &path);
    void start_export(const std::filesystem::path &target);
    void start_batch();
    void request_stop();
    void poll_tasks();
    void recompute_current();
    void refresh_plot_data_range();
    void reset_plot_view();
    void open_error(const std::string &title, const std::string &message);
    bool busy() const { return task_kind != TaskKind::None; }
    bool batch_running() const;

    // --- 配置与当前数据 ---
    AppSettings settings;
    AppSettings settings_draft;
    std::vector<std::string> settings_warnings;
    std::optional<MonitorData> data;
    FileFormat read_format{FileFormat::Auto};
    ExportSettings export_settings;

    std::string settings_dat_sensitivity_text;
    std::string settings_tdms_sensitivity_text;
    std::string settings_mseed_sensitivity_text;

    // --- 窗口和界面状态 ---
    GLFWwindow *window{nullptr};
    bool fonts_dirty{false};
    bool style_dirty{true};
    bool nfd_ready{false};
    std::string glsl_version;
    std::string font_path;
    std::vector<std::string> dropped_paths;

    bool export_dialog_open{false};
    bool batch_dialog_open{false};
    bool settings_dialog_open{false};
    bool file_details_open{false};
    bool current_params_open{false};
    CurrentParamsDraft current_params;
    std::string export_target;
    std::string pending_overwrite_target;
    bool overwrite_confirm_requested{false};

    std::string error_title;
    std::string error_message;
    bool error_modal_requested{false};
    std::string status_message;

    // --- 批量转换界面状态 ---
    std::vector<std::filesystem::path> batch_files;
    std::vector<bool> batch_marked;
    bool batch_config_initialized{false};
    BatchConfig batch_config;

    // --- 绘图状态 ---
    PlotState plot;

    // --- 后台任务 ---
    std::jthread worker;
    std::atomic<bool> worker_done{true};
    TaskKind task_kind{TaskKind::None};
    std::shared_ptr<ReadJobResult> read_result;
    std::shared_ptr<ExportJobResult> export_result;
    std::shared_ptr<BatchState> batch_state;

    bool shutdown_done{false};

   private:
    bool rebuild_fonts();
    void join_worker();
    bool compute_plot_data_range(double &x_min, double &x_max, bool &time_mode) const;
};

} // namespace mdc
