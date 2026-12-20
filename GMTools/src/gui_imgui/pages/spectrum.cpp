#include "pages/pages.hpp"

#include "app.hpp"
#include "common/format.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"
#include "pages/analysis_common.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

namespace gmtools::imgui {
namespace {

std::string spectrum_options_signature(const SpectrumOptions& options) {
    std::string text;
    text += "k" + std::to_string(static_cast<int>(options.kind));
    text += "w" + std::to_string(static_cast<int>(options.window));
    text += options.welch ? "W" : "w";
    text += options.remove_mean ? (*options.remove_mean ? "M" : "m") : "d";
    text += "n" + (options.nfft ? std::to_string(*options.nfft) : std::string{"a"});
    text += "s" + std::to_string(options.segment_length);
    text += "o" + exact_number(options.overlap_fraction);
    text += "f" + std::to_string(options.fft_length);
    return text;
}

std::string spectrum_label(SpectrumKind kind) {
    switch (kind) {
    case SpectrumKind::Fft: return "FFT 模值谱";
    case SpectrumKind::Amplitude: return "单边幅值谱";
    case SpectrumKind::Fas: return "Fourier 幅值谱 (FAS)";
    case SpectrumKind::Psd: return "Welch 功率谱密度 (PSD)";
    }
    return "频谱";
}

const char* window_name(WindowType window) {
    switch (window) {
    case WindowType::Rectangular: return "矩形窗 (Rectangular)";
    case WindowType::Hann: return "Hann 窗";
    case WindowType::Hamming: return "Hamming 窗";
    case WindowType::Blackman: return "Blackman 窗";
    }
    return "矩形窗";
}

void invalidate_spectrum(App& app) {
    app.workspace.analysis.invalidate_spectrum_results();
    app.cancel_active_analysis(AnalysisTaskType::Spectrum);
}

std::vector<AnalysisSource> requested_sources(AnalysisObject object) {
    switch (object) {
    case AnalysisObject::Original: return {AnalysisSource::Original};
    case AnalysisObject::Processed: return {AnalysisSource::Processed};
    case AnalysisObject::Compare: return {AnalysisSource::Original, AnalysisSource::Processed};
    }
    return {AnalysisSource::Original};
}

std::string result_filename(const Workspace& ws, std::size_t channel, AnalysisSource source,
                            const char* kind) {
    std::string stem = path_to_utf8(ws.record.source_path.stem());
    if (stem.empty())
        stem = "record";
    std::string channel_label = channel + 1 < 10 ? "0" + std::to_string(channel + 1)
                                                  : std::to_string(channel + 1);
    return stem + "-ch" + channel_label + "-" +
           (source == AnalysisSource::Processed ? "processed" : "original") + "-" + kind + ".csv";
}

}  // namespace

void draw_spectrum_page(App& app) {
    auto& ws = app.workspace;
    auto& state = ws.analysis;
    const auto* original = ws.viewed_trace();
    if (!original)
        return;
    const std::size_t channel = ws.selection.view_channel;
    const auto object = ws.selection.analysis_object;
    auto& options = state.spectrum_options;
    bool options_changed = false;

    ImGui::TextColored(accent_color(), "频谱分析");
    ImGui::SameLine();
    muted_text("当前通道：" + trace_title(*original, channel + 1) + " · " +
               (object == AnalysisObject::Original
                    ? "原始数据"
                    : (object == AnalysisObject::Processed ? "处理后数据" : "原始/处理后对比")));
    ImGui::Separator();

    int kind_index = static_cast<int>(options.kind);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("谱类型");
    ImGui::SameLine(110.0f);
    ImGui::SetNextItemWidth(240.0f);
    if (ImGui::Combo("##spectrum_kind", &kind_index,
                     "FFT 模值谱\0单边幅值谱\0Fourier 幅值谱 (FAS)\0Welch 功率谱密度 (PSD)\0")) {
        options.kind = static_cast<SpectrumKind>(kind_index);
        const bool psd = options.kind == SpectrumKind::Psd;
        // 沿用旧 GUI 切换谱型时的可见默认；不改核心算法或归一化定义。
        options.welch = psd;
        options.window = psd ? WindowType::Hann : WindowType::Rectangular;
        options.remove_mean = psd;
        options_changed = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("重新计算频谱")) {
        for (const auto source : requested_sources(object)) {
            if (analysis_source_available(ws, channel, source))
                app.force_analysis(AnalysisTaskType::Spectrum, channel, source);
        }
    }
    tooltip_if_hovered("重新计算当前模式涉及的可用来源；已在排队的请求不会重复加入。");
    ImGui::TextUnformatted("窗函数");
    ImGui::SameLine(110.0f);
    ImGui::SetNextItemWidth(210.0f);
    if (ImGui::BeginCombo("##spectrum_window", window_name(options.window))) {
        for (const auto window : {WindowType::Rectangular, WindowType::Hann, WindowType::Hamming,
                                  WindowType::Blackman}) {
            ImGui::PushID(static_cast<int>(window));
            const bool selected = options.window == window;
            if (ImGui::Selectable(window_name(window), selected)) {
                options.window = window;
                options_changed = true;
            }
            if (selected)
                ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    bool remove_mean = options.remove_mean.value_or(false);
    if (ImGui::Checkbox("去除均值（逐段）##spectrum_remove_mean", &remove_mean)) {
        options.remove_mean = remove_mean;
        options_changed = true;
    }
    tooltip_if_hovered("核心仅支持逐记录/逐 Welch 段去除均值；没有线性去趋势参数。PSD 默认启用。");

    if (options.kind == SpectrumKind::Psd) {
        int segment = static_cast<int>(std::min<std::size_t>(
            options.segment_length, static_cast<std::size_t>(INT32_MAX)));
        ImGui::TextUnformatted("Welch 段长");
        ImGui::SameLine(110.0f);
        ImGui::SetNextItemWidth(120.0f);
        if (ImGui::InputInt("##spectrum_segment", &segment, 256, 1024)) {
            if (segment < 0)
                segment = 0;
            if (segment == 1)
                segment = 2;
            options.segment_length = static_cast<std::size_t>(segment);
            options_changed = true;
        }
        tooltip_if_hovered("0 = 自动 min(4096, 样本数)；核心要求段长 2..样本数，段数不超过 100000。");
        ImGui::SameLine();
        double overlap = options.overlap_fraction;
        ImGui::TextUnformatted("重叠率");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(90.0f);
        if (ImGui::InputDouble("##spectrum_overlap", &overlap, 0.05, 0.1, "%.3f")) {
            options.overlap_fraction = std::clamp(overlap, 0.0, 0.95);
            options_changed = true;
        }
        tooltip_if_hovered("相邻段重叠比例，核心允许 [0,1)；界面限制到 0–0.95。");
        ImGui::SameLine();
        int fft_length = static_cast<int>(std::min<std::size_t>(
            options.fft_length, static_cast<std::size_t>(INT32_MAX)));
        ImGui::TextUnformatted("段 FFT 长度");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110.0f);
        if (ImGui::InputInt("##spectrum_fft_length", &fft_length, 256, 1024)) {
            if (fft_length < 0)
                fft_length = 0;
            options.fft_length = static_cast<std::size_t>(fft_length);
            options_changed = true;
        }
        tooltip_if_hovered("0 = 与段长相同；不得小于段长，最大 2^24。");
    } else {
        int nfft = static_cast<int>(std::min<std::size_t>(
            options.nfft.value_or(0), static_cast<std::size_t>(INT32_MAX)));
        ImGui::TextUnformatted("NFFT / 补零长度");
        ImGui::SameLine(110.0f);
        ImGui::SetNextItemWidth(130.0f);
        if (ImGui::InputInt("##spectrum_nfft", &nfft, 256, 1024)) {
            if (nfft <= 0) {
                options.nfft.reset();
            } else {
                options.nfft = static_cast<std::size_t>(std::min(nfft, 1 << 24));
            }
            options_changed = true;
        }
        tooltip_if_hovered("0 = 自动使用样本数 N；不得短于完整记录，最大 2^24。仅 PSD 使用段长/重叠/段 FFT。");
    }
    if (options_changed) {
        if (options.kind != SpectrumKind::Psd)
            options.welch = false;
        invalidate_spectrum(app);
    }

    bool log_x = state.spectrum_log_x;
    bool log_y = state.spectrum_log_y;
    ImGui::TextUnformatted("坐标与显示");
    ImGui::SameLine(110.0f);
    if (ImGui::Checkbox("对数频率轴##spectrum_log_x", &log_x)) {
        state.spectrum_log_x = log_x;
        reset_xy_domain(state.spectrum_view);
    }
    tooltip_if_hovered("对数轴只绘制有限且为正的频率点；0 Hz 等非正值仍保留在完整结果与导出中。");
    ImGui::SameLine();
    if (ImGui::Checkbox("对数谱值轴##spectrum_log_y", &log_y)) {
        state.spectrum_log_y = log_y;
        reset_xy_domain(state.spectrum_view);
    }
    tooltip_if_hovered("对数轴只绘制有限且为正的谱值点；非正值不被删除、替换或用于连线。");
    ImGui::SameLine();
    if (ImGui::Button("重置视图")) {
        reset_xy_domain(state.spectrum_view);
    }
    tooltip_if_hovered("恢复完整频率范围并按当前可见数据重置谱值纵轴。");

    if (object == AnalysisObject::Compare) {
        ImGui::SameLine();
        if (ImGui::Checkbox("显示原始##spectrum_show_orig", &state.spectrum_show_original)) {
            state.spectrum_view.reset_y[0] = true;
            state.spectrum_view.reset_y[1] = true;
        }
        ImGui::SameLine();
        if (ImGui::Checkbox("显示处理后##spectrum_show_proc", &state.spectrum_show_processed)) {
            state.spectrum_view.reset_y[0] = true;
            state.spectrum_view.reset_y[1] = true;
        }
    }
    ImGui::Spacing();

    std::array<AnalysisSource, 2> sources{AnalysisSource::Original, AnalysisSource::Original};
    std::size_t source_count = 0;
    for (const auto source : requested_sources(object))
        sources[source_count++] = source;

    // 按需自动请求当前模式需要的可用来源；失败/不适用不会在每帧重复发起。
    for (std::size_t i = 0; i < source_count; ++i) {
        const auto source = sources[i];
        if (!analysis_source_available(ws, channel, source))
            continue;
        if (ws.spectrum_slot_status(channel, source) == AnalysisSlotStatus::Empty)
            app.ensure_analysis(AnalysisTaskType::Spectrum, channel, source);
    }

    const std::string options_tag = spectrum_options_signature(options);
    std::string identity = "ch" + std::to_string(channel) + "|cv" +
                           std::to_string(ws.record.channel_versions[channel]) + "|obj" +
                           std::to_string(static_cast<int>(object)) + "|" + options_tag + "|";
    std::array<AnalysisCurveInput, 2> curves;
    std::string missing_text;
    bool any_valid = false;
    bool any_pending = false;
    for (std::size_t i = 0; i < source_count; ++i) {
        const auto source = sources[i];
        auto& curve = curves[i];
        curve.source = source;
        curve.requested = true;
        curve.label = analysis_source_label(source);
        curve.quantity_tag = "频率";
        curve.data_tag = std::string{"spec:"} + std::to_string(static_cast<int>(source)) + ":" +
                         std::to_string(ws.record.channel_versions[channel]);
        if (source == AnalysisSource::Processed) {
            curve.data_tag += ":" + std::to_string(ws.processing.recipe_version) + ":" +
                              std::to_string(ws.processed_result_version(channel));
            identity += "p" + std::to_string(ws.processing.recipe_version) + ":" +
                        std::to_string(ws.processed_result_version(channel)) + ";";
        }
        if (!analysis_source_available(ws, channel, source)) {
            const std::string reason = analysis_source_missing_reason(ws, channel, source);
            if (!missing_text.empty())
                missing_text += " ";
            missing_text += std::string{analysis_source_label(source)} + "不可用：" + reason;
            continue;
        }
        const auto status = ws.spectrum_slot_status(channel, source);
        if (status == AnalysisSlotStatus::Pending) {
            any_pending = true;
            continue;
        }
        if (status == AnalysisSlotStatus::Valid) {
            const auto& slot = state.spectrum_slot(channel, source);
            if (slot.result.available && !slot.result.frequency_hz.empty() &&
                slot.result.frequency_hz.size() == slot.result.value.size()) {
                curve.result_valid = true;
                curve.x = &slot.result.frequency_hz;
                curve.y = &slot.result.value;
                curve.unit_text = slot.result.unit_text;
                curve.y_label = "谱值（" + slot.result.unit_text + "）";
                curve.compatibility_tag =
                    std::to_string(static_cast<int>(slot.result.quantity)) + "|" +
                    std::to_string(static_cast<int>(slot.result.unit)) + "|" +
                    std::to_string(static_cast<int>(slot.result.kind));
                any_valid = true;
                identity += std::string{"v"} + std::to_string(static_cast<int>(source)) + ";";
                continue;
            }
        }
        // 失败、不适用或结果不一致：显示诊断并允许用户明确重试。
        const auto& slot = state.spectrum_slot(channel, source);
        const std::string diag = slot.diagnostics.empty()
                                     ? std::string{"计算未产生可用结果。"}
                                     : diagnostic_text(slot.diagnostics);
        ImGui::PushID(static_cast<int>(source));
        ImGui::TextColored(error_color(), "%s：%s", analysis_source_label(source),
                           status == AnalysisSlotStatus::Failed ? "计算失败/不适用" : "结果不可用");
        wrapped_text(diag);
        if (ImGui::SmallButton("重试该来源频谱"))
            app.force_analysis(AnalysisTaskType::Spectrum, channel, source);
        ImGui::PopID();
    }
    if (!missing_text.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(warning_color(), "%s", missing_text.c_str());
        if (object == AnalysisObject::Compare)
            ImGui::TextColored(warning_color(),
                               "对比未完成：缺少一侧有效结果；不会以原始数据代替处理后结果。");
        ImGui::PopTextWrapPos();
    }

    if (object == AnalysisObject::Processed && !analysis_source_available(ws, channel, sources[0])) {
        // 明确提示后直接返回，不显示任何伪造曲线。
        return;
    }
    if (any_pending)
        muted_text("频谱正在后台计算；等待期间保留已有效的另一侧结果与当前参数。");

    // 导出按钮：原始/处理后分别导出，即使对比模式也不合并文件。
    bool any_export = false;
    for (std::size_t i = 0; i < source_count; ++i) {
        const auto source = sources[i];
        if (ws.spectrum_slot_status(channel, source) != AnalysisSlotStatus::Valid)
            continue;
        const auto& slot = state.spectrum_slot(channel, source);
        if (!slot.result.available)
            continue;
        if (!any_export) {
            ImGui::Spacing();
            any_export = true;
        } else {
            ImGui::SameLine();
        }
        const std::string label = std::string{"导出"} + analysis_source_label(source) + "频谱…";
        ImGui::PushID(static_cast<int>(source) + 100);
        if (ImGui::Button(label.c_str())) {
            const Trace* trace = original;
            if (source == AnalysisSource::Processed && ws.processing.result_for(channel))
                trace = &ws.processing.result_for(channel)->trace;
            if (trace) {
                const auto text = spectrum_csv(*trace, slot.result);
                export_analysis_text(app, result_filename(ws, channel, source, "spectrum"),
                                     "csv", "CSV 文件", "导出频谱分析结果", text);
            }
        }
        tooltip_if_hovered("使用完整频谱结果导出核心 CSV；显示缩放、降采样、图例/坐标轴切换不影响导出。");
        ImGui::PopID();
        const std::string peak = "峰值 " + displayed_number(slot.result.peak_value) + " " +
                                 slot.result.unit_text + " @ " +
                                 displayed_number(slot.result.peak_frequency_hz) + " Hz";
        if (source_count > 1) {
            ImGui::SameLine();
            muted_text(std::string{analysis_source_label(source)} + " " + peak);
        } else {
            ImGui::SameLine();
            muted_text(peak);
        }
    }
    if (!any_valid)
        return;
    ImGui::Spacing();
    const float height = std::max(140.0f, ImGui::GetContentRegionAvail().y - 26.0f);
    draw_analysis_xy_plot(app, state.spectrum_view, state.spectrum_log_x, state.spectrum_log_y,
                          identity, height, "##spectrum_plot",
                          "频率 (Hz)", "Hz", curves);
    const auto& final_options = state.spectrum_options;
    truncated_text("##spectrum_footer",
                   "当前谱类型：" + spectrum_label(final_options.kind) +
                       (final_options.kind == SpectrumKind::Psd
                            ? " · Welch 分段估计（逐段去均值/置窗）"
                            : " · 全记录 FFT（补零长度 " +
                                  (final_options.nfft ? std::to_string(*final_options.nfft)
                                                      : std::string{"自动"})) +
                           "）" +
                       "；完整结果与导出不依赖显示缩放或图例。",
                   "当前频谱参数与显示说明");
}

}  // namespace gmtools::imgui
