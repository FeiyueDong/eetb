#include "pages/pages.hpp"

#include "app.hpp"
#include "common/format.hpp"
#include "common/localization.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"
#include "pages/analysis_common.hpp"

#include <imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace gmtools::imgui {
namespace {

std::string combo_items(std::initializer_list<const char*> items) {
    std::string text;
    for (const char* item : items) {
        text += item;
        text += '\0';
    }
    return text;
}

const char* integration_label(IntegrationScheme scheme) {
    switch (scheme) {
    case IntegrationScheme::None: return tr("仅直接峰值（不积分 PGV/PGD）");
    case IntegrationScheme::Trapezoid: return tr("梯形积分");
    case IntegrationScheme::TrapezoidDetrend: return tr("梯形积分 + 线性去趋势");
    }
    return tr("仅直接峰值");
}

std::vector<AnalysisSource> requested_sources(AnalysisObject object) {
    switch (object) {
    case AnalysisObject::Original: return {AnalysisSource::Original};
    case AnalysisObject::Processed: return {AnalysisSource::Processed};
    case AnalysisObject::Compare: return {AnalysisSource::Original, AnalysisSource::Processed};
    }
    return {AnalysisSource::Original};
}

std::string source_unit(const Trace* trace) {
    return trace ? std::string{name(trace->unit)} : std::string{"—"};
}

std::string format_optional(const std::optional<double>& value, const std::string& unit,
                            bool estimated = false) {
    if (!value)
        return tr("—（不适用）");
    std::string text = displayed_number(*value);
    if (!unit.empty())
        text += " " + unit;
    if (estimated)
        text += tr("（积分估计）");
    return text;
}

std::string result_filename(const Workspace& ws, std::size_t channel, AnalysisSource source) {
    std::string stem = path_to_utf8(ws.record.source_path.stem());
    if (stem.empty())
        stem = "record";
    std::string channel_label = channel + 1 < 10 ? "0" + std::to_string(channel + 1)
                                                  : std::to_string(channel + 1);
    return stem + "-ch" + channel_label + "-" +
           (source == AnalysisSource::Processed ? "processed" : "original") + "-parameters.json";
}

}  // namespace

void draw_ground_motion_page(App& app) {
    auto& ws = app.workspace;
    auto& state = ws.analysis;
    const auto* original = ws.viewed_trace();
    if (!original)
        return;
    const std::size_t channel = ws.selection.view_channel;
    const auto object = ws.selection.analysis_object;

    ImGui::TextColored(accent_color(), "%s", tr("地震动参数"));
    ImGui::SameLine();
    muted_text(tr("当前通道：") + trace_title(*original, channel + 1) + " · " +
               (object == AnalysisObject::Original
                    ? tr("原始数据")
                    : (object == AnalysisObject::Processed ? tr("处理后数据")
                                                          : tr("原始/处理后对比"))));
    ImGui::Separator();

    int scheme_index = static_cast<int>(state.integration_scheme);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr("积分方案"));
    ImGui::SameLine(110.0f);
    ImGui::SetNextItemWidth(300.0f);
    const std::string scheme_items =
        combo_items({tr("仅直接峰值（不积分 PGV/PGD）"), tr("梯形积分（估计 PGV/PGD）"),
                     tr("梯形积分 + 线性去趋势（估计 PGV/PGD）")});
    if (ImGui::Combo("##intensity_scheme", &scheme_index,
                     scheme_items.c_str())) {
        state.integration_scheme = static_cast<IntegrationScheme>(scheme_index);
        state.invalidate_ground_motion_results();
        app.cancel_active_analysis(AnalysisTaskType::GroundMotion);
    }
    tooltip_if_hovered(tr("积分方案只决定加速度记录是否额外积分估计 PGV/PGD；CAV、Arias 强度与持时"
                          "仍按核心接口对所有加速度记录计算。不同物理量的统计量不直接比较。"));
    ImGui::SameLine();
    if (ImGui::Button(tr("重新计算参数"))) {
        for (const auto source : requested_sources(object)) {
            if (analysis_source_available(ws, channel, source))
                app.force_analysis(AnalysisTaskType::GroundMotion, channel, source);
        }
    }
    tooltip_if_hovered(tr("重新计算当前模式涉及的可用来源；参数或数据版本变化会自动使旧缓存失效。"));
    wrapped_text(std::string{tr("当前积分方案：")} + integration_label(state.integration_scheme) +
                 tr("。PGA/PGV/PGD 固定以 SI（m/s²、m/s、m）报告；CAV/Arias 单位按核心固定为 m/s；"
                    "持时为 s。核心不支持协作取消统计/强度计算，过期结果会被代数校验丢弃。"));
    ImGui::Spacing();

    std::array<AnalysisSource, 2> sources{AnalysisSource::Original, AnalysisSource::Original};
    std::size_t source_count = 0;
    for (const auto source : requested_sources(object))
        sources[source_count++] = source;

    // 按需自动计算；已失败/不适用的缓存不会在每帧重复触发。
    for (std::size_t i = 0; i < source_count; ++i) {
        const auto source = sources[i];
        if (!analysis_source_available(ws, channel, source))
            continue;
        if (ws.ground_motion_slot_status(channel, source) == AnalysisSlotStatus::Empty)
            app.ensure_analysis(AnalysisTaskType::GroundMotion, channel, source);
    }

    struct Column {
        AnalysisSource source{AnalysisSource::Original};
        bool available{false};
        bool pending{false};
        bool usable{false};
        const GroundMotionSlot* slot{nullptr};
        const Trace* trace{nullptr};
        std::string status_text;
        std::string diagnostics;
    };
    std::vector<Column> columns;
    std::string missing_text;
    bool any_compare_incomplete = false;
    for (std::size_t i = 0; i < source_count; ++i) {
        const auto source = sources[i];
        Column column;
        column.source = source;
        column.available = analysis_source_available(ws, channel, source);
        if (!column.available) {
            column.status_text = tr("不可用");
            const auto reason = analysis_source_missing_reason(ws, channel, source);
            if (!missing_text.empty())
                missing_text += " ";
            missing_text += std::string{analysis_source_label(source)} + tr("不可用：") + reason;
            if (object == AnalysisObject::Compare)
                any_compare_incomplete = true;
            columns.push_back(std::move(column));
            continue;
        }
        const auto status = ws.ground_motion_slot_status(channel, source);
        if (status == AnalysisSlotStatus::Pending) {
            column.pending = true;
            column.status_text = tr("计算中/等待");
            columns.push_back(std::move(column));
            continue;
        }
        if (status == AnalysisSlotStatus::Valid) {
            const auto& slot = state.ground_motion_slot(channel, source);
            if (slot.result.statistics_available || slot.result.intensity.available) {
                column.usable = true;
                column.slot = &slot;
                if (source == AnalysisSource::Processed &&
                    ws.processing.result_for(channel) != nullptr)
                    column.trace = &ws.processing.result_for(channel)->trace;
                else
                    column.trace = original;
                column.status_text = tr("有效");
                if (!slot.diagnostics.empty())
                    column.diagnostics = diagnostic_text(slot.diagnostics);
                columns.push_back(std::move(column));
                continue;
            }
        }
        const auto& slot = state.ground_motion_slot(channel, source);
        column.status_text = status == AnalysisSlotStatus::Failed || status == AnalysisSlotStatus::Inapplicable
                                 ? tr("失败/不适用")
                                 : tr("尚未计算");
        column.diagnostics = slot.diagnostics.empty()
                                 ? std::string{tr("计算未产生可用结果。")}
                                 : diagnostic_text(slot.diagnostics);
        if (object == AnalysisObject::Compare)
            any_compare_incomplete = true;
        columns.push_back(std::move(column));
    }

    if (!missing_text.empty() || any_compare_incomplete) {
        ImGui::PushTextWrapPos(0.0f);
        if (!missing_text.empty())
            ImGui::TextColored(warning_color(), "%s", missing_text.c_str());
        if (any_compare_incomplete)
            ImGui::TextColored(warning_color(),
                               "%s",
                               tr("对比未完成：两侧并非都具备有效结果；缺失列显示“—”，不把原始与处理后"
                                  "不同物理量的统计量直接比较或填零。"));
        ImGui::PopTextWrapPos();
    }
    bool quantities_differ = false;
    const Quantity* first_quantity = nullptr;
    for (const auto& column : columns) {
        if (!column.usable || !column.trace)
            continue;
        if (!first_quantity) {
            first_quantity = &column.trace->quantity;
        } else if (*first_quantity != column.trace->quantity) {
            quantities_differ = true;
        }
    }
    if (quantities_differ) {
        wrapped_text(tr("两侧物理量不同：统计量单位/含义不同，仅作并列表格展示，不直接比较或计算变化率。"));
    }
    if (object == AnalysisObject::Processed && !columns.empty() && !columns[0].available)
        return;

    const bool any_pending = std::ranges::any_of(
        columns, [](const Column& column) { return column.pending; });
    if (any_pending)
        muted_text(tr("地震动参数正在后台计算；等待期间不重复提交同一请求。"));

    // 导出有效来源的统计+强度结果；每侧独立 JSON 文件，不合并来源。
    bool any_export = false;
    for (const auto& column : columns) {
        if (!column.usable || !column.slot || !column.trace ||
            !column.slot->result.statistics_available)
            continue;
        if (!any_export)
            any_export = true;
        else
            ImGui::SameLine();
        ImGui::PushID(static_cast<int>(column.source) + 300);
        char label_buffer[256];
        std::snprintf(label_buffer, sizeof(label_buffer), tr("导出%s参数…"),
                      analysis_source_label(column.source));
        const std::string label{label_buffer};
        if (ImGui::Button(label.c_str())) {
            const auto source = column.source;
            const auto generation = ws.record.generation;
            const auto channel_version = ws.record.channel_versions[channel];
            const auto recipe_version = ws.processing.recipe_version;
            const auto result_version = ws.processed_result_version(channel);
            const auto scheme = state.integration_scheme;
            const auto token = column.slot->token;
            auto build_snapshot =
                [&app, channel, source, generation, channel_version, recipe_version,
                 result_version, scheme, token]() -> std::optional<AnalysisExportSnapshot> {
                auto& work = app.workspace;
                if (!work.record.valid() || work.record.generation != generation ||
                    channel >= work.record.channel_count() ||
                    channel >= work.record.channel_versions.size() ||
                    work.record.channel_versions[channel] != channel_version)
                    return std::nullopt;
                if (work.ground_motion_slot_status(channel, source) != AnalysisSlotStatus::Valid)
                    return std::nullopt;
                const auto& current = work.analysis.ground_motion_slot(channel, source);
                if (current.token != token || current.integration != scheme ||
                    !current.result.statistics_available)
                    return std::nullopt;
                if (source == AnalysisSource::Processed &&
                    (!work.processing_result_valid(channel) ||
                     work.processing.recipe_version != recipe_version ||
                     work.processed_result_version(channel) != result_version))
                    return std::nullopt;
                auto result = std::make_shared<GroundMotionResult>(current.result);
                const auto serialize = [](auto&& trace, const GroundMotionResult& data) {
                    nlohmann::json document = nlohmann::json::object();
                    document["statistics"] =
                        nlohmann::json::parse(statistics_json(trace, data.statistics));
                    document["intensity"] =
                        nlohmann::json::parse(intensity_json(trace, data.intensity));
                    return document.dump(2) + "\n";
                };
                AnalysisExportSnapshot snapshot;
                if (source == AnalysisSource::Original) {
                    auto record = work.record.record;
                    if (!record || channel >= record->data.traces.size())
                        return std::nullopt;
                    snapshot.serialize = [result, record, channel, serialize] {
                        return serialize(record->data.traces[channel], *result);
                    };
                } else {
                    const auto* processed = work.processing.result_for(channel);
                    if (!processed)
                        return std::nullopt;
                    auto trace = std::make_shared<Trace>(processed->trace);
                    snapshot.serialize = [result, trace, serialize] {
                        return serialize(*trace, *result);
                    };
                }
                return snapshot;
            };
            export_analysis_text(app, result_filename(ws, channel, source), "json",
                                 tr("JSON 文件"), tr("导出地震动参数"), std::move(build_snapshot));
        }
        tooltip_if_hovered(tr("复用核心 statistics_json/intensity_json 输出完整统计与工程指标；"
                              "即使强度指标不适用也保留 available=false 与诊断，不伪造数值。"));
        ImGui::PopID();
    }
    if (any_export)
        ImGui::Spacing();

    const bool any_usable = std::ranges::any_of(
        columns, [](const Column& column) { return column.usable; });
    std::string diagnostics_text;
    for (const auto& column : columns) {
        if (column.diagnostics.empty() && column.status_text != tr("失败/不适用"))
            continue;
        if (!diagnostics_text.empty())
            diagnostics_text += "\n";
        diagnostics_text += std::string{analysis_source_label(column.source)} + tr("：") +
                            (column.diagnostics.empty() ? column.status_text : column.diagnostics);
    }
    if (!any_usable) {
        if (!diagnostics_text.empty()) {
            ImGui::Spacing();
            text_panel("##ground_motion_unavailable", diagnostics_text, ImVec2(0.0f, 80.0f),
                       true, tr("（无诊断）"));
        }
        return;
    }

    const float diagnostic_height =
        diagnostics_text.empty()
            ? 0.0f
            : std::min(76.0f, std::max(42.0f, ImGui::GetContentRegionAvail().y * 0.2f));
    const float table_height =
        std::max(140.0f, ImGui::GetContentRegionAvail().y - diagnostic_height - 6.0f);
    const ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp |
                                  ImGuiTableFlags_Resizable;
    if (ImGui::BeginTable("##ground_motion_table", 1 + static_cast<int>(columns.size()), flags,
                          ImVec2(0.0f, table_height))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn(tr("指标"), ImGuiTableColumnFlags_WidthFixed, 210.0f);
        for (const auto& column : columns) {
            const std::string title =
                std::string{analysis_source_label(column.source)} + tr("（") +
                column.status_text + tr("）");
            ImGui::TableSetupColumn(title.c_str(), ImGuiTableColumnFlags_WidthStretch);
        }
        ImGui::TableHeadersRow();

        auto add_section = [&](const char* title) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextColored(accent_color(), "%s", title);
        };
        auto add_row = [&](const char* label, auto&& text_for) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(label);
            for (const auto& column : columns) {
                ImGui::TableNextColumn();
                if (!column.usable || !column.slot) {
                    muted_text(column.pending ? tr("计算中/等待…") : tr("—"));
                    continue;
                }
                const std::string text = text_for(column);
                ImGui::TextUnformatted(text.c_str());
            }
        };
        auto stat_available = [](const Column& column) {
            return column.slot && column.slot->result.statistics_available;
        };

        add_section(tr("基本信息"));
        add_row(tr("物理量"), [](const Column& column) {
            return quantity_text(column.trace->quantity);
        });
        add_row(tr("单位"), [](const Column& column) {
            return source_unit(column.trace);
        });
        add_row(tr("采样率 (Hz)"), [&](const Column& column) {
            if (!stat_available(column) || !column.slot->result.statistics.sampling_rate_hz)
                return std::string{tr("—（不适用）")};
            return displayed_number(*column.slot->result.statistics.sampling_rate_hz) + " Hz";
        });
        add_row(tr("采样间隔 (s)"), [&](const Column& column) {
            if (!stat_available(column) || !column.slot->result.statistics.dt_seconds)
                return std::string{tr("—（不适用）")};
            return displayed_number(*column.slot->result.statistics.dt_seconds) + " s";
        });
        add_row(tr("样本点数"), [&](const Column& column) {
            if (!stat_available(column))
                return std::string{tr("—")};
            return std::to_string(column.slot->result.statistics.samples);
        });
        add_row(tr("记录时长 (s)"), [&](const Column& column) {
            if (!stat_available(column) || !column.slot->result.statistics.duration_seconds)
                return std::string{tr("—（不适用）")};
            return displayed_number(*column.slot->result.statistics.duration_seconds) + " s";
        });

        add_section(tr("时域统计"));
        auto add_stat = [&](const char* label, auto&& getter) {
            add_row(label, [&](const Column& column) {
                if (!stat_available(column))
                    return std::string{tr("—")};
                return displayed_number(getter(column.slot->result.statistics)) + " " +
                       source_unit(column.trace);
            });
        };
        add_stat(tr("最大值"), [](const Statistics& s) { return s.maximum; });
        add_stat(tr("最小值"), [](const Statistics& s) { return s.minimum; });
        add_stat(tr("绝对值峰值"), [](const Statistics& s) { return s.absolute_peak; });
        add_stat(tr("带符号峰值"), [](const Statistics& s) { return s.signed_peak; });
        add_row(tr("峰值样本序号（1 起）"), [&](const Column& column) {
            if (!stat_available(column))
                return std::string{tr("—")};
            return std::to_string(column.slot->result.statistics.peak_index + 1);
        });
        add_row(tr("峰值时刻 (s)"), [&](const Column& column) {
            if (!stat_available(column) || !column.slot->result.statistics.peak_time_seconds)
                return std::string{tr("—（不适用）")};
            return displayed_number(*column.slot->result.statistics.peak_time_seconds) + " s";
        });
        add_stat(tr("均值"), [](const Statistics& s) { return s.mean; });
        add_stat(tr("标准差（总体）"), [](const Statistics& s) { return s.standard_deviation; });
        add_stat("RMS", [](const Statistics& s) { return s.rms; });

        add_section(tr("峰值指标（SI）"));
        auto add_intensity = [&](const char* label, auto&& getter) {
            add_row(label, [&](const Column& column) {
                if (!column.slot)
                    return std::string{tr("—")};
                const auto& intensity = column.slot->result.intensity;
                return format_optional(getter(intensity), "");
            });
        };
        add_row("PGA (m/s²)", [&](const Column& column) {
            const auto& intensity = column.slot->result.intensity;
            return format_optional(intensity.pga, "m/s²");
        });
        add_row("PGV (m/s)", [&](const Column& column) {
            const auto& intensity = column.slot->result.intensity;
            return format_optional(intensity.pgv, "m/s", intensity.pgv_estimated);
        });
        add_row("PGD (m)", [&](const Column& column) {
            const auto& intensity = column.slot->result.intensity;
            return format_optional(intensity.pgd, "m", intensity.pgd_estimated);
        });

        add_section(tr("强度指标"));
        add_intensity("CAV (m/s)", [](const IntensityMeasures& m) { return m.cav; });
        add_intensity(tr("Arias 强度 (m/s)"),
                      [](const IntensityMeasures& m) { return m.arias_intensity; });

        add_section(tr("持时指标"));
        add_intensity(tr("D5–75 持时 (s)"), [](const IntensityMeasures& m) {
            return m.significant_duration_5_75;
        });
        add_intensity(tr("D5–95 持时 (s)"), [](const IntensityMeasures& m) {
            return m.significant_duration_5_95;
        });

        add_section(tr("来源与适用性"));
        add_row(tr("积分方案"), [&](const Column& column) {
            return std::string{integration_label(column.slot->integration)};
        });
        add_row(tr("强度/积分适用性"), [&](const Column& column) {
            const auto& intensity = column.slot->result.intensity;
            if (!intensity.available)
                return std::string{tr("不适用（详见诊断）")};
            if (intensity.integrated)
                return std::string{tr("已生成积分时程，PGV/PGD 为估计值")};
            if (intensity.scheme != IntegrationScheme::None)
                return std::string{tr("请求了积分但未生成（见诊断/不适用）")};
            return std::string{tr("直接峰值可用；未请求积分")};
        });
        ImGui::EndTable();
    }

    if (!diagnostics_text.empty()) {
        ImGui::Spacing();
        text_panel("##ground_motion_diagnostics", diagnostics_text,
                   ImVec2(0.0f, std::max(40.0f, diagnostic_height)), true, tr("（无诊断）"));
    }
    truncated_text("##ground_motion_footer",
                   tr("积分方案仅影响该侧 PGV/PGD 是否由积分估计；不同物理量的统计量不能直接比较。"
                      "不显示的变化率也不会以零或估计值代替。"),
                   tr("地震动参数说明"));
}

}  // namespace gmtools::imgui
