#pragma once

#include "common/axis.hpp"
#include "common/plot_series.hpp"
#include "gmtools/gmtools.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace gmtools::imgui {

enum class Page { TimeHistory, Frequency, ResponseSpectrum, GroundMotion };

// 分析对象：第一阶段仅“原始数据”可用。处理后与对比依赖 G03 的处理结果，
// 这里保留枚举作为后续阶段的稳定语义，不伪造结果。
enum class AnalysisObject { Original, Processed, Compare };

struct RecordState {
    std::filesystem::path source_path;
    // 不可变原始输入快照：重新解析、配置导入与后台任务都从这里开始。
    std::shared_ptr<const InputFile> input;
    ReadOptions read_options;
    // 已解析记录。编辑通道参数时在 UI 线程做写时复制，后台任务持有
    // 旧记录的 shared_ptr<const ReadResult> 快照，不会看到后续修改。
    std::shared_ptr<ReadResult> record;
    // 导入途径说明（快速导入/配置导入/重新解析），显示在详情窗口中。
    std::string import_method;
    // 数值/解释数据版本：仅在替换记录或影响数值解释的修改时递增。
    std::uint64_t version{0};
    // 每通道数值解释版本，用于绘图缓存与未来处理/分析失效。
    std::vector<std::uint64_t> channel_versions;
    // 已应用但尚未随导出写出的通道修改（用于关闭/替换提示）。
    std::vector<bool> unexported_edits;

    bool valid() const { return record && !record->data.traces.empty(); }
    std::size_t channel_count() const;
    bool has_unexported_edits() const;
};

struct SelectionState {
    // 勾选的处理通道（多选），与当前查看通道相互独立。
    std::vector<bool> processing_selected;
    // 稳定索引对应源文件顺序；显示名称变化不改变通道身份。
    std::size_t view_channel{0};
    AnalysisObject analysis_object{AnalysisObject::Original};

    std::size_t checked_count() const;
    void select_all(bool checked);
};

struct PlotCache {
    bool valid{false};
    std::size_t channel{0};
    std::uint64_t channel_version{0};
    double view_min{0.0};
    double view_max{0.0};
    int width{0};
    bool time_mode{true};
    std::vector<PlotSeries> series;
};

struct PlotState {
    AxisView x_axis;
    double y_min{0.0};
    double y_max{1.0};
    bool reset_y{true};
    bool need_reset{true};
    bool initialized{false};
    std::size_t channel{0};
    std::uint64_t channel_version{0};
    bool time_mode{true};
    PlotCache cache;
};

struct ProcessingState {
    // G03 接入点：执行配方、每个通道的处理结果及源数据版本将在此登记。
    // 第一阶段没有任何有效处理结果，不能把原始数据当作处理结果。
    bool has_results() const { return false; }
};

struct AnalysisState {
    // G04 接入点：页面参数、按通道/数据版本管理的频谱/反应谱/参数结果。
    bool has_results() const { return false; }
};

struct Workspace {
    RecordState record;
    SelectionState selection;
    PlotState plot;
    ProcessingState processing;
    AnalysisState analysis;

    const Trace* viewed_trace() const;
    Trace* viewed_trace();
    const Trace* trace_at(std::size_t channel) const;
    Trace* trace_at(std::size_t channel);
    std::vector<std::size_t> checked_channels() const;

    void set_view_channel(std::size_t channel);
    // 应用新记录（调用方已完成替换确认，且结果非空、无错误）。
    void commit_import(std::filesystem::path path, std::shared_ptr<const InputFile> input,
                       ReadOptions options, std::shared_ptr<ReadResult> result,
                       std::string import_method = "配置导入");
    // 通道参数应用后递增版本并标记未导出修改。
    void mark_channel_edited(std::size_t channel, bool semantic);
    void mark_exported(const std::vector<std::size_t>& channels);
    // 让绘图状态与当前记录/查看通道一致；数据或通道变化时重置范围。
    void sync_plot_state(bool force_reset = false);
    void reset_plot_view();
};

struct QuickImportDecision {
    bool direct{false};
    ReadOptions options;
    std::shared_ptr<ReadResult> result;
    std::string reason;
};

// 基于核心自动读取结果判定是否满足快速导入条件；不修改 Reader 行为。
// 仅当无错误、无警告/待确认诊断、所有通道均具有可靠采样间隔和已知
// 物理量/单位，且通用文本为自描述布局时才直接导入，否则进入配置导入。
QuickImportDecision assess_quick_import(const InputFile& input, const std::filesystem::path& path);

} // namespace gmtools::imgui
