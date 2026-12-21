#include "dialogs/channel_dialog.hpp"

#include "app.hpp"
#include "common/format.hpp"
#include "common/localization.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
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

std::string attribute(const Trace& trace, const char* key) {
    const auto it = trace.attributes.find(key);
    return it == trace.attributes.end() ? std::string{} : it->second;
}

std::vector<Unit> allowed_units(bool quantity_override, Quantity quantity) {
    std::vector<Unit> result;
    for (const auto unit : units()) {
        if (quantity_override && quantity != Quantity::Unknown) {
            if (compatible_quantity_unit(quantity, unit))
                result.push_back(unit);
        } else {
            result.push_back(unit);
        }
    }
    return result;
}

} // namespace

void ChannelDialogState::open_dialog(App& app) {
    auto& ws = app.workspace;
    if (!ws.record.valid())
        return;
    const auto index = ws.selection.view_channel;
    const Trace* trace = ws.trace_at(index);
    if (!trace)
        return;
    channel = index;
    name = trace->name;
    sampling_kind = 0;
    sampling_value.clear();
    quantity_override = false;
    quantity = trace->quantity;
    unit_override = false;
    unit = trace->unit;
    start_utc = trace->start_time ? timestamp(*trace->start_time) : std::string{};
    relative_start = trace->relative_start_seconds ? exact_number(*trace->relative_start_seconds) : std::string{};
    network = attribute(*trace, "station.network");
    station = attribute(*trace, "station.code");
    const auto location_value = attribute(*trace, "station.location");
    location = (trace->attributes.contains("station.location") && location_value.empty()) ? "--" : location_value;
    channel_code = attribute(*trace, "channel.code");
    source_id = attribute(*trace, "channel.source_id");
    original_name = name;
    original_start_utc = start_utc;
    original_relative_start = relative_start;
    original_network = network;
    original_station = station;
    original_location = location;
    original_channel_code = channel_code;
    original_source_id = source_id;
    error_text.clear();
    open = true;
}

void ChannelDialogState::close_dialog() {
    open = false;
    error_text.clear();
}

bool ChannelDialogState::apply(App& app) {
    auto& ws = app.workspace;
    const Trace* current = ws.trace_at(channel);
    if (!current) {
        error_text = tr("当前记录或通道已经不存在，无法应用修改。");
        return false;
    }
    try {
        Overrides overrides;
        const auto sampling = trim(sampling_value);
        if (!sampling.empty()) {
            const auto value = parse_number(sampling);
            if (!value) {
                error_text = sampling_kind == 0 ? tr("采样间隔 dt 必须是有限数字。")
                                                : tr("采样频率 fs 必须是有限数字。");
                return false;
            }
            if (sampling_kind == 0)
                overrides.dt_seconds = *value;
            else
                overrides.fs_hz = *value;
        }
        if (quantity_override)
            overrides.quantity = quantity;
        if (unit_override)
            overrides.unit = unit;

        const std::string new_name = trim(name);
        const std::string new_start = trim(start_utc);
        const std::string new_relative = trim(relative_start);
        const std::string new_network = trim(network);
        const std::string new_station = trim(station);
        const std::string new_channel_code = trim(channel_code);
        const std::string new_source_id = trim(source_id);
        const std::string new_location = trim(location);

        const bool start_changed = new_start != original_start_utc;
        const bool relative_changed = new_relative != original_relative_start;
        const bool network_changed = new_network != original_network;
        const bool station_changed = new_station != original_station;
        const bool location_changed = new_location != original_location;
        const bool channel_changed = new_channel_code != original_channel_code;
        const bool source_changed = new_source_id != original_source_id;

        MetadataEdit edits;
        if (start_changed)
            edits.start_utc = new_start;
        if (relative_changed)
            edits.relative_start = new_relative;
        if (network_changed)
            edits.network = new_network;
        if (station_changed)
            edits.station = new_station;
        if (channel_changed)
            edits.channel = new_channel_code;
        if (source_changed)
            edits.source_id = new_source_id;
        if (location_changed) {
            if (new_location.empty()) {
                edits.clear_location = true;
            } else if (new_location == "--") {
                edits.location = std::string{};
            } else {
                edits.location = new_location;
            }
        }

        // 全部修改先只应用到一个校验副本上，再按实际解释结果比较是否真的
        // 有变化。等价采样率/间隔、相同时间量或格式不同的输入都不触发版本变化。
        Trace probe = *current;
        const auto override_diags = apply_overrides(probe, overrides);
        if (has_errors(override_diags)) {
            error_text = diagnostic_text(override_diags);
            return false;
        }
        const auto metadata_diags = edit_metadata(probe, edits);
        if (has_errors(metadata_diags)) {
            error_text = diagnostic_text(metadata_diags);
            return false;
        }

        const bool sampling_changed =
            !equivalent_optional_number(probe.dt_seconds, current->dt_seconds);
        const bool quantity_changed = probe.quantity != current->quantity;
        const bool unit_changed = probe.unit != current->unit;
        const bool start_changed_actual = probe.start_time != current->start_time;
        const bool relative_changed_actual =
            !equivalent_optional_number(probe.relative_start_seconds,
                                        current->relative_start_seconds);
        const bool semantic = sampling_changed || quantity_changed || unit_changed ||
                              start_changed_actual || relative_changed_actual;
        const bool name_changed = new_name != current->name;
        const bool identity_changed = network_changed || station_changed || location_changed ||
                                      channel_changed || source_changed;
        if (!semantic && !name_changed && !identity_changed) {
            error_text.clear();
            return true;
        }

        // 仅以实际发生变化的字段重建修改，避免把格式差异产生的来源标记写入记录。
        Trace working = *current;
        Overrides applied_overrides;
        if (sampling_changed)
            applied_overrides.dt_seconds = probe.dt_seconds;
        if (quantity_changed)
            applied_overrides.quantity = probe.quantity;
        if (unit_changed)
            applied_overrides.unit = probe.unit;
        const auto override_diags_applied = apply_overrides(working, applied_overrides);
        if (has_errors(override_diags_applied)) {
            error_text = diagnostic_text(override_diags_applied);
            return false;
        }

        MetadataEdit applied_edits;
        if (start_changed_actual)
            applied_edits.start_utc = new_start;
        if (relative_changed_actual)
            applied_edits.relative_start = new_relative;
        if (identity_changed) {
            applied_edits.network = edits.network;
            applied_edits.station = edits.station;
            applied_edits.location = edits.location;
            applied_edits.channel = edits.channel;
            applied_edits.source_id = edits.source_id;
            applied_edits.clear_location = edits.clear_location;
        }
        const auto metadata_diags_applied = edit_metadata(working, applied_edits);
        if (has_errors(metadata_diags_applied)) {
            error_text = diagnostic_text(metadata_diags_applied);
            return false;
        }
        if (name_changed) {
            if (!working.name.empty() && !working.attributes.contains("source.original_name"))
                working.attributes["source.original_name"] = working.name;
            working.name = new_name;
            working.attributes["source.name"] = "user input";
        }

        // 写时复制：后台任务持有旧 ReadResult 快照，不会看到本次修改。
        auto updated = std::make_shared<ReadResult>(*ws.record.record);
        for (auto diagnostic : override_diags_applied) {
            diagnostic.channel = channel + 1;
            updated->diagnostics.push_back(std::move(diagnostic));
        }
        for (auto diagnostic : metadata_diags_applied) {
            diagnostic.channel = channel + 1;
            updated->diagnostics.push_back(std::move(diagnostic));
        }
        updated->data.traces[channel] = std::move(working);
        ws.record.record = std::move(updated);
        ws.mark_channel_edited(channel, semantic);
        app.on_channel_edited(semantic, channel);
        error_text.clear();
        return true;
    } catch (const std::exception& problem) {
        error_text = problem.what();
        return false;
    }
}

void ChannelDialogState::draw(App& app) {
    if (!open)
        return;
    const std::string modal_title = std::string{tr("编辑通道参数")} + "###gmtools_channel_modal";
    const char* id = modal_title.c_str();
    if (!ImGui::IsPopupOpen(id))
        ImGui::OpenPopup(id);
    if (!begin_modal(id, ImVec2(580.0f, 660.0f), ImVec2(420.0f, 360.0f)))
        return;

    auto& ws = app.workspace;
    Trace* trace = ws.trace_at(channel);
    if (!ws.record.valid() || !trace) {
        muted_text(tr("当前记录或通道已经不存在。"));
        if (primary_button(tr("关闭"), ImVec2(100.0f, 0.0f)) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            close_dialog();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
        return;
    }

    bool cancel = false;
    bool apply_clicked = false;
    ImGui::TextColored(accent_color(), "%s", tr("编辑通道参数"));
    ImGui::SameLine();
    muted_text(trace_title(*trace, channel + 1));
    ImGui::Separator();

    const float footer_height = ImGui::GetFrameHeightWithSpacing() + 6.0f;
    ImGui::BeginChild("##channel_form_scroll", ImVec2(0.0f, -footer_height), false);
    ImGui::PushTextWrapPos(0.0f);
    muted_text(tr("当前：") + timing_text(*trace) + tr("；") + quantity_text(trace->quantity) +
               tr("，单位 ") +
               std::string{gmtools::name(trace->unit)});
    muted_text(tr("单位覆盖只更改现有样本的单位解释，不换算数值；需要换算请在“导出波形”中选择输出单位。"
                  "需要标定请使用“导入设置”从原始输入重新解析，不会重复乘灵敏度。"));
    ImGui::PopTextWrapPos();
    ImGui::Spacing();

    if (ImGui::BeginTable("##channel_fields", 2,
                          ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn(tr("字段"), ImGuiTableColumnFlags_WidthFixed, 150.0f);
        ImGui::TableSetupColumn(tr("值"), ImGuiTableColumnFlags_WidthStretch);
        const auto next_row = [](const char* label) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(label);
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-1.0f);
        };

        next_row(tr("显示名称"));
        ImGui::InputText("##name", &name);
        tooltip_if_hovered(tr("仅更改当前通道的显示名称，不重算数值；清空会显示为“未命名通道”。"));

        next_row(tr("采样覆盖"));
        ImGui::SetNextItemWidth(100.0f);
        ImGui::Combo("##sampling_kind", &sampling_kind, "dt (s)\0fs (Hz)\0");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##sampling_value", tr("留空保持当前"), &sampling_value);
        tooltip_if_hovered(tr("修改采样间隔/频率会影响时间轴；留空表示保持当前值。"));

        next_row(tr("物理量覆盖"));
        ImGui::Checkbox((std::string{tr("覆盖当前物理量")} + "##quantity_override").c_str(),
                        &quantity_override);
        if (quantity_override) {
            int quantity_index = static_cast<int>(quantity);
            ImGui::SetNextItemWidth(-1.0f);
            const std::string quantity_items =
                combo_items({tr("未知"), tr("加速度"), tr("速度"), tr("位移"), tr("计数")});
            if (ImGui::Combo("##quantity", &quantity_index, quantity_items.c_str())) {
                quantity = static_cast<Quantity>(quantity_index);
                if (unit_override) {
                    const auto check = allowed_units(quantity_override, quantity);
                    if (std::ranges::find(check, unit) == check.end())
                        unit = check.empty() ? Unit::Unknown : check.front();
                }
            }
            tooltip_if_hovered(tr("物理量与单位必须兼容；留待后续核心约束会拒绝不兼容组合。"));
        }

        next_row(tr("输入单位覆盖"));
        ImGui::Checkbox((std::string{tr("覆盖当前单位")} + "##unit_override").c_str(),
                        &unit_override);
        if (unit_override) {
            const auto options = allowed_units(quantity_override, quantity);
            if (std::ranges::find(options, unit) == options.end())
                unit = options.empty() ? Unit::Unknown : options.front();
            ImGui::SetNextItemWidth(-1.0f);
            const std::string current_label = std::string{gmtools::name(unit)};
            if (ImGui::BeginCombo("##unit", current_label.c_str())) {
                for (const auto option : options) {
                    ImGui::PushID(static_cast<int>(option));
                    const bool selected = option == unit;
                    if (ImGui::Selectable(std::string{gmtools::name(option)}.c_str(), selected))
                        unit = option;
                    if (selected)
                        ImGui::SetItemDefaultFocus();
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            tooltip_if_hovered(tr("单位为既有样本的物理量解释，不改变数值大小。"));
        }

        next_row(tr("首样本 UTC"));
        ImGui::InputTextWithHint("##start_utc", "YYYY-MM-DDTHH:MM:SS[.fraction]Z", &start_utc);
        tooltip_if_hovered(tr("修改或清空首样本 UTC；该字段可直接编辑。"));

        next_row(tr("相对起点 (s)"));
        ImGui::InputTextWithHint("##relative_start", tr("留空表示清除"), &relative_start);
        tooltip_if_hovered(tr("修改或清空文件相对时间起点（秒）。"));

        next_row("Network");
        ImGui::InputTextWithHint("##network", tr("未知"), &network);
        next_row("Station");
        ImGui::InputTextWithHint("##station", tr("未知"), &station);
        next_row("Location");
        ImGui::InputTextWithHint("##location", tr("未知；-- 表示已知空代码"), &location);
        tooltip_if_hovered(tr("清空表示移除已知值；输入 -- 表示已知的空位置代码。"));
        next_row("Channel code");
        ImGui::InputTextWithHint("##channel_code", tr("未知"), &channel_code);
        next_row("Source ID (SID)");
        ImGui::InputTextWithHint("##source_id", "FDSN:NET_STA_LOC_B_A_Z", &source_id);
        tooltip_if_hovered(tr("FDSN 源标识。与 NSLC 分立编辑，由核心校验合法性。"));
        ImGui::EndTable();
    }

    ImGui::Spacing();
    ImGui::PushTextWrapPos(0.0f);
    muted_text(tr("名称等描述性修改只更新显示与导出元数据；采样、物理量、单位或时间起点修改会使相关处理/分析结果失效。"
                  "取消或关闭弹窗不会修改记录。"));
    ImGui::PopTextWrapPos();
    if (!error_text.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(error_color(), "%s", error_text.c_str());
    }
    ImGui::EndChild();
    ImGui::Separator();
    if (ImGui::Button(tr("取消"), ImVec2(100.0f, 0.0f)) ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        cancel = true;
    ImGui::SameLine();
    if (primary_button(tr("应用修改"), ImVec2(130.0f, 0.0f)))
        apply_clicked = true;
    if (cancel) {
        close_dialog();
        ImGui::CloseCurrentPopup();
    }
    if (apply_clicked && apply(app)) {
        close_dialog();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

} // namespace gmtools::imgui
