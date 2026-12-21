#pragma once

#include "common/axis.hpp"
#include "common/plot_series.hpp"
#include "common/xy_plot.hpp"
#include "gmtools/analysis.hpp"
#include "gmtools/gmtools.hpp"
#include "gmtools/processing.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace gmtools::imgui {

enum class Page { TimeHistory, Frequency, ResponseSpectrum, GroundMotion };

// 四个主要页面共享的原始/处理后/对比分析对象。
enum class AnalysisObject { Original, Processed, Compare };

// Display-only layout choice for the time-history comparison. Auto keeps the
// historical compatibility rule; Overlay/Spit never override missing time
// alignment or mismatched physical quantity/unit.
enum class CompareLayout { Auto, Overlay, Split };

// 分析缓存的两个输入来源。处理后的结果必须来自当前配方及源数据版本。
enum class AnalysisSource { Original, Processed };

enum class AnalysisTaskType { Spectrum, ResponseSpectrum, GroundMotion };

// One queued or running analysis request. The token identifies the slot that
// was reserved for it; stale requests must never clear a newer slot.
struct AnalysisRequest {
    AnalysisTaskType type{AnalysisTaskType::Spectrum};
    std::size_t channel{0};
    AnalysisSource source{AnalysisSource::Original};
    std::uint64_t token{0};
};

enum class ResponseSpectrumComponent { Sd, Sv, Sa, Psv, Psa };

enum class AnalysisSlotStatus { Empty, Pending, Valid, Failed, Inapplicable };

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
    // 记录身份：只在替换/重新解析记录时递增，用于拒绝旧记录的后台结果。
    std::uint64_t generation{0};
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
    std::uint64_t result_version{0};
    double view_min{0.0};
    double view_max{0.0};
    int width{0};
    bool time_mode{true};
    bool truncated{false};
    std::vector<PlotSeries> series;
};

// 每个时程视图（处理后、对比左/右）的缩放、纵轴和独立显示缓存。
// 原始单视图继续使用 PlotState 的既有字段，以保持第一阶段行为兼容。
struct TimePlotView {
    AxisView x_axis;
    double y_min{0.0};
    double y_max{1.0};
    bool reset_y{true};
    bool need_reset{true};
    bool initialized{false};
    std::size_t channel{0};
    std::uint64_t channel_version{0};
    std::uint64_t result_version{0};
    bool time_mode{true};
    double x_offset{0.0};
    PlotCache cache;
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
    TimePlotView processed;
    TimePlotView compare_original;
    TimePlotView compare_processed;
    bool compare_linked{false};
    bool compare_overlay{false};
    CompareLayout compare_layout{CompareLayout::Auto};
    bool compare_show_original{true};
    bool compare_show_processed{true};
};

struct ProcessRunInfo {
    gmtools::ProcessingState state{gmtools::ProcessingState::Failed};
    Diagnostics diagnostics;
    std::vector<std::size_t> channels;
    std::uint64_t recipe_version{0};
    bool attempted{false};
};

struct ProcessingState {
    // 有序处理配方草稿。所有当前有效结果都对应 results_recipe/version。
    ProcessingRecipe recipe;
    std::uint64_t recipe_version{0};
    bool auto_update{true};

    // 当前配方与源数据版本下仍然有效的处理结果，按源通道编号升序聚合。
    // 该聚合对象直接作为处理后导出/报告的输入，避免 GUI 重写核心结果格式。
    FileProcessingResult results;
    ProcessingRecipe results_recipe;
    std::uint64_t results_recipe_version{0};
    std::uint64_t results_generation{0};
    std::uint64_t result_version{0};
    // 每个源通道最近一次发布或失效时的结果版本，用于分析缓存键。
    std::vector<std::uint64_t> channel_result_versions;
    // 每个源通道发布结果时捕获的源数据解释版本（0 表示当前无结果）。
    std::vector<std::uint64_t> result_source_versions;

    ProcessRunInfo last_run;

    bool has_results() const {
        return results.state == gmtools::ProcessingState::Succeeded && !results.traces.empty();
    }
    bool has_result(std::size_t channel) const;
    const ProcessingTrace* result_for(std::size_t channel) const;
};

template <typename Result, typename Options>
struct AnalysisSlot {
    AnalysisSlotStatus status{AnalysisSlotStatus::Empty};
    std::uint64_t token{0};
    std::uint64_t channel_version{0};
    std::uint64_t recipe_version{0};
    std::uint64_t result_version{0};
    Options options{};
    Result result{};
    Diagnostics diagnostics;
};

struct GroundMotionResult {
    Statistics statistics;
    IntensityMeasures intensity;
    bool statistics_available{false};
};

struct GroundMotionSlot {
    AnalysisSlotStatus status{AnalysisSlotStatus::Empty};
    std::uint64_t token{0};
    std::uint64_t channel_version{0};
    std::uint64_t recipe_version{0};
    std::uint64_t result_version{0};
    IntegrationScheme integration{IntegrationScheme::None};
    GroundMotionResult result;
    Diagnostics diagnostics;
};

// 频谱/反应谱页面共用的 XY 显示状态。计算缓存存储在 AnalysisState 的槽位中；
// 这里只保存与显示相关且独立于计算的坐标、图例和显示降采样缓存。
struct XyViewState {
    struct CurveCache {
        bool valid{false};
        std::string data_tag;
        XySeriesInfo info;
        bool indices_valid{false};
        bool indices_log_x{false};
        bool indices_log_y{false};
        std::vector<std::size_t> valid_indices;
    };

    AxisView x_axis;
    double y_min[2]{-1.0, -1.0};
    double y_max[2]{1.0, 1.0};
    double y_full_min[2]{-1.0, -1.0};
    double y_full_max[2]{1.0, 1.0};
    bool need_reset{true};
    bool reset_y[2]{true, true};
    std::string signature;
    // Data-identity caches reused across frames and display-only resets.
    CurveCache curve_caches[2];
    struct Cache {
        bool valid{false};
        std::string signature;
        std::vector<PlotSeries> series;
        bool truncated{false};
    };
    Cache caches[2];
};

struct AnalysisState {
    // 页面参数。改变参数会使对应分析类型两侧（原始/处理后）的缓存失效。
    SpectrumOptions spectrum_options;
    ResponseSpectrumOptions response_options;
    IntegrationScheme integration_scheme{IntegrationScheme::None};
    ResponseSpectrumComponent response_component{ResponseSpectrumComponent::Sa};

    // 仅改变展示，不影响完整结果及导出。
    bool spectrum_log_x{false};
    bool spectrum_log_y{false};
    bool response_log_x{false};
    bool response_log_y{false};
    bool spectrum_show_original{true};
    bool spectrum_show_processed{true};
    bool response_show_original{true};
    bool response_show_processed{true};
    XyViewState spectrum_view;
    XyViewState response_view;

    // 缓存以每通道、每来源、每分析类型最近一次有效/失败结果为主。
    std::vector<std::array<AnalysisSlot<Spectrum, SpectrumOptions>, 2>> spectrum_slots;
    std::vector<std::array<AnalysisSlot<ResponseSpectrum, ResponseSpectrumOptions>, 2>> response_slots;
    std::vector<std::array<GroundMotionSlot, 2>> ground_motion_slots;

    bool has_results() const;
    static std::size_t index(AnalysisSource source) {
        return source == AnalysisSource::Processed ? 1U : 0U;
    }
    AnalysisSlot<Spectrum, SpectrumOptions>& spectrum_slot(std::size_t channel, AnalysisSource source);
    const AnalysisSlot<Spectrum, SpectrumOptions>& spectrum_slot(std::size_t channel, AnalysisSource source) const;
    AnalysisSlot<ResponseSpectrum, ResponseSpectrumOptions>& response_slot(std::size_t channel,
                                                                          AnalysisSource source);
    const AnalysisSlot<ResponseSpectrum, ResponseSpectrumOptions>& response_slot(std::size_t channel,
                                                                                AnalysisSource source) const;
    GroundMotionSlot& ground_motion_slot(std::size_t channel, AnalysisSource source);
    const GroundMotionSlot& ground_motion_slot(std::size_t channel, AnalysisSource source) const;

    void reset_for_channels(std::size_t count);
    void invalidate_all();
    void invalidate_channel(std::size_t channel);
    void invalidate_channel_source(std::size_t channel, AnalysisSource source);
    void invalidate_source_all(AnalysisSource source);
    void invalidate_spectrum_results();
    void invalidate_response_results();
    void invalidate_ground_motion_results();
    void invalidate_ground_motion_source(AnalysisSource source);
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
    // 通道参数应用后标记未导出修改；仅影响解释的修改才递增版本并使相关结果失效。
    void mark_channel_edited(std::size_t channel, bool semantic);
    void mark_exported(const std::vector<std::size_t>& channels);
    // 让绘图状态与当前记录/查看通道一致；数据或通道变化时重置范围。
    void sync_plot_state(bool force_reset = false);
    void reset_plot_view();

    // --- 处理配方与结果 ---
    // 配方任何有效修改：递增配方版本、清除当前处理结果并仅使处理后分析失效。
    void mark_recipe_changed();
    // 语义性修改单个源通道：只移除该通道处理结果，不动其他通道与配方草稿。
    void invalidate_processing_channel(std::size_t channel);
    // 发布一次整组成功的处理结果；调用方已校验记录身份/版本。
    bool publish_processing_result(const FileProcessingResult& result, const ProcessingRecipe& recipe,
                                   std::uint64_t recipe_version,
                                   const std::vector<std::uint64_t>& channel_versions,
                                   std::uint64_t generation);
    void record_processing_failure(gmtools::ProcessingState state, const Diagnostics& diagnostics,
                                   const std::vector<std::size_t>& channels, std::uint64_t recipe_version);
    // 描述性修改同步到处理后结果，不重算/失效。
    void sync_descriptive_metadata(std::size_t channel);
    bool processing_result_valid(std::size_t channel) const;
    const Trace* displayed_trace(AnalysisSource source) const;
    // 时间对齐：在原始记录坐标中显示处理后时程时的起点偏移（秒）。
    std::optional<double> processed_time_offset(std::size_t channel) const;
    bool processed_alignment_known(std::size_t channel) const;

    // --- 分析缓存键与失效（由页面在参数/结果发布后调用）---
    AnalysisSlotStatus spectrum_slot_status(std::size_t channel, AnalysisSource source) const;
    AnalysisSlotStatus response_slot_status(std::size_t channel, AnalysisSource source) const;
    AnalysisSlotStatus ground_motion_slot_status(std::size_t channel, AnalysisSource source) const;
    std::uint64_t processed_result_version(std::size_t channel) const;
    void set_analysis_object(AnalysisObject object);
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
